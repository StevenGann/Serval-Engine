#!/usr/bin/env python3
"""Turns the voxel example's two baked maps into the ROM's data, as C.

Usage: tools/make-voxel-terrain.py HEIGHT.png COLOR.png OUT.c [--preview OUT.png]

The maps are baked from a Blender scene (examples/voxel/terrain/: bake.py
renders them from terrain.blend, where the landscape is made) and committed,
so that building the game needs only Python's standard library, not Blender:
  HEIGHT.png  the ground's height, a pixel a cell: gray, 8 or 16 bits, black
              to white for the game's 0 to 255
  COLOR.png   the ground's color with its light baked in, a pixel a cell: RGB
Both are square, the same size, a power of two a side.

What it writes (declared in examples/voxel/voxel.h):
  terrain_map     the cells, row after row from the top of the pictures (the
                  far side of the world: y grows towards the viewer of the
                  maps). A cell is 16 bits, its color number in the high byte
                  and its height in the low one, so that the renderer gets
                  both with one read (examples/voxel/view.c)
  terrain_map_half, terrain_map_quarter
                  the same world at half and at a quarter of the size, for
                  the distance: a cell of them is 2 x 2 and 4 x 4 cells of
                  terrain_map, with the height of the highest of those (so no
                  peak is lost and no ridge flickers as the eye moves) and
                  the average of their colors (so far ground does not
                  sparkle)
  terrain_colors  the 256 colors: 0 is transparent (the sky shows through
                  it), then GROUND colors chosen for the picture (median
                  cut), then colors chosen for the same picture seen through
                  haze, for the fog table to choose from
  terrain_fog     for each of TERRAIN_FOG_LEVELS distances and each color,
                  the color nearest to it mixed with the haze: fog is one
                  table lookup for each span the renderer draws
  terrain_haze    the haze's color, which the sky meets at the horizon

The picture is reduced to the GBA's 15-bit colors with a random dither (from
a fixed seed: the same maps give the same file on every machine), then to
the palette. --preview writes what the game will show, from above, as a PNG.
"""

import argparse
import random
import struct
import sys
import zlib

GROUND = 200  # palette colors for the picture itself
FOG_LEVELS = 8
COARSE_LEVELS = 2  # terrain_map_half, terrain_map_quarter
HAZE = (188, 208, 228)  # 8-bit RGB


