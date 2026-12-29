"""uv run --with numpy --with scipy --with meshoptimizer python3 -B -m unittest test_triangle_lists"""
import importlib.util
import random
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

READY = all(importlib.util.find_spec(name) for name in ("numpy", "scipy", "meshoptimizer"))
if READY:
    import numpy as np
    import triangle_lists

ERRORS = (.001, .002, .004, .008)
LAYOUT = (0, 3, 6)


def sheet(bump, gap):
    """A square metre of 2 cm squares with a bump in the middle, cut in two along y = 0 with this gap, and its paint."""
    rows, faces = [], []
    for half in (0, 1):
        base = len(rows)
        for i in range(51):
            for k in range(26):
                x, y = .02 * i, .02 * k + (gap if half else -.5)
                rows.append([x, y, bump * np.exp(-((x - .5) ** 2 + (y - .2) ** 2) / .002), 0, 0, 1, x, y, half])
        for i in range(50):
            for k in range(25):
                a = base + 26 * i + k
                faces += [a, a + 26, a + 1, a + 1, a + 26, a + 27]
    return np.array(rows, "<f4"), np.array(faces, "<u4")


def bent(corners, memory=16):
    """How many vertices a card that remembers this many works out."""
    when, count = {}, 0
    for corner in corners.tolist():
        if corner not in when or count - when[corner] >= memory:
            when[corner] = count
            count += 1
    return count


@unittest.skipUnless(READY, "needs numpy, scipy and meshoptimizer")
class Lists(unittest.TestCase):
    def test_a_better_order_keeps_every_triangle_and_works_out_few_vertices_twice(self):
        _, faces = sheet(0, 0)
        rows = faces.reshape(-1, 3).tolist()
        random.Random(1).shuffle(rows)
        mixed = np.array(rows, "<u4").reshape(-1)
        better = triangle_lists.ordered(mixed)
        self.assertEqual(sorted(better.reshape(-1, 3).tolist()), sorted(rows))
        self.assertGreater(bent(mixed), 4 * len(np.unique(faces)))
        self.assertLess(bent(better), 1.4 * len(np.unique(faces)))

    def test_a_flat_sheet_loses_nearly_all_its_triangles_and_a_bump_stays_until_it_is_too_small(self):
        vertices, faces = sheet(.006, .0002)
        half = len(faces) // 2
        lists = triangle_lists.coarsen(vertices, LAYOUT, faces[:half], faces[half:], ERRORS)
        for error, plain, bumped in lists:
            self.assertLess(len(plain), len(faces) // 40)
            tallest = vertices[bumped, 2].max()
            if error < .003:
                self.assertAlmostEqual(tallest, vertices[:, 2].max(), delta=error)
        self.assertGreater(len(lists[0][2]), len(lists[-1][2]))

    def test_the_two_sides_of_a_cut_keep_the_same_corners(self):
        vertices, faces = sheet(.006, .0002)
        for _, whole, _ in triangle_lists.coarsen(vertices, LAYOUT, faces, faces[:0], ERRORS):
            used = vertices[np.unique(whole)]
            seam = np.abs(used[:, 1] - .0001) < .0002
            left, right = (np.unique(used[seam & (used[:, 8] == half), 0]) for half in (0, 1))
            np.testing.assert_array_equal(left, right)

    def test_the_file_and_what_is_refused(self):
        vertices, faces = sheet(.006, .0002)
        half = len(faces) // 2
        with tempfile.TemporaryDirectory() as work:
            work = Path(work)
            vertices.tofile(work / "v.f32")
            faces.tofile(work / "i.u32")

            def run(*more, stride="9"):
                return subprocess.run([sys.executable, "-B", triangle_lists.__file__, "v.f32", "i.u32", "out.u32", "--stride", stride, "--place", "0", "--normal", "3",
                                       "--paint", "6", *more], cwd=work, capture_output=True, text=True)

            done = run("--errors", "0", "0.002", "--tail", str(half))
            self.assertEqual(done.returncode, 0, done.stderr)
            words = np.fromfile(work / "out.u32", "<u4")
            count, error, body, whole, error_2, body_2, whole_2 = words[:7].tolist()
            self.assertEqual((count, error, body, whole, error_2), (2, 0, half, len(faces), 2000))
            self.assertEqual(len(words), 7 + whole + whole_2)
            self.assertEqual(sorted(words[7:7 + body].tolist()), sorted(faces[:half].tolist()))
            self.assertTrue(0 < body_2 < whole_2 < whole)
            for told, words in (("does not fit", dict(stride="7")), ("does not fit", dict(stride="10")), ("must rise", {})):
                self.assertIn(told, run("--errors", "0.002", "0.001", **words).stderr)
            self.assertIn("whole triangles", run("--errors", "0", "--tail", "4").stderr)


if __name__ == "__main__":
    unittest.main()
