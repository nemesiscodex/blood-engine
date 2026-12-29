"""Keep four RGBA8 layers as the JPEG files that they were cut from. jpeg.blood cuts them again while a scene loads.

This is for layers that have to reach the card uncompressed. Layer 0 to 3 is the picture of every second pixel: the left one in the
upper row of two by two, the right one, and the lower row's. Whoever cut them has to have read the files with libjpeg-turbo, as Pillow
does, and must not have changed a pixel. `pack check` compares them.
"""
import struct

MAGIC = b"BPACK1JP"
OPAQUE = (255, 0)


def packed_layers(files, size, alphas=(OPAQUE,) * 4):
    """The packed file. `size` is the width and height of the first file, which has the colors. Each of `alphas` is a layer's: which
    file it comes from, half as wide and high, and which channel of it. Both dimensions must be even."""
    width, height = size
    if width % 2 or height % 2 or not 1 <= len(files) <= 4 or len(alphas) != 4:
        raise ValueError("one to four files, four alphas and even sides")
    return (MAGIC + struct.pack(f"<QI{len(files)}I", 4 * width * height, len(files), *map(len, files))
            + b"".join(struct.pack("<II", *alpha) for alpha in alphas) + b"".join(files))
