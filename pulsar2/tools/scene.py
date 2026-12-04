#!/usr/bin/env python3
"""Render a level by *calling the game's own terrain routine*.

Rather than guessing what the stream format means, this sets the machine up the
way the game does and runs the original renderer ($BF4A for stream 1, $BE2D for
stream 2, which is the one that draws the second edge) to completion, then dumps
the two video planes.

Offline analysis tool only.
"""

import sys

import png
from analyze import load
from trace import Machine

STOP_PC = 0x2FFE          # a RAM address used as the "return" of the routine
DP = 0xCC00


def call(machine, entry, stop=STOP_PC):
    cpu = machine.cpu
    cpu.push16(stop)
    cpu.pc = entry
    while cpu.pc != stop:
        cpu.step()
        if cpu.steps > 5_000_000:
            raise RuntimeError("renderer did not return")


def scene(path, level_ptr, base1, colour, stream2_ptr):
    code, base = load(path)
    machine = Machine(code, base)
    machine.fast_delays = True
    cpu = machine.cpu
    cpu.dp = DP >> 8
    cpu.s = 0x3F00

    # stream 1 (the first edge)
    machine.mem[DP + 0x2B] = base1 >> 8
    machine.mem[DP + 0x2C] = base1 & 0xFF
    machine.mem[DP + 0x02] = base1 >> 8
    machine.mem[DP + 0x03] = base1 & 0xFF
    machine.mem[DP + 0x2F] = level_ptr >> 8
    machine.mem[DP + 0x30] = level_ptr & 0xFF
    machine.mem[DP + 0x36] = 0x28
    machine.mem[DP + 0x35] = 0x28
    machine.mem[DP + 0x1D] = colour
    machine.mem[DP + 0x39] = 0x00

    # stream 2 (the second edge), exactly as the game sets it up at $BEE6
    machine.mem[DP + 0x33] = stream2_ptr >> 8
    machine.mem[DP + 0x34] = stream2_ptr & 0xFF
    machine.mem[DP + 0x3A] = machine.mem[stream2_ptr - base]
    machine.mem[DP + 0x2D] = 0x42
    machine.mem[DP + 0x2E] = 0xA8
    machine.mem[DP + 0x37] = 0x28
    assert stream2_ptr == 0xB462

    call(machine, 0xBE2D)
    return machine


def dump(machine, path):
    shape = machine.banks[5]
    colour = machine.banks[4]
    pixels = bytearray(320 * 200)
    for i in range(8000):
        sbyte = shape[i]
        cbyte = colour[i]
        hi = (cbyte >> 3) & 7
        lo = cbyte & 7
        row, col = divmod(i, 40)
        for bit in range(8):
            on = sbyte & (0x80 >> bit)
            pixels[row * 320 + col * 8 + bit] = hi if on else lo
    png.write_indexed(path, 320, 200, pixels, scale=2)


def main(argv):
    path = argv[0] if argv else "../work/extract/PULSAR.bin"
    level_ptr = int(argv[1], 16) if len(argv) > 1 else 0xB089
    base1 = int(argv[2], 16) if len(argv) > 2 else 0x4000
    out = argv[3] if len(argv) > 3 else "/dev/shm/opencode/scene.png"
    machine = scene(path, level_ptr, base1, 0xE8, 0xB462)
    dump(machine, out)
    print(f"level stream ${level_ptr:04X} at VRAM ${base1:04X} -> {out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
