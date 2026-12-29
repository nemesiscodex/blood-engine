"""Pack a game's files one by one, each in the way that suits it. The pack package reads them by their old names.

    uv run --with numpy --with zstandard python3 pack_files.py LIST --kept FOLDER [--cores 4] [--rows FILE] [--smaller --tool PROGRAM...]

LIST names a file in every line. Behind a tab stands what the packer cannot see for itself:

    art/walls.dds
    art/sheet.rgba<TAB>wide=4096          raw pixels of four bytes, so many in a row
    sound/song.pcm<TAB>channels=2         samples of 16 bits, packed as Vorbis from 50 KB on. That loses a little
    sound/wind.pcm<TAB>channels=1 loops   the same for one that goes round
    data/index.bin<TAB>plain              left as it is

It prints where each packed file lies in FOLDER, as JSON. FOLDER keeps what was packed once, by its contents, so only a changed
file takes time again. --rows writes the list that `pack.check` compares. --smaller packs square BC7 pictures by tiles.blood where that
gains enough. PROGRAM is the game or any other that hands `tiles IN OUT` to `pack.tool`, with the words that lead there.

A file is cut into chunks of 1 MB that unpack on their own, and a chunk into parts. For every part this tries the ways to lay its
numbers out that the reader can undo, and keeps the one that zstd makes the smallest. A mesh in a .glb is cut where its tables end, with
tables of one kind put side by side first: that changes where the mesh says they lie and nothing else. What does not get smaller stays
as it is, and so do shaders, which the gpu package reads itself.

Each core may take 300 MB.
"""
import argparse
from concurrent.futures import ProcessPoolExecutor
from dataclasses import astuple, dataclass
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

# Before the modules beside this one: a fetched package must not change.
sys.dont_write_bytecode = True

import numpy as np
import zstandard

import pack_sound

NAME = b"BPACK"
MAGIC = NAME + b"1PT"
CHUNK = 1 << 20
MOST_FILE = 1 << 28
# Another number packs everything anew, or the pictures of tiles.blood.
RECIPE = 1
TILES = 1
STORED, PLAIN, PLANES, STEPS, PICTURE = range(5)
LEVEL = 19
# Tiles take ten times as long to unpack as zstd's, so they have to gain this much.
WORTH = 400_000
# The bytes of a number and of a row that are worth a try.
WIDTHS = (1, 2, 4)
ROWS = (1, 2, 4, 6, 8, 12, 16, 20, 24, 28, 32, 36, 40, 48, 64, 96, 192)
SHADERS = (".spv", ".metal")


@dataclass(frozen=True)
class Kind:
    """What the packer cannot see in a file itself. See LIST above."""
    wide: int = 0
    channels: int = 0
    loops: bool = False
    plain: bool = False

    @staticmethod
    def of(words):
        kind = {}
        for word in words.split():
            name, _, value = word.partition("=")
            if name in ("wide", "channels") and value.isdigit():
                kind[name] = int(value)
            elif name in ("loops", "plain") and not value:
                kind[name] = True
            else:
                raise SystemExit(f"pack_files: what is {word}?")
        return Kind(**kind)


def zstd(raw, level=LEVEL):
    return zstandard.ZstdCompressor(level=level).compress(bytes(raw))


def fold(steps, width):
    """Small numbers for small steps either way."""
    signed = steps.astype(f"<i{width}")
    return ((signed << 1) ^ (signed >> (8 * width - 1))).astype(f"<u{width}")


def planes(numbers, width):
    """Rows of numbers as every row's first byte, then its second."""
    return np.ascontiguousarray(numbers).view("u1").reshape(len(numbers), -1, width).transpose(1, 2, 0).tobytes()


def lay(raw, layout, width, row, across):
    """What zstd gets to see of a part."""
    if layout == PLAIN:
        return raw
    count = len(raw) // row
    numbers = np.frombuffer(raw[:count * row], f"<u{width}").reshape(count, -1)
    if layout == PICTURE:
        steps = numbers.reshape(-1, across, numbers.shape[1]).astype("<i4")
        left = np.pad(steps, ((0, 0), (1, 0), (0, 0)))[:, :-1]
        above = np.pad(steps, ((1, 0), (0, 0), (0, 0)))[:-1]
        between = np.pad(above, ((0, 0), (1, 0), (0, 0)))[:, :-1]
        guess = np.clip(left + above - between, np.minimum(left, above), np.maximum(left, above))
        numbers = fold((steps - guess).astype(f"<u{width}"), width).reshape(count, -1)
    elif layout == STEPS:
        numbers = fold(np.diff(numbers, axis=0, prepend=np.zeros((1, numbers.shape[1]), numbers.dtype)), width)
    return planes(numbers, width) + raw[count * row:]


