#!/usr/bin/env python3
"""Instrument the video writes of a running game.

Every write into `$4000-$5FFF` is recorded with its plane (bit 0 of the PRC),
its address and its value.  From that we can rebuild exactly what the machine
drew, column by column, instead of modelling the renderer.

    python3 vram_trace.py PULSAR.bin 3000000 out.png [--level 1]
"""

import sys

from analyze import load
from trace import Machine

DP = 0xCC00
VRAM_LO, VRAM_HI = 0x4000, 0x5FFF


class Recorder:
    def __init__(self):
        self.shape = {}          # (row, col8) -> byte written
        self.colour = {}
        self.order = []          # sequence of (row, col8) for the shape plane
        self.frames = 0

    def write(self, addr, value, prc):
        if not (VRAM_LO <= addr <= VRAM_HI):
            return
        offset = addr - VRAM_LO
        row, col = divmod(offset, 40)
        key = (row, col)
        if prc & 1:
            if key not in self.shape:
                self.order.append(key)
            self.shape[key] = value
        else:
            self.colour[key] = value


def trace(binary, steps, level=1):
    code, base = load(binary)
    machine = Machine(code, base)
    machine.no_gameport = True
    machine.key = 0x31
    machine.fast_delays = True
    machine.prc_mask = 0x01
    machine.mem[DP + 0x0D] = level

    recorder = Recorder()
    original = machine.write

    def write(addr, value):
        recorder.write(addr, value, machine.prc)
        original(addr, value)

    machine.write = write
    machine.cpu.write = write        # the CPU holds its own reference
    machine.run(steps, idle_limit=10 ** 9)
    recorder.frames = machine.cpu.steps
    return recorder


def main(argv):
    binary = argv[0] if argv else "../work/extract/PULSAR.bin"
    steps = int(argv[1]) if len(argv) > 1 else 3_000_000
    out = argv[2] if len(argv) > 2 else "/dev/shm/opencode/vram.png"
    level = 1
    if "--level" in argv:
        level = int(argv[argv.index("--level") + 1])

    rec = trace(binary, steps, level)
    print(f"shape writes: {len(rec.shape)} cells, colour: {len(rec.colour)}")

    rows = sorted({r for r, _ in rec.shape})
    print(f"rows touched: {min(rows) if rows else '-'}..{max(rows) if rows else '-'}")

    # Per column of 8 pixels, the terrain is the topmost written row.
    profile = {}
    for (row, col), value in rec.shape.items():
        if value == 0:
            continue
        if col not in profile or row < profile[col]:
            profile[col] = row
    if profile:
        cols = sorted(profile)
        print("terrain height per 8-pixel column:")
        print("  " + " ".join(f"{c}:{profile[c]}" for c in cols[:20]))

    import png
    pixels = bytearray(320 * 200)
    for (row, col), value in rec.shape.items():
        for bit in range(8):
            if value & (0x80 >> bit):
                c = rec.colour.get((row, col), 0xE8)
                on = (c >> 3) & 7
                pixels[row * 320 + col * 8 + bit] = on or 7
    png.write_indexed(out, 320, 200, pixels, scale=2)
    print(f"-> {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
