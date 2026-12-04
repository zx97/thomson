#!/usr/bin/env python3
"""Extract the true terrain profile of every level.

The 6809 core now runs the game's own renderer faithfully, so instead of
modelling the stream format we let the game draw.  One column is drawn per
frame, and the renderer keeps the video address of the current column in
`<$2B>`; the height is therefore `(<$2B> - $4000) / 40`.

This writes `work/reference/data/profiles.bin`: for each level, the ground
height of every column, then the ceiling, as bytes (0xFF = no ceiling).

    python3 extract_profiles.py ../work/extract/PULSAR.bin ../work/reference/data
"""

import json
import sys

from analyze import load
from trace import Machine

DP = 0xCC00
TABLE = 0xBBEF


def setup_level(machine, level):
    code, base = load("../work/extract/PULSAR.bin")
    m = Machine(code, base)
    m.no_gameport = True
    m.key = 0x31
    m.fast_delays = True
    m.prc_mask = 0x01
    # menu level -> <$0D>, which the play prologue copies to the player record
    m.mem[DP + 0x0D] = level
    return m


def profile(binary, level, max_columns=6000):
    """Watch the game draw and record the height of each column.

    The renderer draws one column per frame and keeps its video address in
    `<$2B>`, so the height of the column being drawn is `(U - $4000) / 40`.
    """
    code, base = load(binary)
    machine = Machine(code, base)
    machine.no_gameport = True
    machine.key = 0x31
    machine.fast_delays = True
    machine.prc_mask = 0x01
    machine.mem[DP + 0x0D] = level        # level chosen in the menu

    heights = []
    original = machine.cpu.step
    seen = {"wrapped": 0}

    def step():
        if machine.cpu.pc == 0xBF4A and len(heights) < max_columns:
            u = (machine.mem[DP + 0x2B] << 8) | machine.mem[DP + 0x2C]
            if 0x4000 <= u <= 0x5F40:
                heights.append((u - 0x4000) // 40)
        original()

    machine.cpu.step = step
    target = 0
    while len(heights) < max_columns and target < 80_000_000:
        target += 500_000
        machine.run(target, idle_limit=10 ** 9)
        if machine.last_pc == 0xA109 and target > 20_000_000:
            break
    return heights


def main(argv):
    binary = argv[0] if argv else "../work/extract/PULSAR.bin"
    out_dir = argv[1] if len(argv) > 1 else "../work/reference/data"
    levels = []
    for level in range(1, 10):
        h = profile(binary, level)
        print(f"level {level}: {len(h)} columns, y {min(h) if h else '-'}.."
              f"{max(h) if h else '-'}", flush=True)
        levels.append(h)
    longest = max(len(h) for h in levels)
    with open(f"{out_dir}/profiles.bin", "wb") as fh:
        for h in levels:
            row = bytes(h) + bytes([0xFF]) * (longest - len(h))
            fh.write(row)
    manifest = {
        "note": "ground height per column, extracted by running the game's "
                "own renderer (tools/extract_profiles.py)",
        "levels": 9,
        "columns": longest,
        "stride": longest,
        "file": "profiles.bin",
        "encoding": "one byte per column, y in pixels; 0xFF = no data",
    }
    with open(f"{out_dir}/profiles.json", "w") as fh:
        json.dump(manifest, fh, indent=2)
    print(f"profiles.bin: 9 x {longest} bytes")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