def ways(size, wide):
    """What to try on a part of so many bytes."""
    for width in WIDTHS:
        for row in ROWS:
            if row % width == 0 and row <= size:
                yield PLANES, width, row, 0
                yield STEPS, width, row, 0
    if wide:
        for width, row in ((1, 4), (2, 4)):
            if size % (row * wide) == 0:
                yield PICTURE, width, row, wide


def best_way(raw, wide):
    """The way that packs this best. A quick look at a piece of it chooses two that are then packed in full."""
    middle = len(raw) // 2 >> 20 << 20
    piece = raw[middle:middle + (1 << 20)]
    tried = sorted((len(zstd(lay(piece, *way), 3)), way) for way in ways(len(piece), wide))
    found = [(len(zstd(raw)), (PLAIN, 0, 0, 0))] + [(len(zstd(lay(raw, *way))), way) for _, way in tried[:2]]
    return min(found)[1]


def side_by_side(data):
    """A GLB with tables of one kind side by side. Returns it and where each kind ends."""
    if data[:4] != b"glTF" or len(data) < 28:
        return data, []
    size = struct.unpack_from("<I", data, 12)[0]
    head, body = json.loads(data[20:20 + size]), data[20 + size + 8:]
    views, buffers = head.get("bufferViews", []), head.get("buffers", [])
    kinds = {row["bufferView"]: (row["type"], row["componentType"]) for row in head.get("accessors", []) if "bufferView" in row}
    if len(buffers) != 1 or "uri" in buffers[0] or any("byteStride" in view or "extensions" in view for view in views):
        return data, []
    order = sorted(range(len(views)), key=lambda i: (str(kinds.get(i)), views[i].get("byteOffset", 0)))
    out, ends, last = bytearray(), [], None
    for i in order:
        if out and kinds.get(i) != last:
            ends.append(len(out))
        last = kinds.get(i)
        at = views[i].get("byteOffset", 0)
        views[i]["byteOffset"] = len(out)
        out += body[at:at + views[i]["byteLength"]]
        out += bytes(-len(out) % 4)
    buffers[0]["byteLength"] = len(out)
    text = json.dumps(head, separators=(",", ":"), ensure_ascii=False).encode()
    text += b" " * (-len(text) % 4)
    start = 12 + 8 + len(text) + 8
    whole = struct.pack("<4sIIII", b"glTF", 2, start + len(out), len(text), 0x4E4F534A) + text + struct.pack("<II", len(out), 0x004E4942) + bytes(out)
    return whole, [start] + [start + end for end in ends]


