#!/usr/bin/env python3
"""Capture a level's edges by running the game's own renderer.

Instead of modelling the stream format, this boots the original 6809 code in
the analysis harness, calls the per-column renderer at `$BE2D` once per
column, and reads the video address each edge is writing to.  The row is

    row = (address - $4000) / 40

with 40 bytes per scan line, so the result is the edge the machine itself
would draw — no decoder involved.

The stream is consumed inside the renderer (see `$BF4A`/`$BF5C`): one call
draws one pixel column and may eat several commands, which is why summing the
run bytes as columns gives nonsense for levels 3-9.

The boot-time bank builder `$A4A6` (levels 6-9 read the mirrored banks at
$CD9B/$D601) is not replayed yet, so those levels run without changing.

    python3 machine_terrain.py 3 --json ../../work/data/machine_rows.json
"""

import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import png                                     # noqa: E402
from analyze import load                       # noqa: E402
from trace import BIOS_ENTRIES, Machine        # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
BINARY = os.path.join(ROOT, "work", "extract", "PULSAR.bin")
FONT = os.path.join(ROOT, "work", "reference", "font", "8x8.bin")
DP = 0xCC00
PLAYER = 0x2E00
STOP = 0x2FFE
TABLE = 0xBBEF
VRAM = 0x4000
ROW_BYTES = 40


def machine_for(binary, base, level):
    machine = Machine(binary, base)
    machine.fast_delays = True
    machine.load_font(FONT)
    cpu = machine.cpu
    cpu.dp = DP >> 8
    cpu.s = 0x3F00
    # A minimal player record: byte 3 is the level number.
    machine.mem[PLAYER + 3] = level
    machine.mem[DP + 0x46] = PLAYER >> 8
    machine.mem[DP + 0x47] = PLAYER & 0xFF
    machine.mem[DP + 0x48] = 1
    machine.mem[DP + 0x0C] = 0

    entry = TABLE + 14 * (level - 1)

    def word(offset):
        return (machine.mem[entry + offset] << 8) | machine.mem[entry + offset + 1]

    stream1, objects, stream2, ptr4 = word(0), word(2), word(4), word(6)
    vram1, vram2 = word(8), word(10)

    def poke(offset, value):
        machine.mem[DP + offset] = (value >> 8) & 0xFF
        machine.mem[DP + offset + 1] = value & 0xFF

    poke(0x2F, stream1)
    machine.mem[DP + 0x39] = machine.mem[stream1]
    poke(0x22, objects)
    poke(0x33, stream2)
    machine.mem[DP + 0x3A] = machine.mem[stream2] if stream2 else 0
    poke(0x20, ptr4)
    poke(0x2B, vram1)
    poke(0x2D, vram2)
    poke(0x02, vram1)
    machine.mem[DP + 0x3B] = machine.mem[entry + 12]
    machine.mem[DP + 0x1D] = machine.mem[entry + 13]
    machine.mem[DP + 0x36] = 40
    machine.mem[DP + 0x37] = 40
    machine.mem[DP + 0x35] = 0
    machine.mem[DP + 0x04] = 0
    machine.prc = 0x04
    return machine


def call(machine, entry, limit=200000):
    cpu = machine.cpu
    cpu.push16(STOP)
    cpu.pc = entry
    steps = 0
    while cpu.pc != STOP:
        # The BIOS entries are stubs in the harness; the game calls them
        # (PUTCS $E803, GETCS $E806, KTSTS $E809) and would otherwise run
        # into the fake ROM.
        if cpu.pc in BIOS_ENTRIES:
            machine.bios_call(cpu.pc)
            continue
        cpu.step()
        steps += 1
        if steps > limit:
            raise RuntimeError(f"routine ${entry:04X} did not return "
                               f"(stuck at ${cpu.pc:04X})")


def _line(pixels, width, height, x0, y0, x1, y1, colour):
    """Bresenham, so two columns eight pixels apart are joined by a slope."""
    dx = abs(x1 - x0)
    dy = abs(y1 - y0)
    sx = 1 if x0 < x1 else -1
    sy = 1 if y0 < y1 else -1
    err = dx - dy
    while True:
        if 0 <= x0 < width and 0 <= y0 < height:
            pixels[y0 * width + x0] = colour
        if x0 == x1 and y0 == y1:
            return
        e2 = 2 * err
        if e2 > -dy:
            err -= dy
            x0 += sx
        if e2 < dx:
            err += dy
            y0 += sy


