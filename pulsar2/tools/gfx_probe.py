#!/usr/bin/env python3
"""Probe the artwork blobs of a Thomson binary.

Reproduces, in plain Python, the two unpacking steps the game performs at
startup (see docs/03-pulsar-analysis.md):

    bank A: $AF7B-$B408 -> 1166 bytes
    bank B: $B463-$B763 -> 769 bytes

The transform reads 2-byte groups backwards and toggles the high bit of the
second byte of each group.  The destination is a bitmap bank: one byte per
8-pixel row.

Outputs the banks as tall strips re-wrapped into a grid, so the shapes can be
inspected without a window.
"""

import sys

import png
from analyze import load


def unpack_backwards(src):
    out = bytearray()
    i = len(src)
    while i >= 2:
        a = src[i - 1]
        i -= 1
        if a:
            a ^= 0x80
        b = src[i - 1]
        i -= 1
        out.append(b)
        out.append(a)
    return bytes(out)


def rewrap(bits, columns, rows_per_column):
    """Lay a 1-byte-per-row bitmap out as a grid of `columns` columns."""
    width = columns * 8
    height = rows_per_column
    out = bytearray(width * height)
    for y in range(height):
        for c in range(columns):
            index = c * rows_per_column + y
            byte = bits[index] if index < len(bits) else 0
            for bit in range(8):
                if byte & (0x80 >> bit):
                    out[y * width + c * 8 + bit] = 1
    return width, height, out


def main(argv):
    path = argv[0] if argv else "../work/extract/PULSAR.bin"
    code, base = load(path)

    banks = [
        ("bankA", 0xAF7B, 0xB408),
        ("bankB", 0xB463, 0xB763),
    ]
    for name, lo, hi in banks:
        src = code[lo - base:hi - base + 1]
        bits = unpack_backwards(src)
        columns = 6
        rows = (len(bits) + columns - 1) // columns
        w, h, grid = rewrap(bits, columns, rows)
        out = f"/dev/shm/opencode/{name}.png"
        png.write_mono(out, w, h, grid, scale=3)
        print(f"{name}: {len(bits)} rows (8 px each) -> {out} ({w}x{h}, x3)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