def packed_parts(data, ends=(), wide=0):
    """Chunks and parts, or the file itself when that is no larger. `ends` are where its tables end."""
    if len(data) > MOST_FILE:
        return data
    cuts = sorted({0, len(data), *ends})
    rows, bodies = [], []
    for start, end in zip(cuts, cuts[1:]):
        way = best_way(data[start:end], wide)
        at = start
        while at < end:
            to = min(end, (at // CHUNK + 1) * CHUNK)
            raw = data[at:to]
            # The last piece may be shorter than a row, or no whole lines of a picture.
            fits = way[0] == PLAIN or (len(raw) >= way[2] and (way[0] != PICTURE or len(raw) % (4 * wide) == 0))
            layout, width, row, across = way if fits else (PLAIN, 0, 0, 0)
            body = zstd(lay(raw, layout, width, row, across))
            if len(body) >= len(raw):
                layout, width, row, across, body = STORED, 0, 0, 0, raw
            rows.append(struct.pack("<IIBBHI", len(raw), len(body), layout, width, row, across))
            bodies.append(body)
            at = to
    out = MAGIC + struct.pack("<QII", len(data), CHUNK, len(rows)) + b"".join(rows) + b"".join(bodies)
    # A file that only looks packed has to be, or it would be read as what it looks like.
    return out if len(out) < len(data) or data.startswith(NAME) else data


def packed_tiles(path, tool):
    """A picture as tiles.blood packs it, or None for one that it does not know."""
    with tempfile.TemporaryDirectory() as folder:
        out = Path(folder) / "tiles"
        done = subprocess.run([*tool, "tiles", str(path), str(out)]).returncode
        if done == 3:
            return None
        if done:
            raise SystemExit(f"pack_files: {path} could not be packed as tiles")
        return out.read_bytes()


def packed(name, data, kind, tool=None):
    """The packed file, or the file itself when that is no larger, and what `pack.check` has to do with it: the words of its row
    behind the file's name. A row without a third word gets the original's name there."""
    if kind.channels and len(data) >= pack_sound.LEAST:
        return pack_sound.packed_sound(data, kind.channels, kind.loops), "sound"
    ends, suffix = [], Path(name).suffix
    if suffix == ".glb":
        data, ends = side_by_side(data)
    out = packed_parts(data, ends, kind.wide)
    if suffix == ".dds" and tool:
        tiles = packed_tiles(name, tool)
        if tiles and len(tiles) + WORTH < len(out):
            out = tiles
    return out, f"same\t{hashlib.sha256(data).hexdigest()}"


def straight(recipe, write):
    write()


class Kept:
    """A folder with what was packed once, by a recipe: a hash of all that went into it. Beside each file lies its row for the check.

    `around(recipe, write)` is called for whatever is not in the folder. It calls `write()`, which returns the files it wrote there, or
    puts the same files there from somewhere else, such as a store that several checkouts share. It has to be a function of a module,
    because other processes call it."""

    def __init__(self, folder, around=straight):
        self.folder, self.around = Path(folder), around
        self.folder.mkdir(parents=True, exist_ok=True)

    def get(self, recipe, make):
        """The file of this recipe. `make()` gives its bytes and its row, as `packed` does."""
        kept, row = self.folder / recipe, self.folder / f"{recipe}.row"

        def write():
            body, words = make()
            pending = self.folder / f"{recipe}.{os.getpid()}.tmp"
            pending.write_bytes(body)
            row.write_text(words)
            pending.replace(kept)
            return [row, kept]

        if not (kept.is_file() and row.is_file()):
            self.around(recipe, write)
        return kept

    def forget_all_but(self, found):
        """Delete what none of these packed files needs."""
        used = {str(there).partition("#")[0] for there in found.values()}
        for old in self.folder.iterdir():
            if str(old).removesuffix(".row") not in used:
                old.unlink()


def recipe_of(*words, data=b""):
    """A recipe for Kept. The format is part of each, so that a new one never finds the files of an old one."""
    return hashlib.sha256(" ".join([MAGIC.decode(), str(RECIPE), *map(str, words), ""]).encode() + data).hexdigest()[:32]


def pack(name, kind, kept, tool=None):
    """Pack one file and keep it. Returns where it lies now."""
    source = Path(name)
    data = source.read_bytes() if not kind.plain and source.suffix not in SHADERS else b""
    if len(data) < 64 and not data.startswith(NAME):
        return source
    way = [source.suffix, *astuple(kind)]
    if kind.channels:
        way.append(f"vorbis {pack_sound.QUALITY} {pack_sound.LEAST}")
    if source.suffix == ".dds" and tool:
        way.append(f"tiles {TILES} {WORTH}")
    return kept.get(recipe_of(*way, data=data), lambda: packed(name, data, kind, tool))


def pack_all(kinds, kept, cores=1, tool=None):
    """{name: the packed file} for all of {name: Kind}, the largest first. `tool` packs pictures as tiles, or nobody does."""
    names = sorted(kinds, key=lambda name: (-Path(name).stat().st_size, name))
    if cores == 1:
        return {name: pack(name, kinds[name], kept, tool) for name in names}
    count = len(names)
    with ProcessPoolExecutor(cores) as pool:
        return dict(zip(names, pool.map(pack, names, [kinds[name] for name in names], [kept] * count, [tool] * count)))


def rows(found):
    """The list for `pack.check`: every file in {name: the packed file} that is another than before. PACKED#N is layer N of what
    pack_layers.py packed."""
    out = []
    for name, there in found.items():
        file, _, layer = str(there).partition("#")
        row = Path(f"{file}.row")
        if layer:
            out.append(f"{file}\tlayer\t{layer}\t{name}")
        elif file != str(name) and row.is_file():
            words = row.read_text()
            out.append(f"{file}\t{words}" if "\t" in words else f"{file}\t{words}\t{name}")
    return "".join(f"{row}\n" for row in out)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("list", type=Path)
    parser.add_argument("--kept", type=Path, required=True)
    parser.add_argument("--cores", type=int, default=1)
    parser.add_argument("--rows", type=Path)
    parser.add_argument("--smaller", action="store_true")
    parser.add_argument("--tool", nargs="+")
    options = parser.parse_args()
    if options.smaller and not options.tool:
        parser.error("--smaller needs --tool")
    kinds = {name: Kind.of(words) for name, _, words in (line.partition("\t") for line in options.list.read_text().splitlines() if line)}
    kept = Kept(options.kept)
    found = pack_all(kinds, kept, options.cores, options.tool if options.smaller else None)
    kept.forget_all_but(found)
    if options.rows:
        options.rows.write_text(rows(found))
    print(json.dumps({name: str(there) for name, there in found.items()}))


if __name__ == "__main__":
    main()
