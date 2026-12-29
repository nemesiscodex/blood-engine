"""python3 -B -m unittest test_compare_builds"""
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

import compare_builds

# Stands for a game: its far view takes 2 ms and its near view 4, times the first argument, and a third more on every other round.
PROGRAM = """#!/usr/bin/env python3
import json, os, sys
print(json.dumps({"loaded": True}), flush=True)
drawn = 0
for line in sys.stdin:
    view = line.strip()
    with open(sys.argv[2], "a") as log:
        log.write(f"{os.path.basename(sys.argv[0])} {view}\\n")
    if view == "wall":
        sys.exit(3)
    ms = {"far": 2, "near": 4}[view]
    if view == "near" and "new" in sys.argv[0]:
        ms *= float(sys.argv[1])
    drawn += 1
    print(json.dumps({"ms": ms * (1.33 if view == "far" and drawn % 2 == ("new" in sys.argv[0]) else 1)}), flush=True)
"""


class Turns(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.work = Path(work.name)
        for name in ("old", "new"):
            (self.work / name).write_text(PROGRAM)
            (self.work / name).chmod(0o755)

    def compare(self, *words, factor="1.02"):
        return subprocess.run([sys.executable, "-B", compare_builds.__file__, *words, "old", "new", "--", factor, "log"], cwd=self.work, capture_output=True, text=True)

    def test_a_small_steady_change_is_real_and_a_large_unsteady_one_is_noise(self):
        done = self.compare("--views", "far,near", "--json", "out.json")
        self.assertEqual(done.returncode, 0, done.stderr)
        far, near = json.loads((self.work / "out.json").read_text())["rows"]
        self.assertEqual((far["view"], far["real"], near["view"], near["real"], near["change"]), ("far", False, "near", True, 2.0))
        self.assertRegex(done.stdout, r"\| near +\| +4\.00 \| +4\.08 \| +\+0\.08 \| +\+2\.0 % \| +\+2\.0 to \+2\.0 \| +yes \|")
        # Each round starts with the build that ended the one before.
        order = [line.split()[0] for line in (self.work / "log").read_text().splitlines()]
        self.assertEqual(order[:10], ["old", "new", "new", "old", "old", "new", "new", "old", "old", "new"])

    def test_three_rounds_prove_nothing(self):
        self.assertEqual(compare_builds.verdict([4, 4, 4], [5, 5, 5])[3], False)
        self.assertEqual(compare_builds.verdict([4] * 4, [5] * 4), (25, 25, 25, True))
        self.assertEqual(compare_builds.verdict([4] * 4, [4] * 4)[3], False)

    def test_a_program_that_stops_is_named(self):
        done = self.compare("--views", "near,wall")
        self.assertEqual(done.returncode, 1)
        self.assertIn("old stopped with status 3", done.stderr)

    def test_a_missing_program_is_refused(self):
        (self.work / "new").unlink()
        self.assertIn("new is not a program", self.compare("--views", "near").stderr)


if __name__ == "__main__":
    unittest.main()
