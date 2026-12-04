#!/usr/bin/env python3
"""Rebuild a level's terrain profile from the recorded playthrough.

Frames are converted back to the native 320x200 screen, the terrain line is
extracted per column by its colour, and consecutive frames are stitched by
measuring the horizontal shift that best aligns them.  The result is a long
strip of heights: literally what the video shows.

    python3 profile_from_video.py ../work/video level1 33 120 magenta
"""

import glob
import sys

import png
from video_frame import load_ppm, to_native

COLOURS = {"magenta": 5, "white": 7, "green": 2, "cyan": 6}


def curve(path, colour):
    w, h, px = load_ppm(path)
    nat = to_native(path, w, h, px)
    out = []
    for x in range(320):
        ys = [y for y in range(20, 200) if nat[y * 320 + x] == colour]
        if not ys:
            out.append(None)
            continue
        # several lines can share a column (ground + ceiling): keep the lowest
        # run, which is the ground
        runs = []
        start = ys[0]
        prev = ys[0]
        for y in ys[1:]:
            if y != prev + 1:
                runs.append((start, prev))
                start = y
            prev = y
        runs.append((start, prev))
        out.append(runs[-1][0])
    return out


def best_shift(a, b, span=40):
    best = (10 ** 9, 0)
    for shift in range(-span, span + 1):
        err = 0
        n = 0
        for x in range(span, 320 - span):
            ya = a[x]
            yb = b[x + shift] if 0 <= x + shift < 320 else None
            if ya is None or yb is None:
                continue
            err += abs(ya - yb)
            n += 1
        if n < 100:
            continue
        if err / n < best[0]:
            best = (err / n, shift)
    return best


def main(argv):
    folder = argv[0]
    name = argv[1]
    first = int(argv[2])
    last = int(argv[3])
    colour = COLOURS[argv[4]]
    out = argv[5] if len(argv) > 5 else f"/dev/shm/opencode/{name}.png"

    files = sorted(glob.glob(f"{folder}/*.ppm"))[first:last]
    if not files:
        raise SystemExit("no frames")

    strip = []
    prev = None
    total = 0
    for i, path in enumerate(files):
        c = curve(path, colour)
        if prev is None:
            strip.extend([v if v is not None else 199 for v in c])
            prev = c
            continue
        err, shift = best_shift(prev, c)
        if shift > 0:
            strip.extend([v if v is not None else 199 for v in c[320 - shift:]])
            total += shift
        prev = c
    print(f"{name}: {len(files)} frames, {len(strip)} columns stitched")

    width = len(strip)
    pixels = bytearray(width * 200)
    for x, y in enumerate(strip):
        for yy in range(max(0, min(199, y)), 200):
            pixels[yy * width + x] = 5
    png.write_indexed(out, width, 200, pixels, scale=1)
    print(f"-> {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
