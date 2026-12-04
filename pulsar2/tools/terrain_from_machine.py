#!/usr/bin/env python3
"""Extract the terrain profile of a level from the emulated machine.

The decoder in tools/levelgen.py reproduces level 1 to within 0.2 px but gets
level 2 wrong: the machine draws plateaus separated by jumps where the
arithmetic predicts ramps.  Rather than keep guessing at the step model, the
profile is read off the machine: every frame the game redraws the whole
scene, so the visible ground and ceiling are the truth.

The world advances a varying number of columns per frame, so frames are
stitched by finding the overlap between consecutive profiles: the new frame
must begin with the tail of the previous one.  That needs no assumption about
the scroll speed.

Analysis tool only: the numbers it prints are frozen into src/assets/.
"""

import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from analyze import load                     # noqa: E402
from trace import Machine                    # noqa: E402

DP = 0xCC00
LEVEL_BYTE = 0xCC52
LIVES_BYTE = 0xCC51
SCREEN_WIDTH = 40
PIXEL_WIDTH = SCREEN_WIDTH * 8
SCREEN_ROWS = 200
FRAME_ROUTINE = 0xBF4A
# The HUD occupies the top of the screen and, on the white levels (2, 5, 8),
# it is drawn in the very colour the terrain uses.  Everything above this row
# is therefore ignored; the highest ceiling in the game starts at row 17.
SCAN_TOP = 16

# palette index of each level's edge colour, from the descriptors
LEVEL_COLOUR = {1: 5, 2: 7, 3: 2, 4: 6, 5: 7, 6: 6, 7: 2, 8: 7, 9: 5}


# A byte holds eight pixels; precompute which palette index each pixel of a
# (shape byte, colour byte) pair takes, for the eight bits.
def column_profile(shape, colour, palette):
    """Ground and ceiling rows for every pixel column of the screen.

    The shape plane is 40 bytes per row; one byte is eight horizontal
    pixels.  A terrain pixel is a set bit whose colour field (bits 5-3 of
    the colour byte) equals the level colour.  Scanning a byte column once
    gives both the first and the last such pixel for each of its eight
    bits, which is the whole column at pixel resolution.
    """
    ground = [None] * PIXEL_WIDTH
    ceiling = [None] * PIXEL_WIDTH
    for col8 in range(SCREEN_WIDTH):
        first = [None] * 8
        last = [None] * 8
        for row in range(SCAN_TOP, SCREEN_ROWS):
            offset = row * SCREEN_WIDTH + col8
            bits = shape[offset]
            if not bits:
                continue
            on = (colour[offset] >> 3) & 7
            if on != palette:
                continue
            for bit in range(8):
                if bits & (0x80 >> bit):
                    if first[bit] is None:
                        first[bit] = row
                    last[bit] = row
        for bit in range(8):
            x = col8 * 8 + bit
            ground[x] = last[bit]
            if (first[bit] is not None and last[bit] is not None
                    and last[bit] - first[bit] > 12):
                ceiling[x] = first[bit]
    return ground, ceiling


def best_overlap(previous, current, max_shift=SCREEN_WIDTH):
    """Shift k such that current[0:n-k] equals previous[k:n], best match."""
    width = len(previous)
    best = (-1, 0)
    for shift in range(0, min(max_shift, width)):
        same = tested = 0
        for i in range(0, width - shift):
            a = previous[shift + i]
            b = current[i]
            if a is None or b is None:
                continue
            tested += 1
            if abs(a - b) <= 1:
                same += 1
        score = same / tested if tested else -1
        if score > best[0]:
            best = (score, shift)
    return best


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

    original_write = cpu.write

    def write(addr, value):
        if addr == LEVEL_BYTE:
            value = level
        original_write(addr, value)

    cpu.write = write

    palette = LEVEL_COLOUR[level]
    state = {"frame": 0, "previous": None}
    ground = []
    ceiling = []
    shifts = []
    original_step = cpu.step

    def step():
        if cpu.pc == FRAME_ROUTINE:
            # The frame's terrain has just been drawn for the previous frame.
            m.mem[LIVES_BYTE] = 200          # survive long enough to finish
            profile, roof = column_profile(m.banks[1], m.banks[0], palette)
            # The level opens with an empty screen; wait until the terrain is
            # there, otherwise the first forty columns are recorded as blank.
            if state["previous"] is None and sum(
                    1 for value in profile if value is not None) < 30:
                original_step()
                return
            previous = state["previous"]
            if previous is None:
                take = PIXEL_WIDTH
            else:
                score, take = best_overlap(previous, profile)
                shifts.append((state["frame"], take, round(score, 3)))
            if take:
                for col in range(PIXEL_WIDTH - take, PIXEL_WIDTH):
                    ground.append(profile[col])
                    ceiling.append(roof[col])
            state["previous"] = profile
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

    # Frames before the terrain appears leave blanks at the head of the strip;
    # drop them so column 0 is the level's first real column.
    while ground and ground[0] is None:
        ground.pop(0)
        ceiling.pop(0)

    return {
        "scale": 1,          # one value per pixel column
        "level": level,
        "colour": palette,
        "frames": state["frame"],
        "instructions": steps,
        "columns": len(ground),
        "ground": ground,
        "ceiling": ceiling,
        "shifts": shifts,
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("level", type=int, choices=range(1, 10))
    parser.add_argument("--frames", type=int, default=1200)
    parser.add_argument("--instructions", type=int, default=120_000_000)
    parser.add_argument("--binary", default="../work/extract/PULSAR.bin")
    parser.add_argument("--rom", default="to770.rom")
    parser.add_argument("--out", default=None)
    args = parser.parse_args()

    result = capture(args.level, args.frames, args.instructions,
                     args.rom, args.binary)
    out = args.out or f"../work/data/machine_level{args.level:02d}.json"
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w") as handle:
        json.dump(result, handle)

    ground = [g for g in result["ground"] if g is not None]
    roofs = [c for c in result["ceiling"] if c is not None]
    from collections import Counter
    hist = Counter(shift for _, shift, _ in result["shifts"])
    print(f"level {args.level}: {result['frames']} frames, "
          f"{result['columns']} columns -> {out}")
    if ground:
        print(f"  ground rows {min(ground)}..{max(ground)}")
    if roofs:
        print(f"  ceiling rows {min(roofs)}..{max(roofs)} "
              f"in {len(roofs)} columns")
    print(f"  shifts: {dict(sorted(hist.items()))}")


if __name__ == "__main__":
    main()
