#!/usr/bin/env python3
"""Superpose two terrain strips: reference in red, ours in green, both in yellow.

Everything that is not the terrain colour becomes fully transparent, so the
difference is exactly what is left visible.  A vertical line here means our
trace lacks a segment the reference has; a red or green fringe means a
one-pixel offset.
"""

import argparse
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

PALETTE = [(0, 0, 0), (255, 0, 0), (0, 255, 0), (255, 255, 0),
           (0, 0, 255), (255, 0, 255), (0, 255, 255), (255, 255, 255)]


def read_ppm(path):
    if not path.lower().endswith(".ppm"):
        tmp = "/dev/shm/opencode/overlay_in.ppm"
        import subprocess
        subprocess.run(["ffmpeg", "-v", "error", "-i", path, "-y", tmp], check=True)
        path = tmp
    data = open(path, "rb").read()
    parts = data.split(b"\n", 3)
    if parts[0] != b"P6":
        raise SystemExit(f"{path}: not a binary PPM")
    width, height = map(int, parts[1].split())
    return width, height, parts[3]


def is_colour(body, width, x, y, index):
    """True when the pixel is (close to) the given palette entry, by hue."""
    o = (y * width + x) * 3
    r, g, b = body[o], body[o + 1], body[o + 2]
    brightest = max(r, g, b)
    if brightest < 45:
        return index == 0
    mask = 0
    if r * 255 >= brightest * 90:
        mask |= 1
    if g * 255 >= brightest * 90:
        mask |= 2
    if b * 255 >= brightest * 90:
        mask |= 4
    return mask == index


def write_rgba(path, width, height, pixels):
    raw = bytearray()
    for y in range(height):
        raw.append(0)
        raw += pixels[y * width * 4:(y + 1) * width * 4]
    def chunk(tag, data):
        out = struct.pack(">I", len(data)) + tag + data
        return out + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    open(path, "wb").write(png)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference")
    parser.add_argument("ours")
    parser.add_argument("-c", "--colour", type=int, default=5)
    parser.add_argument("-o", "--out", required=True)
    args = parser.parse_args()

    w1, h1, b1 = read_ppm(args.reference)
    w2, h2, b2 = read_ppm(args.ours)
    width = max(w1, w2)
    height = 400                      # one strip above the other
    pixels = bytearray(width * height * 4)

    for y in range(min(h1, 200)):
        for x in range(w1):
            if is_colour(b1, w1, x, y, args.colour):
                o = (y * width + x) * 4
                pixels[o:o + 4] = bytes((255, 0, 0, 255))
    for y in range(min(h2, 200)):
        for x in range(w2):
            if is_colour(b2, w2, x, y, args.colour):
                o = ((y + 200) * width + x) * 4
                pixels[o:o + 4] = bytes((0, 255, 0, 255))

    # Overlay: red where only the reference has ink, green where only ours,
    # yellow where both agree.
    overlay = bytearray(width * height * 4)
    for y in range(min(h1, h2, 200)):
        for x in range(min(w1, w2)):
            a = is_colour(b1, w1, x, y, args.colour)
            b = is_colour(b2, w2, x, y, args.colour)
            if not a and not b:
                continue
            o = ((y + 200) * width + x) * 4
            if a and b:
                overlay[o:o + 4] = bytes((255, 255, 0, 255))
            elif a:
                overlay[o:o + 4] = bytes((255, 0, 0, 255))
            else:
                overlay[o:o + 4] = bytes((0, 255, 0, 255))
    pixels[200 * width * 4:] = overlay[200 * width * 4:]

    os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
    write_rgba(args.out, width, height, pixels)
    print(f"{args.out}: reference (red) above, overlay (red/green/yellow) below")


if __name__ == "__main__":
    main()
