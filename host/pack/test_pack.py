"""The packing side, against the reader in Blood. Run it with ./host/pack-check. All data is made here."""
import hashlib
import io
import json
import math
import os
from pathlib import Path
import platform
import random
import struct
import subprocess
import sys
import tempfile
import unittest

sys.dont_write_bytecode = True
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import numpy as np
from PIL import Image

import make_folder
import pack_files
import pack_folder
import pack_layers
import pack_sound

PACKER = str(HERE.parent / "target/packer")
COMPRESS = str(HERE.parent / "target/compress")


def tone(frames, pitches, rate=48_000):
    """Sines side by side, one in each channel."""
    t = np.arange(frames) / rate
    return np.stack([8000 * np.sin(2 * np.pi * pitch * t) for pitch in pitches], axis=1).round().astype("<i2").tobytes()


def hills(side, seed=3):
    """A smooth RGBA picture with some grain."""
    y, x = np.mgrid[:side, :side] / side
    grain = np.random.default_rng(seed).integers(0, 9, (side, side, 4))
    planes = [90 + 80 * np.sin(7 * x + 3 * y), 120 + 60 * np.cos(5 * y), 60 + 90 * x, np.full_like(x, 200)]
    return np.clip(np.stack(planes, axis=2) + grain, 0, 255).astype("u1")


def mesh(rows=60):
    """A GLB with a sheet of triangles: places, slopes and corners, in an order that is not the packer's."""
    y, x = np.mgrid[:rows, :rows].astype("<f4")
    z = np.sin(x / 7) * np.cos(y / 9)
    places = np.stack([x, y, z], axis=2).reshape(-1, 3).astype("<f4")
    slopes = np.stack([np.gradient(z, axis=1), np.gradient(z, axis=0), np.ones_like(z)], axis=2).reshape(-1, 3).astype("<f4")
    a = (np.arange(rows - 1)[:, None] * rows + np.arange(rows - 1)).ravel()
    corners = np.stack([a, a + 1, a + rows, a + 1, a + rows + 1, a + rows], axis=1).ravel().astype("<u4")
    tables, views, accessors, body = [corners, places, corners[::-1].copy(), slopes], [], [], b""
    for table in tables:
        flat = table.ndim == 1
        views.append({"buffer": 0, "byteOffset": len(body), "byteLength": table.nbytes})
        accessors.append({"bufferView": len(views) - 1, "componentType": 5125 if flat else 5126, "count": len(table), "type": "SCALAR" if flat else "VEC3"})
        body += table.tobytes()
    head = json.dumps({"asset": {"version": "2.0"}, "buffers": [{"byteLength": len(body)}], "bufferViews": views, "accessors": accessors}).encode()
    head += b" " * (-len(head) % 4)
    return struct.pack("<4sIIII", b"glTF", 2, 28 + len(head) + len(body), len(head), 0x4E4F534A) + head + struct.pack("<II", len(body), 0x004E4942) + body


def tables_of(glb):
    """What each accessor of a GLB reads."""
    size, = struct.unpack_from("<I", glb, 12)
    head, body = json.loads(glb[20:20 + size]), glb[28 + size:]
    views = [head["bufferViews"][row["bufferView"]] for row in head["accessors"]]
    return [body[view["byteOffset"]:view["byteOffset"] + view["byteLength"]] for view in views]


