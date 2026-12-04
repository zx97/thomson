#!/usr/bin/env python3
"""Turn a manually joined strip into a terrain profile for the game.

The joined strips (level_0N_manually_joined.png) are the reference: the level
laid out flat, with the HUD fragments left in at the top.  This reads the
ground and the ceiling from such a strip and writes the same JSON that
terrain_from_machine.py produces, so tools/levelgen.py can pick it up without
any special case.

Usage:
    strip_profile.py level01/level_01_manually_joined.png 1 --colour 5
"""

import argparse
import json
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import png                                   # noqa: E402

GAME_H = 200
HUD_ROWS = 16          # the HUD fragments sit above the play area


def read_ppm(path):
    data = open(path, "rb").read()
    parts = data.split(b"\n", 3)
    if parts[0] != b"P6":
        raise SystemExit(f"{path}: not a binary PPM")
    width, height = map(int, parts[1].split())
    body = parts[3]
    rows = [[tuple(body[(y * width + x) * 3:(y * width + x) * 3 + 3])
             for x in range(width)] for y in range(height)]
    return width, height, rows


def load_indexed(path):
    # The strips come out of a drawing program, so they are indexed or RGBA;
    # ffmpeg normalises them to plain RGB for us.
    if not path.lower().endswith(".ppm"):
        tmp = "/dev/shm/opencode/strip_in.ppm"
        subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-y", tmp],
                       check=True)
        path = tmp
    width, height, rows = read_ppm(path)
    palette = png.RGB

    def index(colour):
        return min(range(8), key=lambda k: sum(
            (a - b) ** 2 for a, b in zip(colour, palette[k])))

    return width, height, [[index(rows[y][x]) for x in range(width)]
                           for y in range(height)]


def simplify(points, epsilon=1.5):
    """Douglas-Peucker: replace the profile by straight segments.

    The machine draws each terrain command as one straight line, so the true
    profile is piecewise linear.  The extracted one carries a pixel or two of
    noise from the recording, which makes every cell take a slightly different
    slope and leaves the trace wobbling.  Keeping only the vertices removes
    that without moving the shape.
    """
    if len(points) < 3:
        return list(range(len(points)))
    keep = [False] * len(points)
    keep[0] = keep[-1] = True
    stack = [(0, len(points) - 1)]
    while stack:
        first, last = stack.pop()
        x1, y1 = first, points[first]
        x2, y2 = last, points[last]
        dx, dy = x2 - x1, y2 - y1
        best, index = -1.0, None
        for i in range(first + 1, last):
            x, y = i, points[i]
            if dx == 0:
                distance = abs(x - x1)
            else:
                distance = abs(dy * x - dx * y + x2 * y1 - y2 * x1) / (dx * dx + dy * dy) ** 0.5
            if distance > best:
                best, index = distance, i
        if best > epsilon and index is not None:
            keep[index] = True
            stack.append((first, index))
            stack.append((index, last))
    return [i for i, flag in enumerate(keep) if flag]


def resample(points, vertices):
    """One value per column, following the simplified polyline."""
    out = [points[0]] * len(points)
    for a, b in zip(vertices, vertices[1:]):
        x1, y1 = a, points[a]
        x2, y2 = b, points[b]
        for x in range(x1, x2 + 1):
            if x2 == x1:
                out[x] = y1
            else:
                out[x] = int(round(y1 + (y2 - y1) * (x - x1) / (x2 - x1)))
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("png")
    parser.add_argument("level", type=int)
    parser.add_argument("--colour", type=int, default=5)
    parser.add_argument("--simplify", type=float, default=0.0,
                        help="Douglas-Peucker tolerance in pixels (1.5 is a "
                             "good value; 0 leaves the profile untouched)")
    parser.add_argument("--out", default=None)
    args = parser.parse_args()

    width, height, grid = load_indexed(args.png)
    ground = []
    ceiling = []
    # One value per *pixel* column: the machine draws the edge at pixel
    # resolution, so sampling one value per eight pixels turned its long
    # straight runs into eight-pixel stair treads.
    for col in range(width):
        rows = [y for y in range(HUD_ROWS, height) if grid[y][col] == args.colour]
        ground.append(rows[-1] if rows else None)
        ceiling.append(rows[0] if rows and len(rows) > 6 else None)

    # An object drawn in the terrain colour (the oil drum is magenta on the
    # magenta levels) can win the "last row" test and put a spike in the
    # profile.  A value that disagrees with both neighbours by a lot is not
    # terrain.
    for i in range(1, len(ground) - 1):
        value, left, right = ground[i], ground[i - 1], ground[i + 1]
        if None in (value, left, right):
            continue
        if abs(value - left) > 8 and abs(value - right) > 8:
            ground[i] = (left + right) // 2

    # Blanks at the head of a strip are frames where the terrain was missing;
    # they carry no information, so the strip starts at the first real column.
    while ground and ground[0] is None:
        ground.pop(0)
        ceiling.pop(0)

    if args.simplify:
        for name in ("ground", "ceiling"):
            values = [v for v in (ground if name == "ground" else ceiling) if v is not None]
            if len(values) < 3:
                continue
            array = ground if name == "ground" else ceiling
            filled = [v if v is not None else 0 for v in array]
            vertices = simplify(filled, args.simplify)
            smoothed = resample(filled, vertices)
            for i, value in enumerate(array):
                if value is not None:
                    array[i] = smoothed[i]
            print(f"  {name}: {len(vertices)} straight segments "
                  f"(was {len(filled)} points)")

    payload = {
        "scale": 1,          # one value per pixel column
        "level": args.level,
        "colour": args.colour,
        "columns": len(ground),
        "ground": ground,
        "ceiling": ceiling,
        "source": os.path.basename(args.png),
    }
    out = args.out or f"../work/data/machine_level{args.level:02d}.json"
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w") as handle:
        json.dump(payload, handle)

    real = [g for g in ground if g is not None]
    print(f"{args.png}: {width}x{height} -> {len(ground)} columns")
    print(f"  ground {min(real) if real else '-'}..{max(real) if real else '-'}, "
          f"{sum(1 for g in ground if g is None)} blank")
    print(f"  -> {out}")


if __name__ == "__main__":
    main()
