#!/usr/bin/env python3
"""Build the harbour-pulsar2 icon set.

A clean block "P" in the title's green, with the title's blue drop shadow,
and "II" beside it.  The master is 256x256 and every Sailfish/hicolor size is
nearest-sampled from it, so the pixels stay crisp.

    python3 sailfish/make-icon.py sailfish/icons
"""

import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(ROOT, "tools"))
import png  # noqa: E402

PALETTE = [(0, 0, 0), (0, 255, 0), (0, 0, 255)]
BLACK, GREEN, BLUE = 0, 1, 2
MASTER = 256
SIZES = (48, 72, 86, 96, 108, 128, 144, 192, 256)


def fill(canvas, x, y, w, h, colour):
    for yy in range(y, y + h):
        for xx in range(x, x + w):
            if 0 <= xx < MASTER and 0 <= yy < MASTER:
                canvas[yy * MASTER + xx] = colour


def in_p(col, row):
    if row <= 2 and col <= 10:                 # top bar
        return True
    if 3 <= row <= 8 and (col <= 2 or 9 <= col <= 11):  # bowl sides
        return True
    if 9 <= row <= 11 and col <= 11:           # middle bar
        return True
    if row >= 12 and col <= 2:                 # stem
        return True
    return False


def draw_p(canvas, x, y, cell):
    # Blue shadow first, then clear the bowl's hole, then the green letter:
    # the P stays visibly closed instead of the shadow filling its loop.
    for row in range(22):
        for col in range(12):
            if in_p(col, row):
                fill(canvas, x + col * cell + 6, y + row * cell + 6,
                     cell, cell, BLUE)
    fill(canvas, x + 3 * cell, y + 3 * cell, 6 * cell, 6 * cell, BLACK)
    for row in range(22):
        for col in range(12):
            if in_p(col, row):
                fill(canvas, x + col * cell, y + row * cell, cell, cell, GREEN)


def draw_ii(canvas, x, y, w, h):
    for offset, xx in ((4, x), (4, x + w + 10)):
        fill(canvas, xx + offset, y + offset, w, h, BLUE)
    fill(canvas, x, y, w, h, GREEN)
    fill(canvas, x + w + 10, y, w, h, GREEN)


def main():
    out_dir = sys.argv[1] if len(sys.argv) > 1 else os.path.join(HERE, "icons")
    canvas = bytearray(MASTER * MASTER)

    # Green frame with a thin blue inner line, like the logo's shadow.
    for y in range(MASTER):
        for x in range(MASTER):
            edge = min(x, y, MASTER - 1 - x, MASTER - 1 - y)
            if edge < 6:
                canvas[y * MASTER + x] = GREEN
            elif edge < 8:
                canvas[y * MASTER + x] = BLUE

    draw_p(canvas, 64, 18, 10)
    draw_ii(canvas, 196, 176, 12, 52)

    for size in SIZES:
        pixels = bytearray(size * size)
        for y in range(size):
            sy = y * MASTER // size
            for x in range(size):
                sx = x * MASTER // size
                pixels[y * size + x] = canvas[sy * MASTER + sx]
        directory = os.path.join(out_dir, "%dx%d" % (size, size))
        os.makedirs(directory, exist_ok=True)
        path = os.path.join(directory, "harbour-pulsar2.png")
        png.write_indexed(path, size, size, pixels, PALETTE)
        print(path)
    return 0


if __name__ == "__main__":
    sys.exit(main())