def write_strip(path, ground, ceiling, colour):
    """One PNG of the whole level, edges joined by straight lines."""
    width = len(ground) * 8
    height = 200
    pixels = bytearray(width * height)
    for edge in (ground, ceiling):
        if not edge:
            continue
        for column in range(len(edge) - 1):
            y0, y1 = edge[column], edge[column + 1]
            if y0 < 0 or y1 < 0:
                continue
            _line(pixels, width, height, column * 8, y0, (column + 1) * 8, y1,
                  colour)
    png.write_indexed(path, width, height, pixels)
    return width, height


def word_at(machine, offset):
    return (machine.mem[DP + offset] << 8) | machine.mem[DP + offset + 1]


def capture_sequence(max_columns=1200, stop_after_level=9):
    """Run the game's own renderer through every level, in order.

    The level setup (`$BD64`) pre-draws the first forty columns before the
    player sees anything; they are part of the level, so they are captured
    too.  A level started on its own is not the level the player sees: level 2
    takes its ceiling and its starting row from the state left by the end of
    level 1, so the capture follows the real transitions.
    """
    code, base = load(BINARY)
    machine = machine_for(code, base, 1)
    machine.mem[PLAYER + 3] = 1
    call(machine, 0xA4A6)
    call(machine, 0xA4D8)

    cpu = machine.cpu
    out = {}
    level = 1
    while level <= stop_after_level:
        machine.mem[PLAYER + 3] = level
        cpu.y = PLAYER
        rows = {"ground": [], "ceiling": []}

        # --- level setup, recording the columns it pre-draws ---------------
        last_pc = None
        cpu.push16(STOP)
        cpu.pc = 0xBD64
        steps = 0
        while cpu.pc != STOP:
            if cpu.pc in BIOS_ENTRIES:
                machine.bios_call(cpu.pc)
                continue
            if cpu.pc == 0xBE2D and last_pc != 0xBE2D:
                a = word_at(machine, 0x2B)
                b = word_at(machine, 0x2D)
                rows["ground"].append((a - VRAM) // ROW_BYTES if a else -1)
                rows["ceiling"].append((b - VRAM) // ROW_BYTES if b else -1)
            last_pc = cpu.pc
            cpu.step()
            steps += 1
            if steps > 4000000:
                raise RuntimeError("level setup does not return")

        out[level] = rows
        # --- the columns the frame loop draws ------------------------------
        columns = 0
        while columns < max_columns:
            try:
                call(machine, 0xBE2D)
            except Exception:
                break
            columns += 1
            a = word_at(machine, 0x2B)
            b = word_at(machine, 0x2D)
            rows["ground"].append((a - VRAM) // ROW_BYTES if a else -1)
            rows["ceiling"].append((b - VRAM) // ROW_BYTES if b else -1)
            if word_at(machine, 0x2F) == 0:
                break
            if machine.mem[PLAYER + 3] != level:
                break
        if machine.mem[PLAYER + 3] != level:
            level = machine.mem[PLAYER + 3]
            continue
        break
    return out


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("level", type=int, nargs="?")
    parser.add_argument("--sequence", action="store_true",
                       help="run levels 1-9 in order, through the real "
                            "transitions")
    parser.add_argument("--json", default="")
    parser.add_argument("--dir", dest="directory", default="",
                       help="write one strip PNG per level into this directory")
    args = parser.parse_args(argv)

    if args.sequence:
        levels = capture_sequence()
        for level, data in sorted(levels.items()):
            g = data["ground"]
            print(f"level {level}: {len(g)} columns ({len(g) * 8} px) "
                  f"ground {g[:6]} ... {g[-4:]}")
        if args.json:
            with open(args.json, "w") as handle:
                json.dump(levels, handle)
            print(f"  -> {args.json}")
        if args.directory:
            os.makedirs(args.directory, exist_ok=True)
            for level, data in sorted(levels.items()):
                path = os.path.join(args.directory, f"machine_level_{level:02d}.png")
                width, height = write_strip(path, data["ground"],
                                            data["ceiling"], 7)
                print(f"  {path} ({width}x{height})")
        return 0
    if args.level is None:
        parser.error("a level is required without --sequence")

    result = capture(args.level)
    print(f"level {args.level}: {result['columns']} columns "
          f"({result['columns'] * 8} px)")
    print(f"  ground  {result['ground'][:6]} ... {result['ground'][-6:]}")
    print(f"  ceiling {result['ceiling'][:6]} ... {result['ceiling'][-6:]}")
    if args.json:
        with open(args.json, "w") as handle:
            json.dump(result, handle)
        print(f"  -> {args.json}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
