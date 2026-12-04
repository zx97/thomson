#!/usr/bin/env python3
"""Rebuild a level's ground and ceiling by running the ROM's terrain routines.

No game boot and no emulation of the game loop: the harness sets the zero page
exactly as the level initialiser `$BD2F` does from the descriptor at `$BBEF`,
stubs the two routines that are not terrain (`$C3AD`, `$C48A`), runs `$A4A6`
once so that levels 6-9 have their mirrored banks, then calls `$BE2D` once per
frame and reads the screen.

Each call repaints the whole 320-pixel band scrolled by eight pixels, so the
newest world column is the right-hand byte column of the screen.  The run
stops when the level's stream pointer reaches the end address in the table at
`$BC6D`, which is the same test the game makes.

This is the machine's own code on the machine's own data; it is the reference
the hand-written decoder in `levelgen.py` is checked against.

    python3 rom_terrain.py 1 --out ../work/data/rom_level01.json
    python3 rom_terrain.py all
"""

import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from analyze import load                      # noqa: E402
from trace import Machine                     # noqa: E402

VRAM_LO = 0x4000
SCREEN_WIDTH = 40
SCREEN_ROWS = 200
PIXEL_WIDTH = 320
# The harness screen holds nothing but terrain (no HUD, no objects), so the
# scan starts at the top: a ceiling may legitimately rise above row 16.
SCAN_TOP = 0

TABLE = 0xBBEF
ENTRY = 14
END_TABLE = 0xBC6D
SENTINEL = 0x2FFE

# Neither routine touches the terrain: $C3AD draws the level's side pattern,
# $C48A animates objects, $C9A2 drives the sound chip.
STUBS = (0xC3AD, 0xC48A, 0xC9A2)

# Zero-page variables, direct page $CC.
DP = 0xCC
V_STREAM = 0x2F
V_OBJECTS = 0x22
V_STREAM2 = 0x33
V_COLUMN = 0x20
V_VRAM1 = 0x2B
V_VRAM2 = 0x2D
V_TIMING = 0x3B
V_COLOUR = 0x1D
V_RUN1 = 0x39
V_RUN2 = 0x3A
V_FILL1 = 0x36
V_FILL2 = 0x37
V_WIDTH = 0x29
V_STATUS = 0x46
STATUS_BLOCK = 0x2000


def word(mem, address):
    return (mem[address] << 8) | mem[address + 1]


