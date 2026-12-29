"""Pack a folder as one .tar.xz, each kind of file with the settings that suit it, and nothing in it changed.

    python3 pack_folder.py FOLDER OUT.tar.xz [CORES]

Every tar opens it. It is a row of xz streams, one for up to 48 MB of a kind. What pack_files.py packed already goes in as it is.
Nothing in it names the machine or the user that made it.
"""
from collections import defaultdict
from concurrent.futures import ThreadPoolExecutor
import io
import json
import lzma
import os
from pathlib import Path
import sys
import tarfile

CHUNK = 48 << 20
# How hard xz tries, and which bits of a place and of the byte before it matter: lc, lp and pb of xz.
SETTINGS = {
    "packed": (0, 3, 0, 0),
    "shaders": (9, 0, 2, 2),
    "rest": (9, 3, 0, 2),
}
# How a file begins that is packed already.
PACKED = (b"BPACK",)


def kind_of(path, packed=PACKED):
    if path.suffix in (".spv", ".metal"):
        return "shaders"
    with path.open("rb") as file:
        return "packed" if file.read(max(map(len, packed))).startswith(tuple(packed)) else "rest"


def rows(folder, paths, last=False):
    """These files as a piece of a tar. Only the last piece says that the archive ends."""
    out = io.BytesIO()
    with tarfile.open(fileobj=out, mode="w", format=tarfile.GNU_FORMAT) as tar:
        for path in paths:
            row = tar.gettarinfo(path, f"{folder.name}/{path.relative_to(folder)}" if path != folder else folder.name)
            row.uid = row.gid = 0
            row.uname = row.gname = ""
            if row.isfile():
                with path.open("rb") as file:
                    tar.addfile(row, file)
            else:
                tar.addfile(row)
        end = tar.offset
    whole = out.getvalue()
    return whole if last else whole[:end]


def squeeze(raw, kind):
    preset, lc, lp, pb = SETTINGS[kind]
    chain = [{"id": lzma.FILTER_LZMA2, "preset": preset, "dict_size": CHUNK, "lc": lc, "lp": lp, "pb": pb}]
    return lzma.compress(raw, format=lzma.FORMAT_XZ, check=lzma.CHECK_CRC32, filters=chain)


def pack_folder(folder, out, cores=1, packed=PACKED):
    """Write the archive. Returns the bytes of every kind before and after. `packed` are the beginnings of files that xz cannot make
    smaller. Each core holds one piece of 48 MB, or a larger file, and what xz makes of it."""
    folder, out = Path(folder), Path(out)
    groups, folders = defaultdict(list), [folder]
    for path in sorted(folder.rglob("*")):
        (folders if path.is_dir() else groups[kind_of(path, packed)]).append(path)
    # The folders first, then what a player looks at first.
    jobs = [("rest", folders)]
    for kind in sorted(groups, key=lambda kind: kind != "rest"):
        piece, size = [], 0
        for path in groups[kind]:
            piece.append(path)
            size += path.stat().st_size
            if size >= CHUNK:
                jobs.append((kind, piece))
                piece, size = [], 0
        if piece:
            jobs.append((kind, piece))
    sizes = defaultdict(lambda: [0, 0])

    def one(number):
        kind, paths = jobs[number]
        raw = rows(folder, paths, number == len(jobs) - 1)
        return kind, sum(p.stat().st_size for p in paths if p.is_file()), squeeze(raw, kind)

    pending = out.with_name(f"{out.name}.{os.getpid()}.tmp")
    with pending.open("wb") as file, ThreadPoolExecutor(cores) as pool:
        for kind, before, body in pool.map(one, range(len(jobs))):
            sizes[kind][0] += before
            sizes[kind][1] += len(body)
            file.write(body)
    pending.replace(out)
    return dict(sizes)


if __name__ == "__main__":
    print(json.dumps(pack_folder(Path(sys.argv[1]).resolve(), Path(sys.argv[2]), int(sys.argv[3]) if len(sys.argv) > 3 else 1)))
