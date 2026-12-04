#!/usr/bin/env python3
"""Generate the Android launcher icons from the port's own mark.

The icons used to be the original game's yellow ship, which is artwork from
the binary and must not ship.  This draws the port's own rocket mark (the
same 8x6 shape as the HUD's remaining-life icon) in the game's palette, on
black, with a one-cell blue shadow.

    python3 tools/make_icon.py
"""

import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

import png                                        # noqa: E402

# The HUD's rocket, 8x6 ('3' = yellow, '4' = blue shadow, ' ' = nothing).
MARK = [
    "...33...",
    "..3333..",
    ".333333.",
    "33333333",
    "...33...",
    "..3..3..",
]
MARK_W = 8
MARK_H = 6

SIZES = {
    "mdpi": 48,
    "hdpi": 72,
    "xhdpi": 96,
    "xxhdpi": 144,
    "xxxhdpi": 192,
}


def draw(size):
    """Return `size`x`size` palette indices: the mark, centred, black ground."""
    pixels = bytearray(size * size)
    scale = max(1, size // 8)
    x0 = (size - MARK_W * scale) // 2
    y0 = (size - MARK_H * scale) // 2
    for row in range(MARK_H):
        for col in range(MARK_W):
            if MARK[row][col] == ' ':
                continue
            colour = 3 if MARK[row][col] == '3' else 4
            for dy in range(scale):
                for dx in range(scale):
                    x = x0 + col * scale + dx + 1      # shadow offset
                    y = y0 + row * scale + dy + 1
                    if 0 <= x < size and 0 <= y < size:
                        pixels[y * size + x] = 4
    for row in range(MARK_H):
        for col in range(MARK_W):
            if MARK[row][col] == ' ':
                continue
            colour = 3 if MARK[row][col] == '3' else 4
            for dy in range(scale):
                for dx in range(scale):
                    x = x0 + col * scale + dx
                    y = y0 + row * scale + dy
                    if 0 <= x < size and 0 <= y < size:
                        pixels[y * size + x] = colour
    return pixels


def main():
    base = os.path.join(ROOT, "assets", "pulsar2", "android")
    for density, size in SIZES.items():
        path = os.path.join(base, "mipmap-" + density, "ic_launcher.png")
        png.write_indexed(path, size, size, draw(size))
        print(f"{path}: {size}x{size}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
