#!/usr/bin/env python3
"""Capture every level's terrain from the machine, in one go.

Long-running companion to terrain_from_machine.py: it walks levels 2 to 9,
one after the other, and writes work/data/machine_levelNN.json for each.  Run
it in the background; it prints a line per level as it finishes.
"""

import json
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import terrain_from_machine as capture       # noqa: E402

# frames to allow per level: generous, the capture stops when the columns stop
# growing or when the cap is reached
FRAMES = {1: 900, 2: 1100, 3: 3100, 4: 900, 5: 600, 6: 1000, 7: 2800, 8: 1400, 9: 1100}
INSTRUCTIONS = 400_000_000


def main():
    levels = [int(a) for a in sys.argv[1:]] or sorted(FRAMES)
    out_dir = "../work/data"
    os.makedirs(out_dir, exist_ok=True)
    for level in levels:
        start = time.time()
        result = capture.capture(level, FRAMES[level], INSTRUCTIONS,
                                 "to770.rom",
                                 "../work/extract/PULSAR.bin")
        path = os.path.join(out_dir, f"machine_level{level:02d}.json")
        with open(path, "w") as handle:
            json.dump(result, handle)
        ground = [g for g in result["ground"] if g is not None]
        roofs = [c for c in result["ceiling"] if c is not None]
        print(f"level {level}: {result['frames']} frames, "
              f"{result['columns']} columns, "
              f"ground {min(ground) if ground else '-'}.."
              f"{max(ground) if ground else '-'}, "
              f"ceiling columns {len(roofs)}, "
              f"{time.time() - start:.0f}s -> {path}", flush=True)


if __name__ == "__main__":
    main()
