#!/usr/bin/env python3
"""Rebuild a whole level from the recording, smoothly.

The game does not scroll continuously: it advances by jumps with identical
frames in between.  So instead of one frame = one column, this accumulates the
horizontal shift across every frame (duplicates contribute 0) and fills a long
strip, interpolating the columns that no frame ever showed.

    python3 video_level.py ../work/video out.png 55 75 magenta
"""

import glob
import sys

import png
from video_frame import load_ppm, to_native

COLOURS = {"magenta": 5, "white": 7, "green": 2, "cyan": 6}


def curve(path, colour, which="lowest"):
    w, h, px = load_ppm(path)
    nat = to_native(path, w, h, px)
    out = []
    for x in range(320):
        ys = [y for y in range(24, 200) if nat[y * 320 + x] == colour]
        if not ys:
            out.append(None)
            continue
        runs = []
        start = prev = ys[0]
        for y in ys[1:]:
            if y != prev + 1:
                runs.append((start, prev))
                start = y
            prev = y
        runs.append((start, prev))
        out.append(runs[-1][0] if which == "lowest" else runs[0][0])
    return out


def shift_between(a, b, span=24):
    best = (1e9, 0)
    for s in range(-span, span + 1):
        err = 0
        n = 0
        for x in range(span, 320 - span):
            j = x + s
            if not (0 <= j < 320):
                continue
            if a[x] is None or b[j] is None:
                continue
            err += abs(a[x] - b[j])
            n += 1
        if n < 120:
            continue
        e = err / n
        if e < best[0]:
            best = (e, s)
    return best


def main(argv):
    folder = argv[0]
    out = argv[1]
    first = int(argv[2])
    last = int(argv[3])
    colour = COLOURS[argv[4]]

    files = sorted(glob.glob(f"{folder}/*.ppm"))[first:last]
    if not files:
        raise SystemExit("no frames")

    strip = {}          # world column -> height
    position = 0        # world column at screen x=0
    previous = None
    placed = 0
    for path in files:
        c = curve(path, colour)
        if previous is None:
            for x, y in enumerate(c):
                if y is not None:
                    strip[position + x] = y
            placed += 1
        else:
            err, s = shift_between(previous, c)
            if err < 4.0:
                position += s          # how far the world moved
            for x, y in enumerate(c):
                if y is None:
                    continue
                key = position + x
                if key not in strip:
                    strip[key] = y
                    placed += 1
        previous = c

    if not strip:
        raise SystemExit("nothing extracted")
    lo, hi = min(strip), max(strip)
    width = hi - lo + 1
    heights = [None] * width
    for key, y in strip.items():
        heights[key - lo] = y

    # fill the gaps by linear interpolation, as asked: no jumps
    known = [i for i, y in enumerate(heights) if y is not None]
    for i in range(len(heights)):
        if heights[i] is not None:
            continue
        before = max((k for k in known if k < i), default=None)
        after = min((k for k in known if k > i), default=None)
        if before is None:
            heights[i] = heights[after] if after is not None else 199
        elif after is None:
            heights[i] = heights[before]
        else:
            t = (i - before) / (after - before)
            heights[i] = round(heights[before] * (1 - t) + heights[after] * t)

    pixels = bytearray(width * 200)
    for x, y in enumerate(heights):
        for yy in range(max(0, min(199, y)), 200):
            pixels[yy * width + x] = 5
    png.write_indexed(out, width, 200, pixels, scale=1)
    print(f"{len(files)} frames -> {width} columns ({placed} measured, "
          f"{width - placed} interpolated) -> {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
