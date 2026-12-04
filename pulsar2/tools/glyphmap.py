#!/usr/bin/env python3
"""Rebuild the text layout of a screen from a trace.py glyph log.

`trace.py --log-pc A1E4` records (A, U) for every character drawn by the
game's character routine.  This turns that log back into 40x25 text screens,
which is how the menu and status layouts are recovered for the port.

    python3 glyphmap.py glyphs.txt
"""

import sys

BASE = 0x4000
COLS = 40
ROWS = 200


def main(argv):
    path = argv[0]
    entries = []
    for line in open(path):
        parts = line.split()
        if len(parts) < 4:
            continue
        step = int(parts[0])
        char = int(parts[2].split("=")[1], 16)
        u = int(parts[3].split("=")[1], 16)
        entries.append((step, char, u))

    screens = []
    grid = {}
    last_y = -1
    for step, char, u in entries:
        off = u - BASE
        y, x = divmod(off, COLS)
        if not (0 <= y < ROWS and 0 <= x < COLS):
            continue
        if last_y >= 0 and y < last_y - 1:
            screens.append(grid)
            grid = {}
        last_y = y
        grid[y * COLS + x] = char
    if grid:
        screens.append(grid)

    for index, screen in enumerate(screens):
        print(f"--- screen {index} ---")
        rows = sorted({k // COLS for k in screen})
        for row in rows:
            line = "".join(chr(screen.get(row * COLS + c, 0x20) & 0x7F)
                           for c in range(COLS))
            print(f"{row:3d} |{line.rstrip()}")
        print()
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
