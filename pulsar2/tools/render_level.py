#!/usr/bin/env python3
"""Render levels from the descriptor table, without emulating anything.

The table at `$BBEF` holds one 14-byte descriptor per level:

    +0  stream 1 pointer      the edge drawn from vram1
    +2  object list pointer
    +4  stream 2 pointer      the second edge (0 = none)
    +6  pointer 4
    +8  vram1                 start address of edge 1 ($4000 + y*40)
    +10 vram2                 start address of edge 2 (0 = none)
    +12 timing byte
    +13 colour byte

So a level with no second stream has a single edge (level 1 is ground only), and
a level with both draws a corridor (level 3 onwards).

    python3 render_level.py PULSAR.bin 1 out.png
"""

import sys

import png
from analyze import load

TABLE = 0xBBEF
ENTRY = 14
WIDTH, HEIGHT = 320, 200
ROW = 40
ROWSCALE_A = [0x00, 0x08, 0x04]
ROWSCALE_B = [0x01, 0x08, 0x10, 0x18]


def unpack(source):
    """Same transform the game applies at $A4A6: 2-byte groups backwards,
    bit 7 of the second byte toggled.  Produces the banks levels 6-9 stream
    from."""
    out = bytearray()
    i = len(source)
    while i >= 2:
        a = source[i - 1]
        i -= 1
        if a:
            a ^= 0x80
        b = source[i - 1]
        i -= 1
        out.append(b)
        out.append(a)
    return bytes(out)


def image_with_banks(code, base):
    """The binary plus the two banks the start-up code builds in RAM."""
    mem = bytearray(0x10000)
    mem[base:base + len(code)] = code
    bank_a = unpack(code[0xAF7B - base:0xB408 - base + 1])
    bank_b = unpack(code[0xB463 - base:0xB763 - base + 1])
    mem[0xCD9B:0xCD9B + len(bank_a)] = bank_a
    mem[0xD601:0xD601 + len(bank_b)] = bank_b
    return mem


def word(mem, addr):
    return (mem[addr] << 8) | mem[addr + 1]


def descriptor(mem, level):
    a = TABLE + ENTRY * (level - 1)
    return {
        "level": level,
        "stream1": word(mem, a),
        "objects": word(mem, a + 2),
        "stream2": word(mem, a + 4),
        "ptr4": word(mem, a + 6),
        "vram1": word(mem, a + 8),
        "vram2": word(mem, a + 10),
        "timing": mem[a + 12],
        "colour": mem[a + 13],
    }


def walk(mem, stream_ptr, vram, columns=None):
    """Follow one edge.

    One command = one horizontal run: the cursor jumps vertically by
    ((table * count) & 0xFF) rows, then `count` columns are drawn flat.
    Bit 7 set means the terrain goes *down* (the assembly negates D when the
    bit is clear).
    """
    y = (vram - 0x4000) // ROW if vram else HEIGHT - 1
    profile = []
    i = stream_ptr
    while i + 1 < 0x10000:
        count = mem[i]
        hcode = mem[i + 1]
        i += 2
        if count == 0:
            break
        table = ROWSCALE_B if hcode & 0x40 else ROWSCALE_A
        index = hcode & 0x3F
        rows = table[index] if index < len(table) else table[-1]
        total = ((rows * count) & 0xFF)
        delta = total if hcode & 0x80 else -total
        # The run is drawn as a straight slope: count columns, delta rows.
        for k in range(count):
            profile.append(y + delta * (k + 1) // count)
        y += delta
        if columns and len(profile) >= columns:
            break
    return profile


def render_one(mem, level, out):
    d = descriptor(mem, level)
    e1 = walk(mem, d["stream1"], d["vram1"]) if d["stream1"] else []
    e2 = walk(mem, d["stream2"], d["vram2"]) if (d["stream2"] and d["vram2"]) else []
    width = max(len(e1), len(e2), 1)
    edge = (d["colour"] >> 3) & 7 or 7
    pixels = bytearray(width * HEIGHT)
    for x, y in enumerate(e1):
        for yy in range(max(0, y), HEIGHT):
            pixels[yy * width + x] = 5
        if 0 <= y < HEIGHT:
            pixels[y * width + x] = edge
    for x, y in enumerate(e2):
        for yy in range(0, min(HEIGHT, y + 1)):
            pixels[yy * width + x] = 6
        if 0 <= y < HEIGHT:
            pixels[y * width + x] = edge
    png.write_indexed(out, width, HEIGHT, pixels, scale=1)
    print(f"level {level:2d}: {width:5d} columns  e1={len(e1):5d} e2={len(e2):5d}"
          f"  colour={edge}  -> {out}")


def main(argv):
    if argv and argv[0] == "--all":
        path = argv[1] if len(argv) > 1 else "../work/extract/PULSAR.bin"
        out = argv[2] if len(argv) > 2 else "../work/reference/levels"
        code, base = load(path)
        mem = image_with_banks(code, base)
        import os
        os.makedirs(out, exist_ok=True)
        for level in range(1, 10):
            render_one(mem, level, os.path.join(out, f"level{level:02d}.png"))
        return 0

    path = argv[0] if argv else "../work/extract/PULSAR.bin"
    level = int(argv[1]) if len(argv) > 1 else 1
    out = argv[2] if len(argv) > 2 else "/dev/shm/opencode/level.png"
    code, base = load(path)
    mem = image_with_banks(code, base)
    d = descriptor(mem, level)
    print(f"level {level}: stream1=${d['stream1']:04X} vram1=${d['vram1']:04X} "
          f"stream2=${d['stream2']:04X} vram2=${d['vram2']:04X} "
          f"colour=${d['colour']:02X}")

    pixels = bytearray(WIDTH * HEIGHT)
    edge1 = walk(mem, d["stream1"], d["vram1"]) if d["stream1"] else []
    for x, y in enumerate(edge1):
        for yy in range(y, HEIGHT):
            pixels[yy * WIDTH + x] = 5
        pixels[y * WIDTH + x] = 7

    edge2 = []
    if d["stream2"] and d["vram2"]:
        edge2 = walk(mem, d["stream2"], d["vram2"])
        for x, y in enumerate(edge2):
            for yy in range(0, y + 1):
                pixels[yy * WIDTH + x] = 6
            pixels[y * WIDTH + x] = 7

    png.write_indexed(out, WIDTH, HEIGHT, pixels, scale=2)
    print(f"  edge1 {len(edge1)} columns, edge2 {len(edge2)} -> {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