def cut(picture):
    """The four layers of a picture."""
    return [picture[q // 2::2, q % 2::2].tobytes() for q in range(4)]


class InFolder(unittest.TestCase):
    """Each test has a folder of its own and runs in it."""

    def setUp(self):
        held = tempfile.TemporaryDirectory()
        self.addCleanup(held.cleanup)
        self.addCleanup(os.chdir, os.getcwd())
        os.chdir(held.name)
        self.top = Path(held.name)

    def check(self, rows):
        Path("rows").write_text(rows)
        return subprocess.run([PACKER, "check", "rows"], capture_output=True, text=True)


class PackTest(InFolder):
    def files(self):
        """One of every kind, with its Kind."""
        picture = hills(128)
        Path("art").mkdir()
        Path("art/raw.rgba").write_bytes(picture.tobytes())
        subprocess.run([COMPRESS, "--size", "128x128", "art/raw.rgba", "art/wall.dds"], check=True, stdout=subprocess.DEVNULL)
        rows = np.cumsum(np.random.default_rng(1).normal(0, .01, (90_000, 4)), axis=0).astype("<f4")
        made = {
            "art/sheet.rgba": (picture.tobytes(), "wide=128"),
            "art/mesh.glb": (mesh(), ""),
            "art/a list.f32": (rows.tobytes(), ""),
            "art/noise.bin": (random.Random(5).randbytes(3000), ""),
            "art/looks.bin": (b"BPACK1PT" + random.Random(6).randbytes(3000), ""),
            "art/empty": (b"", ""),
            "art/step.pcm": (tone(2000, [300]), "channels=1"),
            "art/song.pcm": (tone(40_000, [440, 1000]), "channels=2"),
            "art/wind.pcm": (tone(30_000, [120]), "channels=1 loops"),
            "art/post.spv": (bytes(4000), ""),
            "art/own.bin": (bytes(4000), "plain"),
        }
        for name, (data, _) in made.items():
            Path(name).write_bytes(data)
        return {**{name: pack_files.Kind.of(words) for name, (_, words) in made.items()}, "art/wall.dds": pack_files.Kind()}

    def test_every_file_comes_back_through_the_reader(self):
        kinds = self.files()
        found = pack_files.pack_all(kinds, pack_files.Kept("kept"))
        for name in ("art/empty", "art/post.spv", "art/own.bin"):
            self.assertEqual(str(found[name]), name)
        for name in ("art/noise.bin",):
            self.assertEqual(found[name].read_bytes(), Path(name).read_bytes())
        for name in ("art/sheet.rgba", "art/mesh.glb", "art/a list.f32", "art/step.pcm", "art/song.pcm", "art/wind.pcm", "art/wall.dds"):
            self.assertLess(found[name].stat().st_size, .95 * Path(name).stat().st_size, name)
            self.assertTrue(found[name].read_bytes().startswith(b"BPACK1"), name)
        # One that only looks packed would otherwise be read as what it looks like.
        self.assertTrue(found["art/looks.bin"].read_bytes().startswith(b"BPACK1PT"))
        self.assertNotEqual(found["art/looks.bin"].read_bytes(), Path("art/looks.bin").read_bytes())
        rows = pack_files.rows(found)
        self.assertEqual(len(rows.splitlines()), len(kinds) - 3)
        done = self.check(rows)
        self.assertEqual((done.returncode, done.stdout), (0, f"{len(kinds) - 3} files come back as they were\n"), done.stderr)

    def test_the_check_names_a_file_that_is_another(self):
        found = pack_files.pack_all(self.files(), pack_files.Kept("kept"))
        rows = pack_files.rows(found)
        for name in ("art/sheet.rgba", "art/song.pcm"):
            there = found[name]
            whole = there.read_bytes()
            other = pack_files.packed(name, bytes(reversed(Path(name).read_bytes())), pack_files.Kind(channels=2 if "song" in name else 0))[0]
            for bad in (other, whole[:-1], whole[:40] + bytes([whole[40] ^ 255]) + whole[41:]):
                there.write_bytes(bad)
                done = self.check(rows)
                self.assertEqual(done.returncode, 1)
                self.assertIn(there.name, done.stderr)
            there.write_bytes(whole)
        self.assertEqual(self.check(rows).returncode, 0)

    def test_a_mesh_keeps_its_tables(self):
        glb = mesh()
        moved, ends = pack_files.side_by_side(glb)
        self.assertEqual(tables_of(moved), tables_of(glb))
        self.assertEqual(len(ends), 2)
        self.assertEqual(struct.unpack_from("<I", moved, 8)[0], len(moved))
        for other in (b"", b"glTF", b"no mesh at all, but long enough for one"):
            self.assertEqual(pack_files.side_by_side(other), (other, []))

    def test_tiles_are_used_where_they_gain_enough(self):
        # A picture with alpha gets blocks that tiles.blood leaves to zstd.
        picture = hills(1024)
        picture[:, :, 3] = 255
        Path("raw").write_bytes(picture.tobytes())
        subprocess.run([COMPRESS, "--size", "1024x1024", "raw", "wall.dds"], check=True, stdout=subprocess.DEVNULL)
        there, worth = Path("wall.dds"), pack_files.WORTH
        plain, _ = pack_files.packed(str(there), there.read_bytes(), pack_files.Kind(), None)
        try:
            for pack_files.WORTH, letters in ((worth, b"PT"), (0, b"TI")):
                body, _ = pack_files.packed(str(there), there.read_bytes(), pack_files.Kind(), [PACKER])
                self.assertEqual(body[6:8], letters)
            self.assertLess(len(body), len(plain))
            found = pack_files.pack_all({str(there): pack_files.Kind()}, pack_files.Kept("kept"), tool=[PACKER])
            self.assertEqual(found[str(there)].read_bytes(), body)
            self.assertEqual(self.check(pack_files.rows(found)).returncode, 0)
        finally:
            pack_files.WORTH = worth
        Path("no.dds").write_bytes(bytes(5000))
        self.assertIsNone(pack_files.packed_tiles("no.dds", [PACKER]))

    def test_what_was_packed_is_kept_by_its_contents(self):
        Path("a.bin").write_bytes(bytes(5000))
        made, plain = [], pack_files.Kind()

        def around(recipe, write):
            made.append(recipe)
            self.assertEqual([path.name for path in write()], [f"{recipe}.row", recipe])

        kept = pack_files.Kept("kept", around)
        first = pack_files.pack_all({"a.bin": plain}, kept)["a.bin"]
        self.assertEqual(pack_files.pack_all({"a.bin": plain}, kept)["a.bin"], first)
        self.assertEqual(len(made), 1)
        # What the packer is told counts too, and so do the contents.
        found = pack_files.pack_all({"a.bin": pack_files.Kind(wide=25)}, kept)
        self.assertEqual(len(made), 2)
        Path("a.bin").write_bytes(bytes(5001))
        pack_files.pack_all({"a.bin": plain}, kept)
        self.assertEqual(len(made), 3)
        kept.forget_all_but(found)
        self.assertEqual(sorted(path.name for path in Path("kept").iterdir()), [made[1], f"{made[1]}.row"])

    def test_several_cores_pack_the_same_from_the_command_line(self):
        kinds = self.files()
        words = {"art/sheet.rgba": "wide=128", "art/step.pcm": "channels=1", "art/song.pcm": "channels=2", "art/wind.pcm": "channels=1 loops", "art/own.bin": "plain"}
        Path("list").write_text("".join(f"{name}\t{words[name]}\n" if name in words else f"{name}\n" for name in kinds))
        one = pack_files.pack_all(kinds, pack_files.Kept("one"))
        done = subprocess.run([sys.executable, str(HERE / "pack_files.py"), "list", "--kept", "two", "--cores", "3", "--rows", "rows"], check=True, capture_output=True, text=True)
        two = json.loads(done.stdout)
        self.assertEqual({name: Path(there).read_bytes() for name, there in two.items()}, {name: there.read_bytes() for name, there in one.items()})
        self.assertEqual(self.check(Path("rows").read_text()).returncode, 0)
        self.assertFalse((HERE / "__pycache__").exists(), "a fetched package must not change")

    def test_a_word_it_does_not_know_stops_it(self):
        for words in ("wide", "wide=x", "loops=1", "tall=3"):
            with self.assertRaises(SystemExit):
                pack_files.Kind.of(words)


class SoundTest(InFolder):
    def test_a_sound_goes_round_without_a_step(self):
        # 100 whole waves, so that its end meets its start.
        data = tone(48_000, [100])
        Path("round").write_bytes(pack_sound.packed_sound(data, 1, loops=True))
        Path("raw").write_bytes(data)
        self.assertEqual(self.check("round\tsound\traw\n").returncode, 0)

    def test_one_shorter_than_what_goes_around_it(self):
        data = tone(300, [160, 320])
        Path("round").write_bytes(pack_sound.packed_sound(data, 2, loops=True))
        Path("raw").write_bytes(data)
        self.assertEqual(self.check("round\tsound\traw\n").returncode, 0)

    def test_samples_that_do_not_fit_are_refused(self):
        for data, channels in ((b"", 1), (bytes(6), 2), (bytes(8), 3)):
            with self.assertRaises(ValueError):
                pack_sound.packed_sound(data, channels)


class LayersTest(InFolder):
    def jpeg(self, picture, halved):
        out = io.BytesIO()
        Image.fromarray(picture).convert("RGB").save(out, "JPEG", quality=92, subsampling="4:2:0" if halved else "4:4:4")
        return out.getvalue()

    def test_layers_come_back_as_pillow_cut_them(self):
        for halved in (False, True):
            large, small = self.jpeg(hills(200), halved), self.jpeg(hills(100, 8), halved)
            picture = np.asarray(Image.open(io.BytesIO(large)).convert("RGBA")).copy()
            other = np.asarray(Image.open(io.BytesIO(small)))
            layers = [np.frombuffer(layer, "u1").reshape(100, 100, 4).copy() for layer in cut(picture)]
            layers[1][:, :, 3] = other[:, :, 2]
            Path("packed").write_bytes(pack_layers.packed_layers([large, small], (200, 200), (pack_layers.OPAQUE, (1, 2), pack_layers.OPAQUE, pack_layers.OPAQUE)))
            found = {}
            for i, layer in enumerate(layers):
                Path(f"layer {i}").write_bytes(layer.tobytes())
                found[f"layer {i}"] = f"packed#{i}"
            done = self.check(pack_files.rows(found))
            self.assertEqual(done.returncode, 0, done.stderr)
            Path("layer 2").write_bytes(layers[3].tobytes())
            self.assertEqual(self.check(pack_files.rows(found)).returncode, 1)

    def test_a_size_that_has_no_layers_is_refused(self):
        with self.assertRaises(ValueError):
            pack_layers.packed_layers([b""], (3, 4))


def contents(folder):
    return {str(p.relative_to(folder)): (p.stat().st_mode & 0o777, hashlib.sha256(p.read_bytes()).hexdigest() if p.is_file() else None)
            for p in sorted(folder.rglob("*"))}


class FolderTest(InFolder):
    def folder(self):
        """A file of every kind, an empty one and one longer than a chunk."""
        dice = random.Random(3)
        game = self.top / "two-dice"
        files = {"game/a.dds": 5000, "game/b.rgba": 4096, "game/song.pcm": 40_001, "game/x.glb": 777, "game/own.box": 900, "game/names.json": 0, "game/post.spv": 2000,
                 "two-dice": 30, "licenses/a long name with spaces.txt": 12}
        for name, size in files.items():
            path = game / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes((b"BPACK1PT" if name.endswith(("dds", "rgba", "pcm")) else b"OWN" if name.endswith("box") else b"") + dice.randbytes(size))
            path.chmod(0o644)
        (game / "two-dice").chmod(0o755)
        return game

    def test_any_tar_gives_back_every_byte(self):
        game, chunk = self.folder(), pack_folder.CHUNK
        pack_folder.CHUNK = 1 << 12
        try:
            sizes = pack_folder.pack_folder(game, "out.tar.xz", packed=(*pack_folder.PACKED, b"OWN"))
        finally:
            pack_folder.CHUNK = chunk
        self.assertEqual(sorted(sizes), sorted(pack_folder.SETTINGS))
        self.assertEqual(sum(before for before, _ in sizes.values()), sum(p.stat().st_size for p in game.rglob("*") if p.is_file()))
        self.assertEqual(sizes["packed"][0], 5000 + 4096 + 40_001 + 900 + 3 * 8 + 3)
        back = self.top / "back"
        back.mkdir()
        subprocess.run(["tar", "-C", str(back), "-xf", "out.tar.xz"], check=True, umask=0o022)
        self.assertEqual(contents(back / game.name), contents(game))

    def test_the_archive_says_nothing_about_who_packed_it(self):
        pack_folder.pack_folder(self.folder(), "out.tar.xz")
        import tarfile
        with tarfile.open("out.tar.xz") as tar:
            for row in tar:
                self.assertEqual((row.uid, row.gid, row.uname, row.gname), (0, 0, "", ""))


class StarterTest(InFolder):
    TITLE = "Two Dice"

    def start(self, how, **env):
        """What the program is started with, from a folder with a space in its name."""
        top = self.top.resolve() / "my games"
        text = make_folder.starter(self.TITLE, "game", "target/dice", "play", "DICE_SAVES", "${XDG_DATA_HOME:-$HOME/.local/share}/two dice")
        make_folder.script(top / "dice", text)
        make_folder.script(top / "game/target/dice", '#!/bin/sh\necho "$PWD|$DICE_SAVES|$*|$MALLOC_ARENA_MAX$MallocLargeCache"\n')
        link = self.top / "link"
        if not link.is_symlink():
            link.symlink_to(top / "dice")
        command, cwd = {"path": ([top / "dice"], "/"), "here": (["./dice"], top), "link": ([link], "/")}[how]
        said = subprocess.run([*command, "--join", "AB CD"], cwd=cwd, env={"PATH": "/usr/bin:/bin", "HOME": "/h", **env}, capture_output=True, text=True, check=True).stdout
        return said.strip().replace(str(top), "TOP").split("|")

    def test_it_starts_from_anywhere_and_saves_in_the_players_home(self):
        for how in ("path", "here", "link"):
            with self.subTest(how=how):
                self.assertEqual(self.start(how), ["TOP/game", "/h/.local/share/two dice", "play --join AB CD", "10"])

    def test_the_player_may_name_another_place(self):
        self.assertEqual(self.start("path", DICE_SAVES="/s")[1], "/s")
        self.assertEqual(self.start("path", XDG_DATA_HOME="/d")[1], "/d/two dice")

    def test_without_words_or_a_place_to_save(self):
        text = make_folder.starter(self.TITLE, "game", "target/dice")
        self.assertIn('\nexec target/dice "$@"\n', text)
        self.assertNotIn("SAVES", text)

    def test_a_title_that_a_shell_would_read_is_refused(self):
        for title in ("a/b", 'a"b', "$a", "`a`", "", "../a"):
            with self.assertRaises(SystemExit):
                make_folder.Place(".", title)


class WholeFolderTest(InFolder):
    """A folder made from the example that plays sound, which needs SDL and no window."""

    def test_a_program_starts_from_its_folder_with_the_sdl_beside_it(self):
        program = HERE.parent / "target/sound"
        if platform.system() == "Darwin":
            linked = subprocess.run(["otool", "-L", str(program)], capture_output=True, text=True, check=True).stdout
            sdl = next(Path(line.split()[0]) for line in linked.splitlines() if "libSDL3" in line)
        else:
            linked = subprocess.run(["ldd", str(program)], capture_output=True, text=True, check=True).stdout
            sdl = next(Path(line.split()[2]) for line in linked.splitlines() if "libSDL3" in line)
        Path("names.txt").write_text("hello " * 100)
        found = {name: str(there) for name, there in pack_files.pack_all({"names.txt": pack_files.Kind()}, pack_files.Kept("kept")).items()}
        Path("packed.json").write_text(json.dumps(found))
        done = subprocess.run([sys.executable, str(HERE / "make_folder.py"), "--name", "Two Dice", "--out", "dist", "--program", str(program), "--files", "packed.json",
                               "--sdl", str(sdl), "--saves-in", "DICE_SAVES"], check=True, capture_output=True, text=True)
        report = json.loads(done.stdout)
        place = make_folder.Place("dist", "Two Dice")
        self.assertEqual(Path(report["folder"]), place.folder)
        self.assertRegex(report["macos" if make_folder.MAC else "glibc"], r"^\d+\.\d+")
        self.assertTrue((place.game / "names.txt").read_bytes().startswith(b"BPACK1"))
        self.assertIn("Independent JPEG Group", (place.licenses / "NOTICES.txt").read_text())
        for name in make_folder.BLOOD_NOTICES.values():
            self.assertGreater((place.licenses / name).stat().st_size, 500)
        self.assertTrue((place.lib / sdl.name).is_file())
        if make_folder.MAC:
            self.assertIn("@executable_path/../../../Frameworks/", subprocess.run(["otool", "-L", str(place.game / "target/sound")], capture_output=True, text=True).stdout)
            subprocess.run(["plutil", "-lint", str(place.contents / "Info.plist")], check=True, stdout=subprocess.DEVNULL)
        said = subprocess.run([str(place.starter)], env={"PATH": "/usr/bin:/bin", "HOME": str(self.top)}, check=True, capture_output=True, text=True).stdout
        self.assertEqual(json.loads(said)["frames"], 480_000)

    def test_a_file_outside_the_game_is_refused(self):
        for name in ("/etc/passwd", "../above"):
            Path("packed.json").write_text(json.dumps({name: "x"}))
            done = subprocess.run([sys.executable, str(HERE / "make_folder.py"), "--name", "A", "--out", "dist", "--program", "x", "--files", "packed.json", "--sdl", "x"],
                                  capture_output=True, text=True)
            self.assertNotEqual(done.returncode, 0)
            self.assertIn("does not lie", done.stderr)


if __name__ == "__main__":
    unittest.main()
