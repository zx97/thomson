#!/usr/bin/env python3
"""Reconstruct a level's scrolling background from the emulated machine.

The game redraws the scene every frame and shifts the picture left by a
whole number of byte columns (usually one, sometimes none while a terrain
command runs).  Measuring that shift from the pixels themselves is the only
reliable way to stitch the background: it needs no assumption about the
drawing routine.

For each frame we capture the two video planes, find the shift that best
aligns it with the previous frame, and append the newly revealed columns
to a long strip.  The strip is the whole background of the level, in order.

Analysis tool only: it never ships, only the extracted strip does.
"""

import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from analyze import load                     # noqa: E402
from trace import Machine                    # noqa: E402

DP = 0xCC00
PLAYER_RECORD = 0xCC4F
LEVEL_BYTE = 0xCC52
SCREEN_WIDTH = 40
SCREEN_ROWS = 200
FRAME_ROUTINE = 0xBF4A

LEVEL_COLOUR = {1: 5, 2: 7, 3: 2, 4: 6, 5: 7, 6: 6, 7: 2, 8: 7, 9: 5}


def best_shift(previous, current, first_row=30, max_shift=8):
    """Best left shift (in byte columns) turning `previous` into `current`."""
    best = (-1.0, 0)
    for shift in range(max_shift + 1):
        same = total = 0
        for row in range(first_row, SCREEN_ROWS):
            base = row * SCREEN_WIDTH
            for col in range(shift, SCREEN_WIDTH):
                # current[col] should equal previous[col - shift]
                if ((current[base + col] ^ previous[base + col - shift])
                        == 0):
                    same += 8
                else:
                    same += 8 - bin(current[base + col]
                                    ^ previous[base + col - shift]).count("1")
                total += 8
        score = same / total if total else 0.0
        if score > best[0]:
            best = (score, shift)
    return best


def ground_rows(shape_column, colour_column, palette):
    """Rows of one stored byte column whose pixels carry `palette`.

    Both arguments hold one byte per screen row, as produced by the strip.
    """
    rows = []
    for row in range(SCREEN_ROWS):
        bits = shape_column[row]
        cbyte = colour_column[row]
        on = (cbyte >> 3) & 7
        off = cbyte & 7
        for bit in range(8):
            if (on if bits & (0x80 >> bit) else off) == palette:
                rows.append(row)
                break
    return rows


def split_runs(rows):
    runs = []
    if not rows:
        return runs
    start = prev = rows[0]
    for row in rows[1:]:
        if row == prev + 1:
            prev = row
            continue
        runs.append((start, prev))
        start = prev = row
    runs.append((start, prev))
    return runs


def capture(level, max_frames, max_instructions, rom_path, binary):
    code, base = load(binary)
    rom = open(rom_path, "rb").read()

    m = Machine(code, base)
    m.no_gameport = True
    m.fast_delays = True
    m.prc_mask = 0x1F
    m.rom[0x800:0x800 + len(rom)] = rom[:0x1800]
    m.rom_image = True
    m.sync_fetch()

    cpu = m.cpu
    cpu.dp = DP >> 8
    cpu.s = 0x3BFE

    level_writes = []
    original_write = cpu.write

    def write(addr, value):
        if addr == LEVEL_BYTE:
            level_writes.append((cpu.steps, value))
            value = level
        original_write(addr, value)

    cpu.write = write

    state = {"frame": 0, "previous": None}
    strip_shape = []          # one byte per byte column, 200 rows
    strip_colour = []
    shifts = []
    original_step = cpu.step

    def step():
        if cpu.pc == FRAME_ROUTINE:
            shape = bytes(m.banks[1][:8000])
            colour = bytes(m.banks[0][:8000])
            previous = state["previous"]
            if previous is None:
                shift = SCREEN_WIDTH      # first frame: take everything
                score = 1.0
            else:
                score, shift = best_shift(previous[0], shape)
            if shift:
                for col in range(SCREEN_WIDTH - shift, SCREEN_WIDTH):
                    strip_shape.append(bytes(shape[col::SCREEN_WIDTH]))
                    strip_colour.append(bytes(colour[col::SCREEN_WIDTH]))
                shifts.append((state["frame"], shift, round(score, 3)))
            state["previous"] = (shape, colour)
            state["frame"] += 1
        original_step()

    cpu.step = step
    cpu.push16(0x2FFE)
    cpu.pc = 0xA04D

    steps = 0
    while (cpu.pc != 0x2FFE and steps < max_instructions
           and state["frame"] < max_frames):
        cpu.step()
        steps += 1

    return {
        "level": level,
        "instructions": steps,
        "frames": state["frame"],
        "columns": len(strip_shape),
        "shifts": shifts,
        "level_writes": level_writes,
        "strip_shape": strip_shape,
        "strip_colour": strip_colour,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("level", type=int, choices=range(1, 10))
    parser.add_argument("--frames", type=int, default=800)
    parser.add_argument("--instructions", type=int, default=80_000_000)
    parser.add_argument("--binary", default="../work/extract/PULSAR.bin")
    parser.add_argument("--rom", default="to770.rom")
    parser.add_argument("--out", default=None)
    parser.add_argument("--png", default=None)
    args = parser.parse_args()

    result = capture(args.level, args.frames, args.instructions,
                     args.rom, args.binary)
    palette = LEVEL_COLOUR[args.level]
    columns = result["columns"]

    profiles = {"ground": [], "ceiling": []}
    for index in range(columns):
        rows = ground_rows(result["strip_shape"][index],
                           result["strip_colour"][index], palette)
        runs = split_runs(rows)
        profiles["ground"].append(runs[-1][1] if runs else None)
        profiles["ceiling"].append(runs[0][0] if len(runs) > 1 else None)

    out = args.out or f"../work/data/strip_level{args.level:02d}.json"
    os.makedirs(os.path.dirname(out), exist_ok=True)
    payload = {
        "level": args.level,
        "colour_index": palette,
        "instructions": result["instructions"],
        "frames": result["frames"],
        "columns": columns,
        "shifts": result["shifts"],
        "level_writes": result["level_writes"],
        "profiles": profiles,
        "strip_shape": "".join(result["strip_shape"][i].hex() for i in range(columns)),
        "strip_colour": "".join(result["strip_colour"][i].hex() for i in range(columns)),
    }
    with open(out, "w") as handle:
        json.dump(payload, handle)

    if args.png or True:
        import png
        path = args.png or f"/dev/shm/opencode/strip{args.level:02d}.png"
        width = columns * 8
        pixels = bytearray(width * SCREEN_ROWS)
        for index in range(columns):
            shape = result["strip_shape"][index]
            colour = result["strip_colour"][index]
            for row in range(SCREEN_ROWS):
                bits = shape[row]
                cbyte = colour[row]
                on = (cbyte >> 3) & 7
                off = cbyte & 7
                for bit in range(8):
                    pixels[row * width + index * 8 + bit] = (
                        on if bits & (0x80 >> bit) else off)
        png.write_indexed(path, width, SCREEN_ROWS, pixels)
        print(f"strip -> {path} ({width}x{SCREEN_ROWS})")

    grounds = [g for g in profiles["ground"] if g is not None]
    print(f"level {args.level}: {result['frames']} frames, "
          f"{columns} columns, {result['instructions']:,} instructions")
    if grounds:
        print(f"  ground rows {min(grounds)}..{max(grounds)}")
    print(f"  shifts used: {sorted({s for _, s, _ in result['shifts']})}")
    print(f"  -> {out}")


if __name__ == "__main__":
    main()