def read_png(path):
    """Returns (width, height, channels, rows): rows of ints, 8-bit samples
    (16-bit files: 16-bit samples). Gray and RGB(A), not interlaced."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit("%s: not a PNG file" % path)
    pos = 8
    packed = b""
    header = None
    while pos < len(data):
        length, kind = struct.unpack(">I4s", data[pos : pos + 8])
        body = data[pos + 8 : pos + 8 + length]
        pos += 12 + length
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            packed += body
    width, height, depth, color_type, _, _, interlace = header
    channels = {0: 1, 2: 3, 4: 2, 6: 4}.get(color_type)
    if channels is None or depth not in (8, 16) or interlace:
        sys.exit("%s: must be gray or RGB, 8 or 16 bits, not interlaced" % path)
    bpp = channels * depth // 8
    stride = width * bpp
    raw = zlib.decompress(packed)
    rows = []
    prev = bytearray(stride)
    pos = 0
    for _ in range(height):
        kind = raw[pos]
        line = bytearray(raw[pos + 1 : pos + 1 + stride])
        pos += 1 + stride
        if kind == 1:
            for i in range(bpp, stride):
                line[i] = (line[i] + line[i - bpp]) & 255
        elif kind == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 255
        elif kind == 3:
            for i in range(stride):
                left = line[i - bpp] if i >= bpp else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 255
        elif kind == 4:
            for i in range(stride):
                a = line[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa = abs(p - a)
                pb = abs(p - b)
                pc = abs(p - c)
                line[i] = (line[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        elif kind:
            sys.exit("%s: bad filter" % path)
        prev = line
        if depth == 16:
            rows.append(list(struct.unpack(">%dH" % (width * channels), line)))
        else:
            rows.append(list(line))
    return width, height, channels, depth, rows


def median_cut(points, count):
    """Splits weighted points [(r, g, b, weight)] into at most `count` boxes,
    always the box with the most spread along one axis, at its median.
    Returns the boxes: lists of points."""
    boxes = [points]

    def spread(box):
        best = (0, 0)
        for axis in range(3):
            values = [p[axis] for p in box]
            s = max(values) - min(values)
            if s > best[0]:
                best = (s, axis)
        return best

    spreads = [spread(points)]
    while len(boxes) < count:
        # The box to split: wide and populous.
        choice = -1
        most = 0
        for i, box in enumerate(boxes):
            if len(box) > 1 and spreads[i][0] > 0:
                score = spreads[i][0] ** 2 * sum(p[3] for p in box) ** 0.5
                if score > most:
                    most = score
                    choice = i
        if choice < 0:
            break
        axis = spreads[choice][1]
        box = sorted(boxes[choice], key=lambda p: p[axis])
        half = sum(p[3] for p in box) / 2
        total = 0
        cut = 1
        for i, p in enumerate(box):
            total += p[3]
            if total >= half:
                cut = i + 1
                break
        cut = max(1, min(len(box) - 1, cut))
        boxes[choice] = box[:cut]
        boxes.append(box[cut:])
        spreads[choice] = spread(box[:cut])
        spreads.append(spread(box[cut:]))
    return boxes


def mean(box):
    weight = sum(p[3] for p in box)
    return tuple(sum(p[axis] * p[3] for p in box) / weight for axis in range(3))


def nearest(colors, r, g, b):
    best = 0
    best_d = 1e18
    for j, (cr, cg, cb) in enumerate(colors):
        d = (cr - r) ** 2 * 3 + (cg - g) ** 2 * 4 + (cb - b) ** 2 * 2
        if d < best_d:
            best_d = d
            best = j
    return best


def convert(height_path, color_path):
    hw, hh, hc, hdepth, hrows = read_png(height_path)
    cw, ch, cc, cdepth, crows = read_png(color_path)
    n = hw
    if not (hw == hh == cw == ch) or n & (n - 1) or n < 64:
        sys.exit("the maps must be square, the same size, a power of two a side")
    if cc < 3 or cdepth != 8:
        sys.exit("%s: must be 8-bit RGB" % color_path)
    top = 65535 if hdepth == 16 else 255
    heights = [[(v * 255 + top // 2) // top for v in row[::hc]] for row in hrows]

    # To 15 bits, dithered: each component rounds up or down at random, in
    # proportion to how near it is.
    rnd = random.Random(1992).random
    picture = []
    counts = {}
    for row in crows:
        out = []
        for x in range(0, n * cc, cc):
            c = (
                int(row[x] * 31 / 255 + rnd())
                | int(row[x + 1] * 31 / 255 + rnd()) << 5
                | int(row[x + 2] * 31 / 255 + rnd()) << 10
            )
            out.append(c)
        picture.append(out)
        for c in out:
            counts[c] = counts.get(c, 0) + 1

    # The palette, in 5-bit components: the picture's colors, then the
    # picture's colors in haze.
    points = [(c & 31, c >> 5 & 31, c >> 10, w) for c, w in counts.items()]
    boxes = median_cut(points, GROUND)
    ground = [mean(box) for box in boxes]
    index_of = {}
    for i, box in enumerate(boxes):
        for r, g, b, _ in box:
            index_of[r | g << 5 | b << 10] = i + 1
    haze = tuple(v * 31 / 255 for v in HAZE)
    hazed = []
    for i, box in enumerate(boxes):
        weight = sum(p[3] for p in box)
        for t in (0.3, 0.55, 0.8):
            hazed.append(tuple(ground[i][a] + (haze[a] - ground[i][a]) * t for a in range(3)) + (weight,))
    in_haze = [mean(box) for box in median_cut(hazed, 255 - len(ground) - 1)]
    colors = [(0, 0, 0)] + ground + in_haze + [haze]
    colors = [tuple(min(31, int(v + 0.5)) for v in c) for c in colors]
    colors += [(0, 0, 0)] * (256 - len(colors))
    used = colors[1 : 1 + len(ground) + len(in_haze) + 1]

    tables = [list(range(256))]
    for level in range(1, FOG_LEVELS + 1):
        t = level / FOG_LEVELS
        table = [0] * 256
        for i, (r, g, b) in enumerate(used):
            table[i + 1] = 1 + nearest(
                used, r + (haze[0] - r) * t, g + (haze[1] - g) * t, b + (haze[2] - b) * t
            )
        tables.append(table)

    cells = []
    for y in range(n):
        hrow = heights[y]
        cells.append([index_of[c] << 8 | hrow[x] for x, c in enumerate(picture[y])])

    # The coarser maps: each cell the highest of 2 x 2 cells of the map
    # before it, and the palette's ground color nearest to their average.
    palette = colors[1 : 1 + len(ground)]
    found = {}
    coarse = []
    size = n
    red = [[float(v) for v in row[0 : n * cc : cc]] for row in crows]
    green = [[float(v) for v in row[1 : n * cc : cc]] for row in crows]
    blue = [[float(v) for v in row[2 : n * cc : cc]] for row in crows]
    for _ in range(COARSE_LEVELS):
        size //= 2

        def halve(rows, pick):
            return [
                [
                    pick(a[x], a[x + 1], b[x], b[x + 1])
                    for x in range(0, 2 * size, 2)
                ]
                for a, b in zip(rows[0::2], rows[1::2])
            ]

        def average(p, q, r, t):
            return (p + q + r + t) * 0.25

        heights = halve(heights, max)
        red, green, blue = halve(red, average), halve(green, average), halve(blue, average)
        level = []
        for y in range(size):
            row = []
            for x in range(size):
                key = (
                    int(red[y][x] * 31 / 255 + 0.5)
                    | int(green[y][x] * 31 / 255 + 0.5) << 5
                    | int(blue[y][x] * 31 / 255 + 0.5) << 10
                )
                index = found.get(key)
                if index is None:
                    index = found[key] = 1 + nearest(palette, key & 31, key >> 5 & 31, key >> 10)
                row.append(index << 8 | heights[y][x])
            level.append(row)
        coarse.append(level)
    return n, cells, coarse, colors, tables


def write_c(path, n, cells, coarse, colors, tables):
    haze = min(31, int(HAZE[0] * 31 / 255 + 0.5)), int(HAZE[1] * 31 / 255 + 0.5), int(HAZE[2] * 31 / 255 + 0.5)
    with open(path, "w") as f:
        f.write("// Generated by tools/make-voxel-terrain.py. Do not edit.\n")
        f.write('#include "voxel.h"\n\n')
        f.write("_Static_assert(TERRAIN_SIZE == %d, \"voxel.h's TERRAIN_SIZE\");\n" % n)
        f.write(
            '_Static_assert(TERRAIN_FOG_LEVELS == %d, "voxel.h\'s TERRAIN_FOG_LEVELS");\n\n'
            % FOG_LEVELS
        )
        f.write("const Color terrain_haze = %d;\n\n" % (haze[0] | haze[1] << 5 | haze[2] << 10))
        f.write("const Color terrain_colors[256] = {\n")
        for i in range(0, 256, 16):
            row = colors[i : i + 16]
            f.write("    " + ", ".join(str(r | g << 5 | b << 10) for r, g, b in row) + ",\n")
        f.write("};\n\n")
        f.write("const u8 terrain_fog[TERRAIN_FOG_LEVELS + 1][256] = {\n")
        for table in tables:
            f.write("    {" + ",".join(map(str, table)) + "},\n")
        f.write("};\n\n")
        maps = [("terrain_map", "TERRAIN_SIZE", cells)]
        maps.append(("terrain_map_half", "(TERRAIN_SIZE / 2)", coarse[0]))
        maps.append(("terrain_map_quarter", "(TERRAIN_SIZE / 4)", coarse[1]))
        for name, side, rows in maps:
            f.write("const u16 %s[%s * %s] = {\n" % (name, side, side))
            for row in rows:
                f.write(",".join(map(str, row)) + ",\n")
            f.write("};\n\n")


def write_png(path, n, cells, colors):
    rgb = [bytes((v * 255 + 15) // 31 for v in c) for c in colors]
    rows = [b"\0" + b"".join(rgb[c >> 8] for c in row) for row in cells]

    def chunk(kind, data):
        body = kind + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body))

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 2, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(b"".join(rows), 6)))
        f.write(chunk(b"IEND", b""))


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("height")
    parser.add_argument("color")
    parser.add_argument("out")
    parser.add_argument("--preview")
    args = parser.parse_args()
    n, cells, coarse, colors, tables = convert(args.height, args.color)
    write_c(args.out, n, cells, coarse, colors, tables)
    if args.preview:
        write_png(args.preview, n, cells, colors)


if __name__ == "__main__":
    main()