def column_profile(shape, colour, palette):
    """Ground (last) and ceiling (first) row of every pixel column.

    The harness draws nothing but terrain, so the shape plane alone is
    authoritative; `palette` is kept for the captures, where the HUD shares the
    level's colour.  A value of None means "any set pixel counts".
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
            if palette is not None and ((colour[offset] >> 3) & 7) != palette:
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


# Level 5 does not end on an address: the scroll stops with the flower on
# screen and the player's shot closes the level, so the table's entry points at
# the mirrored bank.  Its stream really ends where the second region begins.
LEVEL_END_OVERRIDE = {5: 0xB461}


def clean_ceiling(ground, ceiling):
    """Drop ceiling pixels that are not part of a sustained roof.

    A vertical wall in the ground edge puts two separated pixels in one byte
    column, which the first/last rule reads as a roof.  A real ceiling runs
    over many columns, so short runs are noise.
    """
    runs = []
    start = None
    for index, value in enumerate(ceiling):
        if value is not None:
            if start is None:
                start = index
        elif start is not None:
            runs.append((start, index))
            start = None
    if start is not None:
        runs.append((start, len(ceiling)))
    out = [None] * len(ceiling)
    for start, end in runs:
        if end - start < 3:
            continue
        for index in range(start, end):
            out[index] = ceiling[index]
    return out


def level_end(binary, base, level):
    if level in LEVEL_END_OVERRIDE:
        return LEVEL_END_OVERRIDE[level]
    offset = END_TABLE + (level - 1) * 3 - base
    return (binary[offset] << 8) | binary[offset + 1]


class Rom:
    def __init__(self, binary, base):
        self.m = Machine(binary, base)
        self.m.no_gameport = True
        self.m.fast_delays = True
        for address in STUBS:
            self.m.mem[address] = 0x39          # RTS
        self.cpu = self.m.cpu
        self.cpu.dp = DP
        self.cpu.s = 0x3BFE
        self.mem = self.m.mem
        self.mem[V_STATUS] = STATUS_BLOCK >> 8
        self.mem[V_STATUS + 1] = STATUS_BLOCK & 0xFF

    def call(self, address, max_steps=5_000_000):
        cpu = self.cpu
        cpu.push16(SENTINEL)
        cpu.pc = address
        steps = 0
        while cpu.pc != SENTINEL:
            cpu.step()
            steps += 1
            if steps > max_steps:
                raise RuntimeError(f"${address:04X} did not return")
        return steps

    def build_banks(self):
        self.call(0xA4A6)

    def set_level(self, level):
        desc = TABLE + ENTRY * (level - 1)
        mem = self.mem
        mem[STATUS_BLOCK + 3] = level
        stream = word(mem, desc)
        second = word(mem, desc + 4)
        mem[DP * 0x100 + V_STREAM] = stream >> 8
        mem[DP * 0x100 + V_STREAM + 1] = stream & 0xFF
        mem[DP * 0x100 + V_RUN1] = mem[stream]
        mem[DP * 0x100 + V_OBJECTS] = word(mem, desc + 2) >> 8
        mem[DP * 0x100 + V_OBJECTS + 1] = word(mem, desc + 2) & 0xFF
        mem[DP * 0x100 + V_STREAM2] = second >> 8
        mem[DP * 0x100 + V_STREAM2 + 1] = second & 0xFF
        if second:
            mem[DP * 0x100 + V_RUN2] = mem[second]
        for var, value in ((V_COLUMN, word(mem, desc + 6)),
                           (V_VRAM1, word(mem, desc + 8)),
                           (V_VRAM2, word(mem, desc + 10))):
            mem[DP * 0x100 + var] = value >> 8
            mem[DP * 0x100 + var + 1] = value & 0xFF
        mem[DP * 0x100 + V_TIMING] = mem[desc + 12]
        mem[DP * 0x100 + V_COLOUR] = mem[desc + 13]
        mem[DP * 0x100 + V_WIDTH] = 0
        # The painter writes the shape plane first and expects the PRC to be
        # on it: the machine leaves $E7C3 with bit 0 set after its init.
        self.m.prc = 0x01
        mem[0xE7C3] = 0x01
        mem[DP * 0x100 + V_FILL1] = SCREEN_WIDTH
        mem[DP * 0x100 + V_FILL2] = SCREEN_WIDTH
        return {
            "stream": stream,
            "stream_second": second,
            "vram1": word(mem, desc + 8),
            "vram2": word(mem, desc + 10),
            "colour_byte": mem[desc + 13],
            "palette": (mem[desc + 13] >> 3) & 7,
            "timing": mem[desc + 12],
        }

    def stream_pointer(self):
        return word(self.mem, DP * 0x100 + V_STREAM)

    def screen(self, palette):
        # Nothing but terrain is on the screen in this harness, so the shape
        # plane is enough and no colour match is needed.
        return column_profile(self.m.banks[1], self.m.banks[0], None)


def decode(level, binary, base):
    rom = Rom(binary, base)
    rom.build_banks()
    info = rom.set_level(level)
    palette = info["palette"]
    end = level_end(binary, base, level)

    # Every frame repaints the whole band shifted by exactly eight pixels, so
    # screen column x of frame k is world column 8k + x - 319.  Laying every
    # frame at its offset both assembles the strip and checks the assumption:
    # the frames must agree wherever they overlap.
    width = 8 * 2000 + PIXEL_WIDTH
    ground = [None] * width
    ceiling = [None] * width
    conflicts = 0
    frames = 0
    while rom.stream_pointer() < end:
        rom.call(0xBE2D)
        g, c = rom.screen(palette)
        base = frames * 8
        for x in range(PIXEL_WIDTH):
            i = base + x
            if ground[i] is not None and g[x] is not None and abs(ground[i] - g[x]) > 1:
                conflicts += 1
            if ground[i] is None:
                ground[i] = g[x]
            if ceiling[i] is None:
                ceiling[i] = c[x]
        frames += 1
        if frames > 2000:
            raise RuntimeError(f"level {level} never reached ${end:04X}")
    # The first screen holds world columns before the level starts; the level's
    # own column 0 is at offset 320 in this layout.
    start = PIXEL_WIDTH
    ground = ground[start:start + frames * 8]
    ceiling = ceiling[start:start + frames * 8]

    ceiling = clean_ceiling(ground, ceiling)
    return {
        "level": level,
        "palette": palette,
        "frames": frames,
        "conflicts": conflicts,
        "columns": len(ground),
        "ground": ground,
        "ceiling": ceiling,
        **{k: v for k, v in info.items() if k != "palette"},
        "source": "rom: $BE2D / $BF4A",
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("level", choices=["all"] + [str(n) for n in range(1, 10)])
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    parser.add_argument("--binary",
                        default=os.path.join(root, "work/extract/PULSAR.bin"))
    parser.add_argument("--out-dir", default=os.path.join(root, "work/data"))
    args = parser.parse_args()

    binary, base = load(args.binary)
    levels = range(1, 10) if args.level == "all" else [int(args.level)]
    for level in levels:
        result = decode(level, binary, base)
        out = os.path.join(args.out_dir, f"rom_level{level:02d}.json")
        with open(out, "w") as handle:
            json.dump(result, handle, separators=(",", ":"))
        ground = [g for g in result["ground"] if g is not None]
        roofs = [c for c in result["ceiling"] if c is not None]
        print(f"level {level}: {result['frames']} frames, "
              f"{result['columns']} px, ground {min(ground)}..{max(ground)}"
              + (f", ceiling {min(roofs)}..{max(roofs)} in {len(roofs)} px"
                 if roofs else ", no ceiling")
              + f" -> {out}")


if __name__ == "__main__":
    main()
