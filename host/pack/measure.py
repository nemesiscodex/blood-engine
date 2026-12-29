"""What each kind of file gains and what it costs to load, on data made here. ./host/pack-check --measure runs it.

    python3 measure.py FOLDER

A table for README.md. Zstd at the level that the packer uses stands beside it, and so does the time that std.compress.zstd takes for
that, on one core. Real art packs better or worse than this. The times say more: they hang on the kind of file and little on what is in it.
"""
import io
import json
from pathlib import Path
import subprocess
import sys

sys.dont_write_bytecode = True

import numpy as np
from PIL import Image

import pack_files
import pack_layers
from test_pack import COMPRESS, PACKER, mesh

SIDE = 2048


def clouds(side, seed, octaves):
    """A picture of rough patches in every size, as stone or wood has them."""
    dice = np.random.default_rng(seed)
    out = np.zeros((side, side))
    for octave in range(octaves):
        cells = 4 << octave
        grid = dice.normal(size=(cells + 1, cells + 1))
        at = np.arange(side) * cells / side
        low = at.astype(int)
        t = at - low
        t = t * t * (3 - 2 * t)
        rows = grid[low] * (1 - t[:, None]) + grid[low + 1] * t[:, None]
        out += (rows[:, low] * (1 - t) + rows[:, low + 1] * t) / 1.7 ** octave
    return (out - out.min()) / (out.max() - out.min())


def stone(side, seed):
    # Down to the single pixel.
    base, tint = clouds(side, seed, side.bit_length() - 2), clouds(side, seed + 50, 4)
    channels = [60 + 150 * base, 50 + 130 * base + 30 * tint, 40 + 110 * base + 50 * tint, np.full_like(base, 255)]
    return np.clip(np.stack(channels, axis=2), 0, 255).astype("u1")


def song(seconds):
    """Chords with some noise, in two channels."""
    frames = 48_000 * seconds
    out = np.zeros((frames, 2))
    dice = np.random.default_rng(4)
    for beat in range(seconds * 2):
        t = np.arange(48_000) / 48_000
        for pitch in 110 * 2 ** (dice.integers(0, 36, 4) / 12):
            wave = np.sin(2 * np.pi * pitch * t) * np.exp(-3 * t) + .3 * np.sin(4 * np.pi * pitch * t) * np.exp(-6 * t)
            part = out[beat * 24_000:beat * 24_000 + 48_000]
            part += np.outer(wave, dice.uniform(.3, 1, 2))[:len(part)]
    out += dice.normal(0, .01, out.shape)
    return (9000 * out / np.abs(out).max() * 3).astype("<i2").tobytes()


def main():
    top = Path(sys.argv[1])
    top.mkdir(parents=True, exist_ok=True)
    kept = pack_files.Kept(top / "kept")
    picture = stone(SIDE, 1)
    (top / "raw").write_bytes(picture.tobytes())
    subprocess.run([COMPRESS, "--size", f"{SIDE}x{SIDE}", str(top / "raw"), str(top / "wall.dds")], check=True, stdout=subprocess.DEVNULL)
    (top / "mesh.glb").write_bytes(mesh(300))
    (top / "sheet.rgba").write_bytes(picture.tobytes())
    (top / "song.pcm").write_bytes(song(30))
    large = stone(2 * SIDE, 2)
    file = io.BytesIO()
    Image.fromarray(large).convert("RGB").save(file, "JPEG", quality=95)
    shown = np.asarray(Image.open(file).convert("RGBA"))
    (top / "layers.rgba").write_bytes(b"".join(shown[q // 2::2, q % 2::2].tobytes() for q in range(4)))
    (top / "layers").write_bytes(pack_layers.packed_layers([file.getvalue()], (2 * SIDE, 2 * SIDE)))
    found = {
        "Mesh in a .glb, 300 x 300 points": ("mesh.glb", pack_files.pack(top / "mesh.glb", pack_files.Kind(), kept)),
        "BC7 picture of 2048 pixels, all levels": ("wall.dds", pack_files.pack(top / "wall.dds", pack_files.Kind(), kept)),
        "The same, as tiles": ("wall.dds", top / "tiles"),
        "RGBA8 picture of 2048 pixels": ("sheet.rgba", pack_files.pack(top / "sheet.rgba", pack_files.Kind(wide=SIDE), kept)),
        "Four such pictures, as the JPEG file they were cut from": ("layers.rgba", top / "layers"),
        "30 seconds of music in stereo": ("song.pcm", pack_files.pack(top / "song.pcm", pack_files.Kind(channels=2), kept)),
    }
    (top / "tiles").write_bytes(pack_files.packed_tiles(top / "wall.dds", [PACKER]))
    print("| File | Unpacked | zstd alone | Packed | One core | All cores |\n| --- | --- | --- | --- | --- | --- |")
    for name, (original, there) in found.items():
        plain = len(pack_files.zstd((top / original).read_bytes()))
        said = json.loads(subprocess.run([PACKER, "time", str(there)], check=True, capture_output=True, text=True).stdout)
        # A mesh whose tables were moved has another list of them.
        assert abs(said["bytes"] - (top / original).stat().st_size) < 200
        size = "{:.2f} MB".format
        ms = "{:.1f} ms".format
        print(f"| {name} | {size(said['bytes'] / 1e6)} | {size(plain / 1e6)} | {size(said['packed'] / 1e6)} | {ms(said['one_core_us'] / 1000)} | {ms(said['all_cores_us'] / 1000)} |")


if __name__ == "__main__":
    main()
