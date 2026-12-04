#!/usr/bin/env python3
"""Decide whether the PRC applies a horizontal pixel shift to the display.

Captures several consecutive frames during the game and, for every candidate
shift (0-7 px), measures how much the picture moves between two frames.  If the
machine scrolls by shifting the display, the correct shift makes consecutive
frames nearly identical; without it, everything jumps by the shift amount.

Offline analysis tool only.

    python3 scrolltest.py ../../work/extract/PULSAR.bin --steps 2500000
"""

import sys

from analyze import load
from trace import Machine


def frame(machine, shift):
    shape = machine.banks[machine.shape_bank]
    colour = machine.banks[machine.colour_bank]
    out = bytearray(320 * 200)
    for i in range(8000):
        sbyte = shape[i]
        cbyte = colour[i]
        hi = (cbyte >> 4) & 0x07
        lo = cbyte & 0x07
        row, col = divmod(i, 40)
        for bit in range(8):
            on = sbyte & (0x80 >> bit)
            x = (col * 8 + bit - shift) % 320
            out[row * 320 + x] = hi if on else lo
    return out


def difference(a, b):
    return sum(1 for x, y in zip(a, b) if x != y)


def main(argv):
    path = argv[0] if argv else "../work/extract/PULSAR.bin"
    warm = int(argv[1]) if len(argv) > 1 else 2_500_000
    code, base = load(path)

    machine = Machine(code, base)
    machine.no_gameport = True
    machine.key = 9
    machine.dump_base = 0
    machine.run(warm, idle_limit=10 ** 9)

    frames = []
    for _ in range(5):
        frames.append({s: frame(machine, s) for s in range(8)})
        machine.run(machine.cpu.steps + 400, idle_limit=10 ** 9)

    print("shift  consecutive-frame differences")
    for shift in range(8):
        total = sum(difference(frames[i][shift], frames[i + 1][shift])
                    for i in range(len(frames) - 1))
        print(f"  {shift}    {total}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
