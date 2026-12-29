"""uv run --with vulkan python3 -B -m unittest test_scratch_check"""
import glob
import importlib.util
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import scratch_check

TOOL = Path(scratch_check.__file__)
VERTEX = """#version 450
layout(location = 0) in vec3 place;
layout(location = 2) in vec2 paint;
layout(location = 0) out vec2 at;
void main() { at = paint; gl_Position = vec4(place, 1); }
"""
# A list that is written and read at places known only on the card has to lie in memory.
SPILLS = """#version 450
layout(location = 0) in vec2 at;
layout(location = 0) out vec4 color;
void main() {
    float list[200];
    for (int i = 0; i < 200; i++) list[i] = at.x * i;
    for (int i = 0; i < 200; i++) list[int(at.y * i) % 200] += list[(i * 7) % 200];
    color = vec4(list[int(at.x) % 200]);
}
"""
# The same numbers from a table on the card.
TABLE = """#version 450
layout(location = 0) in vec2 at;
layout(location = 0) out vec4 color;
layout(location = 1) out vec4 second;
layout(std430, set = 2, binding = 12) readonly buffer Table { float list[]; };
layout(set = 2, binding = 0) uniform sampler2D picture;
layout(set = 3, binding = 0) uniform Block { vec4 tint; };
void main() { color = tint * list[int(at.x) % 200]; second = texture(picture, at); }
"""


@unittest.skipUnless(shutil.which("glslc"), "needs glslc")
class Compiled(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.work = Path(work.name)
        for name, text in (("front.vert", VERTEX), ("spills.frag", SPILLS), ("table.frag", TABLE)):
            (self.work / name).write_text(text)
            subprocess.run(["glslc", "-O", name, "-o", f"{name}.spv"], cwd=self.work, check=True)

    def check(self, *words):
        return subprocess.run([sys.executable, "-B", TOOL, "--vertex", "front.vert.spv", *words], cwd=self.work, capture_output=True, text=True)

    def test_inputs_and_outputs_are_read_from_the_module(self):
        front, table = (scratch_check.Module(self.work / f"{name}.spv") for name in ("front.vert", "table.frag"))
        self.assertEqual(front.located(1), {0: ("SFLOAT", 3), 2: ("SFLOAT", 2)})
        self.assertEqual(sorted(table.located(3)), [0, 1])

    @unittest.skipUnless(importlib.util.find_spec("vulkan") and glob.glob("/usr/share/vulkan/icd.d/radeon*"), "needs the vulkan wheel and Mesa's Radeon driver")
    def test_a_shader_with_scratch_memory_fails_and_the_same_from_a_table_passes(self):
        done = self.check("spills.frag.spv")
        self.assertEqual(done.returncode, 1, done.stderr)
        self.assertRegex(done.stdout, r"^SCRATCH +spills.frag.spv +[1-9]\d* bytes of scratch, \d+ instructions\n$")
        two = ("--color", "B10G11R11_UFLOAT_PACK32", "--color", "R16G16B16A16_SFLOAT")
        done = self.check(*two, "--samples", "2", "table.frag.spv")
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertRegex(done.stdout, r"^ok +table.frag.spv +0 bytes of scratch, \d+ instructions\n$")
        self.assertIn("writes output 1", self.check("table.frag.spv").stderr)
        self.assertIn("Vulkan has no VK_FORMAT_PINK", self.check("--color", "PINK", "spills.frag.spv").stderr)

    def test_what_is_not_a_shader_is_refused(self):
        with self.assertRaisesRegex(SystemExit, "is not SPIR-V"):
            scratch_check.Module(self.work / "front.vert")


if __name__ == "__main__":
    unittest.main()
