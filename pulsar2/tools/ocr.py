#!/usr/bin/env python3
"""OCR a recovered screen, as an independent check of what it says.

Plain OCR works for the text screens: they use an 8-pixel font and tesseract
reads them directly (up to the usual digit confusions).  The title is a
*wordmark*, not type: the letters have a 3-D shadow and touch each other, so
plain OCR fails.  Isolating the face colour (the magenta layer) separates the
glyphs enough for tesseract to read them.

    python3 ocr.py ../../work/reference/menu.png
    python3 ocr.py ../../work/reference/title.png --layer
"""

import subprocess
import sys
from collections import Counter

import png

CHARSET = ("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
           "0123456789:<>()'-.,/ ")


def render(rows, width, height, path, colour=None, factor=4, crop=None):
    """Write a black-on-white, upscaled image, optionally keeping one colour."""
    x0, y0, x1, y1 = crop if crop else (0, 0, width - 1, height - 1)
    if colour is not None:
        pts = [(x, y) for y in range(y0, y1 + 1) for x in range(x0, x1 + 1)
               if rows[y][x] == colour]
        if not pts:
            return None
        x0 = min(p[0] for p in pts)
        x1 = max(p[0] for p in pts)
        y0 = min(p[1] for p in pts)
        y1 = max(p[1] for p in pts)
    pixels = []
    for y in range(y0, y1 + 1):
        line = []
        for x in range(x0, x1 + 1):
            keep = (rows[y][x] == colour) if colour is not None \
                else (sum(rows[y][x]) > 60)
            line.extend([(0, 0, 0) if keep else (255, 255, 255)] * factor)
        pixels.extend([line] * factor)
    png.write_rgba_grid(path, len(pixels[0]), len(pixels),
                        [p for row in pixels for p in row])
    return path


def ocr(path, psm):
    result = subprocess.run(
        ["tesseract", path, "stdout", "--psm", psm,
         "-c", f"tessedit_char_whitelist={CHARSET}"],
        capture_output=True, text=True)
    return " ".join(result.stdout.split())


def main(argv):
    path = argv[0]
    layer = "--layer" in argv
    factor = 4
    width, height, rows = png.read_rgb(path)

    if layer:
        counts = Counter(rows[y][x] for y in range(height) for x in range(width))
        # skip black, take the first real colour: that is the face layer
        face = counts.most_common(2)[1][0]
        print(f"{path}: isolating face colour {face}")
        out = render(rows, width, height, "/dev/shm/opencode/ocr_layer.png",
                     colour=face, factor=factor)
        if out is None:
            print("  no pixels of that colour")
            return 1
        for psm in ("7", "6"):
            print(f"  psm {psm}: {ocr(out, psm)!r}")
        return 0

    out = render(rows, width, height, "/dev/shm/opencode/ocr_plain.png",
                 factor=factor)
    for psm in ("6", "11"):
        print(f"{path}  psm {psm}: {ocr(out, psm)!r}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
