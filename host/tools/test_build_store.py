"""python3 -B -m unittest test_build_store. Every test has a store and two checkouts of its own."""
import contextlib
import io
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import unittest
import wave
from pathlib import Path

import build_store

TOOL = str(Path(build_store.__file__).resolve())
# A step that notes each time it runs, reads two files and a module, and writes two files.
STEP = """
import helper, os, sys, time
from pathlib import Path
with open(os.environ["RUNS"], "a") as log:
    log.write("ran\\n")
time.sleep(float(os.environ.get("SLOW", 0)))
Path("target/out.a").write_text(helper.join(Path("one.txt").read_text(), Path("two.txt").read_text()))
if os.environ.get("DIE"):
    os._exit(7)
Path("target/out.b").write_text(" ".join(sys.argv[1:]))
"""
HELPER = "def join(a, b):\n    return a + b\n"
READS = ("step.py", "helper.py", "one.txt", "two.txt")


class Checkouts(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.work = Path(work.name).resolve()
        self.runs = self.work / "log/runs"
        self.runs.parent.mkdir()
        self.runs.touch()
        self.env = dict(os.environ, BUILD_STORE=str(self.work / "store"), RUNS=str(self.runs))
        for name in ("BUILD_STORE_FROM", "BUILD_STORE_GB", "BUILD_STORE_STRICT", "SLOW", "DIE"):
            self.env.pop(name, None)
        self.a, self.b = self.checkout("a"), self.checkout("b")

    def checkout(self, name):
        here = self.work / name
        (here / "target").mkdir(parents=True)
        for file, text in (("step.py", STEP), ("helper.py", HELPER), ("one.txt", "1"), ("two.txt", "2")):
            (here / file).write_text(text)
        return here

    def words(self, *command, reads=READS, writes=("target/out.*",), more=()):
        return [sys.executable, "-B", TOOL, "run", "toy", "--reads", *reads, "--writes", *writes, "--pinned", "../log", *more, "--",
                "python3", *(command or ("step.py", "x"))]

    def step(self, here, *command, code=0, env=None, **options):
        done = subprocess.run(self.words(*command, **options), cwd=here, env=dict(self.env, **(env or {})), capture_output=True, text=True)
        self.assertEqual(done.returncode, code, done.stderr)
        return done.stderr

    def ran(self):
        return len(self.runs.read_text().splitlines())

    def blobs(self):
        return list((self.work / f"store/v{build_store.FORMAT}/blobs").iterdir())

    def entries(self):
        return list((self.work / f"store/v{build_store.FORMAT}/entries").iterdir())


class Steps(Checkouts):
    def test_a_second_checkout_gets_the_files_without_running(self):
        self.step(self.a)
        (self.b / "target/out.old").write_text("left by an older run")
        self.assertIn("from the store", self.step(self.b))
        self.assertEqual(self.ran(), 1)
        for name in ("out.a", "out.b"):
            self.assertEqual((self.a / "target" / name).read_bytes(), (self.b / "target" / name).read_bytes())
        self.assertFalse((self.b / "target/out.old").exists())
        # A later write in one checkout reaches neither the store nor the other.
        (self.b / "target/out.a").write_text("scribbled")
        self.step(self.b)
        self.assertEqual((self.b / "target/out.a").read_text(), "12")
        self.assertEqual(self.ran(), 1)

    def test_a_starter_may_run_a_python_of_its_own_first(self):
        starter = self.work / "starter"
        starter.write_text('#!/bin/sh\nPYTHONWARNINGS=ignore python3 -S -c "" && python3 -c "" && exec "$@"\n')
        starter.chmod(0o755)
        store = build_store.Store(self.work / "asked", 1e9)
        self.assertEqual(store.python([str(starter), "python3", "step.py"]), store.python(["python3", "step.py"]))

    def test_every_input_is_in_the_key(self):
        self.step(self.a)
        for name, text in (("one.txt", "3"), ("step.py", STEP + "# edit\n"), ("helper.py", HELPER.replace("a + b", "b + a"))):
            with self.subTest(name=name):
                before, kept = self.ran(), (self.b / name).read_text()
                (self.b / name).write_text(text)
                self.step(self.b)
                self.assertEqual(self.ran(), before + 1)
                (self.b / name).write_text(kept)
                self.step(self.b)
                self.assertEqual(self.ran(), before + 1)
        before = self.ran()
        self.step(self.b, "step.py", "y")
        self.assertEqual((self.b / "target/out.b").read_text(), "y")
        self.assertEqual(self.ran(), before + 1)

    def test_a_script_edited_within_the_second_is_the_one_that_runs(self):
        # Python would take a .pyc of the same size and second for the script it was made from.
        self.step(self.a)
        subprocess.run(["python3", "-c", "import helper"], cwd=self.b, check=True, env=dict(self.env, PYTHONPYCACHEPREFIX=""))
        clock = (self.b / "helper.py").stat()
        (self.b / "helper.py").write_text(HELPER.replace("a + b", "b + a"))
        os.utime(self.b / "helper.py", ns=(clock.st_atime_ns, clock.st_mtime_ns))
        self.step(self.b)
        self.assertEqual((self.b / "target/out.a").read_text(), "21")

    def test_names_count_where_the_contents_agree(self):
        script = "from pathlib import Path\nPath('target/out.a').write_text(' '.join(sorted(p.name for p in Path('in').glob('*'))))\n"
        for here, name in ((self.a, "first"), (self.b, "second")):
            (here / "names.py").write_text(script)
            (here / "in").mkdir()
            (here / "in" / name).write_text("same")
            self.step(here, "names.py", reads=("names.py", "in/*"))
        self.assertEqual((self.b / "target/out.a").read_text(), "second")

    def test_nothing_is_kept_of_a_step_with_an_unnamed_part(self):
        (self.a / "extra.txt").write_text("extra")
        (self.a / "in").mkdir()
        start = "from pathlib import Path\nPath('target/out.a').write_text('a')\n"
        child = "import subprocess, sys\nsubprocess.run([sys.executable, '-c', 'open(\"extra.txt\")'], check=True)\n"
        pool = ("import multiprocessing\ndef look(name):\n    return open(name).read()\nif __name__ == '__main__':\n"
                "    with multiprocessing.get_context('{}').Pool(1) as workers:\n        workers.map(look, ['extra.txt'])\n")
        for script, told, more in (
            (start + "Path('extra.txt').read_text()", "read extra.txt", ()),
            (start + "import contextlib\nwith contextlib.suppress(OSError):\n    open('absent')", "read absent", ()),
            (start + "Path('target/other').write_text('b')", "wrote target/other", ()),
            (start + "list(Path('in').iterdir())", "listed in", ()),
            (start + "import subprocess; subprocess.run(['true'])", "started true", ()),
            (start + "Path('two.txt').write_text(str(__import__('time').time()))", "wrote two.txt", ()),
            (start + child, "read extra.txt", ("--tools", Path(sys.executable).name, "python3", "python")),
            (start + pool.format("fork"), "read extra.txt", ()),
            (start + pool.format("spawn"), "read extra.txt", ()),
        ):
            with self.subTest(script=script):
                (self.a / "bad.py").write_text(script)
                reads = ("bad.py", "two.txt")
                self.assertIn(told, self.step(self.a, "bad.py", reads=reads, writes=("target/out.a",), more=more))
                self.assertEqual(self.entries(), [])
                self.assertIn(told, self.step(self.a, "bad.py", reads=reads, writes=("target/out.a",), more=more, code=1, env={"BUILD_STORE_STRICT": "1"}))

    def test_a_pinned_folder_may_be_read_and_filled(self):
        (self.a / "in").mkdir()
        (self.a / "pin.py").write_text("from pathlib import Path\nPath('in/x').write_text('x')\nPath('target/out.a').write_text(Path('in/x').read_text())\n")
        self.assertEqual(self.step(self.a, "pin.py", reads=("pin.py",), more=("--pinned", "in")), "")
        self.assertEqual(len(self.entries()), 1)

    def test_a_step_that_fails_or_writes_too_little_is_not_kept(self):
        self.step(self.a, env={"DIE": "1"}, code=7)
        self.assertEqual(self.entries(), [])
        self.step(self.a, writes=("target/out.*", "target/never"), code=1)
        self.assertEqual(self.entries(), [])
        self.step(self.a)
        self.assertEqual(self.ran(), 3)

    def test_killed_in_the_middle(self):
        first = subprocess.Popen(self.words(), cwd=self.a, env=dict(self.env, SLOW="60"), stderr=subprocess.DEVNULL, start_new_session=True)
        while not self.ran():
            time.sleep(.02)
        second = subprocess.Popen(self.words(), cwd=self.b, env=self.env, stderr=subprocess.PIPE, text=True)
        self.assertIn("waiting for it", second.stderr.readline())
        os.killpg(first.pid, signal.SIGKILL)
        first.wait()
        # The lock went with the process that held it.
        second.communicate(timeout=30)
        self.assertEqual((second.returncode, self.ran()), (0, 2))
        self.assertEqual((self.b / "target/out.a").read_text(), "12")
        self.step(self.a)
        self.assertEqual(self.ran(), 2)

    def test_killed_while_it_is_put_away(self):
        with self.opened() as store:
            Path("target/out.a").write_text("half")
            real, build_store.clone = build_store.clone, self.stop
            try:
                with self.assertRaises(KeyboardInterrupt):
                    store.put("key", "toy", [], ["target/out.a"])
            finally:
                build_store.clone = real
            self.assertIsNone(store.get("key"))

    @staticmethod
    def stop(source, target):
        Path(target).write_text("ha")
        raise KeyboardInterrupt

    def test_an_update_of_the_tools_between_two_steps(self):
        self.step(self.a)
        # What the store remembers of the tools is from before the update.
        for kept in (self.work / f"store/v{build_store.FORMAT}/tools").iterdir():
            kept.write_text(json.dumps(["an older Python", "numpy==1"]))
        self.assertIn("was updated", self.step(self.b))
        self.assertEqual(len(self.entries()), 1)
        self.assertIn("from the store", self.step(self.b))
        self.assertEqual(self.ran(), 2)

    def test_two_at_once_run_it_once(self):
        both = [subprocess.Popen(self.words(), cwd=here, env=dict(self.env, SLOW="1"), stderr=subprocess.DEVNULL) for here in (self.a, self.b)]
        self.assertEqual([one.wait() for one in both], [0, 0])
        self.assertEqual(self.ran(), 1)
        self.assertEqual((self.a / "target/out.a").read_text(), (self.b / "target/out.a").read_text())

    def test_a_damaged_file_is_made_again(self):
        self.step(self.a)
        for blob in self.blobs():
            blob.chmod(0o644)
            blob.write_bytes(b"?" * blob.stat().st_size)
        self.step(self.b)
        self.assertEqual((self.ran(), (self.b / "target/out.a").read_text()), (2, "12"))
        shutil.rmtree(self.b / "target")
        (self.b / "target").mkdir()
        self.step(self.b)
        self.assertEqual((self.ran(), (self.b / "target/out.a").read_text()), (2, "12"))

    def test_off(self):
        self.assertEqual(self.step(self.a, env={"BUILD_STORE": "off"}), "")
        self.assertEqual((self.a / "target/out.a").read_text(), "12")
        self.assertFalse((self.work / "store").exists())
        self.step(self.a, env={"BUILD_STORE": "off", "DIE": "1"}, code=7)

    @contextlib.contextmanager
    def opened(self, limit=1000):
        before = os.getcwd()
        os.chdir(self.a)
        try:
            with contextlib.redirect_stderr(io.StringIO()):
                yield build_store.Store(self.work / "store", limit)
        finally:
            os.chdir(before)

    def test_a_full_store_drops_what_was_used_longest_ago(self):
        with self.opened() as store:
            shared = Path("target/shared")
            shared.write_bytes(b"s" * 100)
            for i in range(4):
                Path(f"target/{i}").write_bytes(bytes([i]) * 200)
                store.put(f"key{i}", "toy", [], [f"target/{i}", shared])
                os.utime(store.entries / f"key{i}.json", (i, i))
            self.assertEqual(store.size(), 900)
            # Number 0 is the oldest, until somebody uses it.
            self.assertTrue(store.get("key0"))
            Path("target/4").write_bytes(b"4" * 200)
            store.put("key4", "toy", [], ["target/4", shared])
            self.assertEqual([bool(store.get(f"key{i}")) for i in range(5)], [True, False, True, True, True])
            self.assertEqual(store.size(), 900)
            Path("target/big").write_bytes(b"b" * 950)
            store.put("big", "toy", [], ["target/big"])
            self.assertIsNone(store.get("big"))
            self.assertEqual(store.size(), 900)

    def test_nothing_goes_while_somebody_reads(self):
        with self.opened() as store:
            for i in range(3):
                Path(f"target/{i}").write_bytes(bytes([i]) * 200)
                store.put(f"key{i}", "toy", [], [f"target/{i}"])
            words = [sys.executable, "-B", TOOL, "trim", "0.0000002"]
            with store.held():
                sweep = subprocess.Popen(words, env=self.env)
                time.sleep(.7)
                self.assertIsNone(sweep.poll())
                self.assertEqual(store.size(), 600)
            self.assertEqual(sweep.wait(timeout=20), 0)
            self.assertLessEqual(store.size(), 200)

    def test_files_that_a_list_names_go_with_it_and_a_damaged_one_does_not_spread(self):
        name = build_store.digest(self.a / "one.txt")
        script = (f"from pathlib import Path\nkept = Path('target/kept/{name}.txt')\nkept.parent.mkdir(exist_ok=True)\n"
                  "if not kept.exists():\n    kept.write_text('1')\nPath('target/list').write_text(f'{kept}\\n')\n")
        options = dict(reads=("part.py",), writes=(), more=("--parts", "target/list", "--lister", "cat"))
        for here in (self.a, self.b):
            (here / "part.py").write_text(script)
        kept = self.a / f"target/kept/{name}.txt"
        kept.parent.mkdir()
        kept.write_text("?")
        self.assertIn("does not hold what its name says", self.step(self.a, "part.py", **options))
        self.assertEqual(self.entries(), [])
        kept.unlink()
        self.step(self.a, "part.py", **options)
        self.assertIn("from the store", self.step(self.b, "part.py", **options))
        self.assertEqual((self.b / f"target/kept/{name}.txt").read_text(), "1")
        self.assertIn("needs a --lister", self.step(self.b, "part.py", code=1, reads=("part.py",), writes=(), more=("--parts", "target/list")))

    def test_a_result_that_must_be_the_same_everywhere_comes_from_the_other_machine(self):
        self.step(self.a, more=("--anywhere",))
        entry, = self.entries()
        said = "\n".join(json.loads(entry.read_text())["inputs"])
        self.assertNotIn(sys.platform, said)
        self.assertNotIn("python [", said)
        there, here = str(self.work / "store"), {"BUILD_STORE": str(self.work / "mine")}
        # Another machine with a store of its own. Without --anywhere it does not even ask.
        self.step(self.b, env={**here, "BUILD_STORE_FROM": there})
        self.assertEqual(self.ran(), 2)
        (self.b / "target/out.a").unlink()
        self.assertIn("from the store", self.step(self.b, more=("--anywhere",), env={**here, "BUILD_STORE_FROM": there}))
        self.assertEqual((self.ran(), (self.b / "target/out.a").read_text()), (2, "12"))
        # Now it has them itself.
        self.assertIn("from the store", self.step(self.b, more=("--anywhere",), env=here))
        # The other one knows nothing of these inputs, or does not answer. Then nothing is made here either.
        for one, source in (("3", there), ("4", str(self.work / "nowhere"))):
            (self.b / "one.txt").write_text(one)
            self.assertIn("must be the same on every machine", self.step(self.b, more=("--anywhere",), env={**here, "BUILD_STORE_FROM": source}, code=1))
        self.assertEqual(self.ran(), 2)

    def test_what_this_machine_made_itself_gives_way_to_the_other_machines(self):
        there, here = str(self.work / "store"), {"BUILD_STORE": str(self.work / "mine")}
        self.step(self.a, more=("--anywhere",))
        entry, = self.entries()
        # The other machine's differs a little, as another processor's would.
        known = json.loads(entry.read_text())
        self.step(self.b, more=("--anywhere",), env={**here, "BUILD_STORE_FROM": "off"})
        theirs = build_store.digest(self.a / "target/out.b")
        known["files"] = [[path, theirs, os.path.getsize(self.a / "target/out.b"), mode] for path, _, _, mode in known["files"]]
        entry.write_text(json.dumps(known))
        subprocess.run([sys.executable, "-B", TOOL, "from", there], cwd=self.b, env={**self.env, **here}, check=True, capture_output=True)
        # Said once, it holds for every checkout from then on.
        for here_too in (self.b, self.a):
            self.assertIn("from the store", self.step(here_too, more=("--anywhere",), env=here))
            self.assertEqual((here_too / "target/out.a").read_text(), "x")
        self.assertEqual(self.ran(), 2)

    def test_a_damaged_file_of_the_other_machine_is_not_taken(self):
        self.step(self.a, more=("--anywhere",))
        for blob in self.blobs():
            blob.chmod(0o644)
            blob.write_bytes(b"?" * blob.stat().st_size)
        here = {"BUILD_STORE": str(self.work / "mine"), "BUILD_STORE_FROM": str(self.work / "store")}
        self.assertIn("is damaged", self.step(self.b, more=("--anywhere",), env=here, code=1))
        self.assertEqual((self.ran(), (self.b / "target/out.a").exists()), (1, False))

    def test_a_folder_of_its_own_among_the_temporary_ones(self):
        """A step may work in one, with programs that are not Python."""
        script = "import subprocess, tempfile\nfrom pathlib import Path\nwith tempfile.TemporaryDirectory() as work:\n    (Path(work) / 'deep/er').mkdir(parents=True)\n" \
                 "    subprocess.run(['cp', 'one.txt', work], check=True)\n    found, = Path(work).glob('*.txt')\n    text = found.read_text()\n" \
                 "Path('target/out.a').write_text(text)\n"
        for here in (self.a, self.b):
            (here / "aside.py").write_text(script)
        options = dict(reads=("aside.py", "one.txt"), writes=("target/out.a",))
        self.assertIn("It started cp", self.step(self.a, "aside.py", **options))
        self.assertEqual(self.step(self.a, "aside.py", more=("--tools", "cp"), **options), "")
        self.assertIn("from the store", self.step(self.b, "aside.py", more=("--tools", "cp"), **options))
        # Somebody else's folder there is still somebody else's.
        with tempfile.TemporaryDirectory() as other:
            (Path(other) / "x.txt").write_text("x")
            (self.a / "aside.py").write_text(f"open('{other}/x.txt')\n" + script)
            self.assertIn("x.txt, which its inputs do not name", self.step(self.a, "aside.py", more=("--tools", "cp"), **options))

    def test_what_has_no_part_in_the_result_is_named_apart(self):
        script = "from pathlib import Path\nPath('two.txt').read_text(), list(Path('in').iterdir())\nPath('target/out.a').write_text('a')\n"
        for here in (self.a, self.b):
            (here / "aside.py").write_text(script)
            (here / "in").mkdir()
        options = dict(reads=("aside.py",), writes=("target/out.a",), more=("--besides", "two.txt", "in"))
        self.assertEqual(self.step(self.a, "aside.py", **options), "")
        (self.b / "two.txt").write_text("other")
        self.assertIn("from the store", self.step(self.b, "aside.py", **options))

    def test_every_line_of_a_stamp_counts(self):
        blob = subprocess.check_output(["git", "hash-object", "one.txt"], cwd=self.a, text=True).strip()
        reads = [name for name in READS if name != "one.txt"]
        for here, moon in ((self.a, "full"), (self.b, "full"), (self.b, "new")):
            (here / "stamp").write_text(f"{blob} one.txt\n{{\"moon\": \"{moon}\"}}\n")
            self.step(here, reads=reads, more=("--reads-of", "stamp"))
        self.assertEqual(self.ran(), 2)
        # And the files behind its names are looked at, not the hashes beside them.
        (self.a / "one.txt").write_text("9")
        self.step(self.a, reads=reads, more=("--reads-of", "stamp"))
        self.assertEqual((self.a / "target/out.a").read_text(), "92")

    def test_a_step_with_a_mark_of_its_own_finds_its_file_only_without_a_store(self):
        (self.a / "mark.py").write_text("from pathlib import Path\np = Path('target/out.a')\np.write_text(('kept ' + p.read_text()) if p.is_file() else 'made')\n")
        options = dict(reads=("mark.py",), writes=("target/out.a",), more=("--own-mark",))
        (self.a / "target/out.a").write_text("old")
        self.step(self.a, "mark.py", env={"BUILD_STORE": "off"}, **options)
        self.assertEqual((self.a / "target/out.a").read_text(), "kept old")
        self.step(self.a, "mark.py", **options)
        self.assertEqual((self.a / "target/out.a").read_text(), "made")

    def test_the_help_says_it_all(self):
        done = subprocess.run([sys.executable, "-B", TOOL, "--help"], capture_output=True, text=True)
        self.assertEqual((done.returncode, done.stdout.strip()), (0, build_store.__doc__.strip()))

    def test_the_report_names_the_steps(self):
        self.step(self.a)
        said = subprocess.run([sys.executable, "-B", TOOL, "report"], cwd=self.a, env=self.env, capture_output=True, text=True, check=True).stdout
        self.assertIn("toy", said)
        entry, = self.entries()
        self.assertTrue(any(line.endswith(" one.txt") for line in json.loads(entry.read_text())["inputs"]))


@unittest.skipUnless(shutil.which("glslc"), "needs glslc")
class Shaders(Checkouts):
    def test_a_shader_by_what_it_includes(self):
        for here in (self.a, self.b):
            (here / "lib").mkdir()
            (here / "lib/colour.glsl").write_text("const vec4 colour = vec4(1);\n")
            (here / "toy.frag").write_text('#version 450\n#extension GL_GOOGLE_include_directive : require\n#include "colour.glsl"\nlayout(location = 0) out vec4 o;\nvoid main() { o = colour; }\n')
        words = [sys.executable, "-B", TOOL, "shader", "target/toy.spv", "--", "glslc", "-O", "-Itarget", "-Ilib", "toy.frag"]

        def compiled(here):
            subprocess.run(words, cwd=here, env=self.env, check=True)
            return (here / "target/toy.spv").read_bytes()

        first = compiled(self.a)
        self.assertEqual((compiled(self.b), len(self.entries())), (first, 1))
        # A file that now comes first on the way to the include counts, though nothing that was there has changed.
        (self.b / "target/colour.glsl").write_text("const vec4 colour = vec4(0.5);\n")
        self.assertNotEqual(compiled(self.b), first)
        self.assertEqual(len(self.entries()), 2)
        subprocess.run([*words[words.index("--") + 1:], "-o", "plain.spv"], cwd=self.b, check=True)
        self.assertEqual((self.b / "plain.spv").read_bytes(), (self.b / "target/toy.spv").read_bytes())

    def test_a_mac_gets_the_metal_with_it(self):
        fake = self.work / "bin"
        fake.mkdir()
        (fake / "spirv-cross").write_text("""#!/bin/sh
echo "$*" >>"$RUNS"
[ "$1" = --version ] || { shift; while [ "$1" != --output ]; do shift; done; echo metal >"$2"; }
""")
        (fake / "spirv-cross").chmod(0o755)
        env = dict(self.env, PATH=f"{fake}:{self.env['PATH']}")
        words = [sys.executable, "-B", TOOL, "shader", "target/toy.frag.spv", "--metal", "--msl-version", "20100", "--msl-decoration-binding", "--",
                 "glslc", "-O0", "toy.frag"]
        for here in (self.a, self.b):
            (here / "toy.frag").write_text("#version 450\nvoid main() {}\n")
            subprocess.run(words, cwd=here, env=env, check=True)
            self.assertEqual((here / "target/toy.frag.metal").read_text(), "metal\n")
        said = [line for line in self.runs.read_text().splitlines() if line != "--version"]
        self.assertEqual(said, ["target/toy.frag.spv --msl --msl-version 20100 --msl-decoration-binding --output target/toy.frag.metal"])


@unittest.skipUnless(shutil.which("ffmpeg"), "needs ffmpeg")
class Sounds(Checkouts):
    def test_a_sound_is_decoded_once(self):
        fake = self.work / "bin"
        fake.mkdir()
        (fake / "ffmpeg").write_text(f'#!/bin/sh\necho "$1" >>"$RUNS"\nexec {shutil.which("ffmpeg")} "$@"\n')
        (fake / "ffmpeg").chmod(0o755)
        env = dict(self.env, PATH=f"{fake}:{self.env['PATH']}")
        for here in (self.a, self.b):
            with wave.open(str(here / "one.wav"), "wb") as sound:
                sound.setparams((2, 2, 24000, 0, "NONE", ""))
                sound.writeframes(bytes(range(200)) * 48)
            (here / "list").write_text("somehash 1 one.wav target/one.pcm\nsomehash 2 one.wav target/two.pcm\n")
            subprocess.run([sys.executable, "-B", TOOL, "sounds", "list"], cwd=here, env=env, check=True)
            self.assertEqual((here / "target/one.pcm.sha256").read_text(), "somehash\n")
        self.assertEqual(self.runs.read_text().split().count("-nostdin"), 2)
        for name, channels in (("one", 1), ("two", 2)):
            subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-i", "one.wav", "-ac", str(channels), "-ar", "48000", "-f", "s16le", "plain.pcm", "-y"], cwd=self.b, check=True)
            self.assertEqual((self.b / f"target/{name}.pcm").read_bytes(), (self.b / "plain.pcm").read_bytes())


if __name__ == "__main__":
    unittest.main()
