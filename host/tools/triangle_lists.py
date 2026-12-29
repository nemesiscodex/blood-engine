#!/usr/bin/env -S uv run --with numpy --with scipy --with meshoptimizer python3
"""Put a mesh's triangles in a better order, and make shorter lists of them for when it is further away.

A graphics card remembers the last few vertices it has worked out. In a poor order it works out each vertex more than once. It
also works on four pixels or more for every triangle that touches one, so triangles of a pixel or two are slow and show nothing.
The shorter lists use the same vertices, so bones and paint stay as they are, and no surface moves by more than the list's own
error. Give an error of 0 for the whole mesh in its better order.

VERTICES holds rows of little-endian 32-bit floats and INDICES 32-bit numbers, three for each triangle. OUT is all 32-bit
numbers: how many lists there are, then for each its error in micrometres, how many indices it has before the tail and how many
in all, then the lists one after another. `tools.read_triangle_lists` reads it and `tools.coarsest` picks a list.
"""
# Python, because the meshoptimizer wheel leaves the triangles out: Garland and Heckbert's quadrics, which only ever pull one
# vertex onto another.
import argparse
import ctypes
from pathlib import Path

import numpy as np

# Two sides of a cut do not always quite meet. Closer than this, in metres, they count as one place.
GAP = .0005
# What a wrong normal and a wrong place on the paint count for, in metres: a normal at right angles, a whole picture.
NORMAL, PAINT = .002, .02


def ordered(corners, memory=16):
    """The same triangles, each beside those that share its corners.

    This is Tipsify (Sander, Nehab and Barczak 2007): go round one vertex after the other, next to one that is still remembered.
    """
    if not len(corners):
        return corners
    corners = corners.astype(np.int64)
    faces = corners.reshape(-1, 3)
    low, count = corners.min(), np.ptp(corners) + 1
    order = np.argsort(corners, kind="stable") // 3
    starts = np.searchsorted(np.sort(corners), np.arange(low, low + count + 1)).tolist()
    round_, faces, left = order.tolist(), (faces - low).tolist(), np.bincount(corners - low, minlength=count).tolist()
    bent, clock, done, out, ahead, scan = [0] * count, memory + 1, [False] * len(faces), [], [], 0
    at = faces[0][0]
    while at is not None:
        near = []
        for face in round_[starts[at]:starts[at + 1]]:
            if done[face]:
                continue
            done[face] = True
            out.append(face)
            for vertex in faces[face]:
                ahead.append(vertex)
                near.append(vertex)
                left[vertex] -= 1
                if clock - bent[vertex] > memory:
                    bent[vertex] = clock
                    clock += 1
        # The one that was worked out longest ago and will still be remembered once its own triangles are drawn.
        at, best = None, -1
        for vertex in near:
            if left[vertex] > 0:
                age = clock - bent[vertex]
                rank = age if age + 2 * left[vertex] <= memory else 0
                if rank > best:
                    at, best = vertex, rank
        while at is None and ahead:
            vertex = ahead.pop()
            at = vertex if left[vertex] > 0 else None
        while at is None and scan < count:
            at = scan if left[scan] > 0 else None
            scan += 1
    return corners.reshape(-1, 3)[out].reshape(-1)


def welded(places):
    """The same places, with those that nearly meet in their middle."""
    from scipy.sparse import coo_matrix
    from scipy.sparse.csgraph import connected_components
    from scipy.spatial import cKDTree

    pairs = cKDTree(places).query_pairs(GAP, output_type="ndarray")
    count, group = connected_components(coo_matrix((np.ones(len(pairs)), pairs.T), (len(places),) * 2), directed=False)
    middles = np.stack([np.bincount(group, places[:, axis], count) for axis in range(3)], 1) / np.bincount(group)[:, None]
    return middles[group]


def shorter(indices, places, looks, error):
    """Fewer triangles, none of them further than `error` metres from where the old ones were."""
    from meshoptimizer._loader import lib

    floats, words, size = ctypes.POINTER(ctypes.c_float), ctypes.POINTER(ctypes.c_uint), ctypes.c_size_t
    # The wheel declares this one with an argument too few.
    simplify = lib.meshopt_simplifyWithAttributes
    simplify.restype = size
    simplify.argtypes = [words, words, size, floats, size, size, floats, size, floats, size, ctypes.POINTER(ctypes.c_ubyte), size, ctypes.c_float,
                         ctypes.c_uint, floats]
    absolute = 4    # meshopt_SimplifyErrorAbsolute
    indices = np.ascontiguousarray(indices, "<u4")
    places, looks = np.ascontiguousarray(places, "<f4"), np.ascontiguousarray(looks, "<f4")
    weights = np.array([NORMAL] * 3 + [PAINT] * 2, "<f4")
    out = np.zeros_like(indices)
    kept = simplify(out.ctypes.data_as(words), indices.ctypes.data_as(words), len(indices), places.ctypes.data_as(floats), len(places), 12,
                    looks.ctypes.data_as(floats), looks.strides[0], weights.ctypes.data_as(floats), len(weights), None, 0, error, absolute, None)
    return out[:kept]


def coarsen(vertices, layout, body, tail, errors):
    """[(error, body, tail)], each in its better order. `vertices` is a row for each vertex, and `layout` says at which column
    its place, its normal and its place on the paint begin."""
    place, normal, paint = layout
    if any(errors):
        places = welded(vertices[:, place:place + 3].astype(float))
        looks = np.concatenate([vertices[:, normal:normal + 3], vertices[:, paint:paint + 2]], 1)
    return [(error, *(ordered(shorter(part, places, looks, error) if error and len(part) else part) for part in (body, tail))) for error in errors]


def write(path, lists):
    head = [len(lists)]
    for error, body, tail in lists:
        head += [round(error * 1e6), len(body), len(body) + len(tail)]
    np.concatenate([np.array(head, "<u4"), *(part for _, *parts in lists for part in parts)]).astype("<u4").tofile(path)
    print(f"{path}: " + ", ".join(f"{(len(body) + len(tail)) // 3} triangles to {1000 * error:g} mm" for error, body, tail in lists))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("vertices", type=Path, metavar="VERTICES")
    parser.add_argument("indices", type=Path, metavar="INDICES")
    parser.add_argument("out", type=Path, metavar="OUT")
    parser.add_argument("--stride", type=int, required=True, help="floats in a vertex")
    parser.add_argument("--place", type=int, required=True, help="which float of a vertex, from 0, is the first of its place in metres (three)")
    parser.add_argument("--normal", type=int, required=True, help="the same for its normal (three)")
    parser.add_argument("--paint", type=int, required=True, help="the same for its place on the picture it wears, 0 to 1 (two)")
    parser.add_argument("--errors", type=float, nargs="+", required=True, metavar="METRES",
                        help="how far a surface may move, a list for each, rising. 0 leaves nothing out")
    parser.add_argument("--tail", type=int, metavar="FIRST", help="indices from this one on are a part that can be left undrawn, such as "
                        "something in a hand. They stay last in every list")
    args = parser.parse_args()
    vertices, indices = np.fromfile(args.vertices, "<f4"), np.fromfile(args.indices, "<u4")
    layout, tail = (args.place, args.normal, args.paint), len(indices) if args.tail is None else args.tail
    if args.stride < 1 or len(vertices) % args.stride or any(not 0 <= at <= args.stride - many for at, many in zip(layout, (3, 3, 2))):
        parser.error("the layout does not fit the vertices")
    vertices = vertices.reshape(-1, args.stride)
    if not len(indices) or len(indices) % 3 or indices.max() >= len(vertices) or tail % 3 or not 0 <= tail <= len(indices):
        parser.error("the indices or --tail are not whole triangles over these vertices")
    if args.errors != sorted(set(args.errors)) or args.errors[0] < 0:
        parser.error("--errors must rise from 0 or more")
    write(args.out, coarsen(vertices, layout, indices[:tail], indices[tail:], args.errors))


if __name__ == "__main__":
    main()
