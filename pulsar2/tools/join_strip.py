#!/usr/bin/env python3
"""Join the dumped frames into a horizontal strip, the way it was done by hand.

The frames in work/reference/captures/levelNN are one second apart and already
320x200.  Consecutive frames overlap by about 34 of their 40 columns, so the
step is found by matching the play area only — never the HUD, which is what
made the first attempt drift.

The step is searched around the measured 5.6 columns per second, and a frame
whose match is poor is skipped rather than glued in: that is the case where
the player died.

Usage:
    join_strip.py 1 --colour 5 -o /dev/shm/opencode/join01.png
"""

import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import png                                   # noqa: E402

GAME_W = 320
GAME_H = 200
HUD_ROWS = 16
COLS = 40


def load(path):
    width, height, rows = png.read_rgb(path)
    palette = png.RGB

    def index(colour):
        return min(range(8), key=lambda k: sum(
            (a - b) ** 2 for a, b in zip(colour, palette[k])))

    return [[index(rows[y][x]) for x in range(width)] for y in range(height)]


def profile(grid, colour):
    """One row per pixel column: the machine draws at pixel resolution."""
    out = []
    for x in range(GAME_W):
        rows = [y for y in range(HUD_ROWS, GAME_H) if grid[y][x] == colour]
        out.append(rows[-1] if rows else None)
    return out


def ink_masks(grid):
    """One bitmask of the rows that carry ink, per pixel column.

    Aligning on the terrain row alone is ambiguous on the long plateaus of
    level 2: every shift matches.  The objects, the shots and the ship all move
    with the scenery, so comparing whole columns breaks the tie.
    """
    masks = []
    for x in range(GAME_W):
        bits = 0
        for y in range(HUD_ROWS, GAME_H):
            if grid[y][x]:
                bits |= 1 << (y - HUD_ROWS)
        masks.append(bits)
    return masks


def best_ink_step(previous, current, low=0, high=80):
    best = None
    for step in range(low, high + 1):
        diff = 0
        for i in range(0, GAME_W - step):
            diff += bin(previous[step + i] ^ current[i]).count("1")
        if best is None or diff < best[0]:
            best = (diff, step)
    return best


def best_step(previous, current, low=0, high=80):
    candidates = []
    for step in range(low, high + 1):
        total = tested = 0
        for i in range(0, GAME_W - step):
            a = previous[step + i]
            b = current[i]
            if a is None or b is None:
                continue
            tested += 1
            total += abs(a - b)
        if tested < 150:
            continue
        candidates.append((total / tested, step))
    if not candidates:
        return None
    return min(candidates)


def columns_of(grid, start, count):
    """The last `count` pixel columns of a frame."""
    return [[[grid[y][x]] for y in range(GAME_H)]
            for x in range(GAME_W - count, GAME_W)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("level", type=int)
    parser.add_argument("--colour", type=int, required=True)
    parser.add_argument("--dir", default=None)
    parser.add_argument("-o", "--out", required=True)
    parser.add_argument("--max-diff", type=float, default=12.0)
    parser.add_argument("--max-ink", type=float, default=900.0,
                        help="pixels of disagreement above which the column "
                             "match is considered lost")
    args = parser.parse_args()

    directory = args.dir or os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "..", "assets", "pulsar2",
        "captures", f"level{args.level:02d}")
    names = sorted(name for name in os.listdir(directory) if name[0].isdigit())
    if not names:
        raise SystemExit(f"no frames in {directory}")

    first = load(os.path.join(directory, names[0]))
    profile_now = profile(first, args.colour)
    strip = [[[first[y][x]] for y in range(GAME_H)] for x in range(GAME_W)]
    columns = list(profile_now)
    ink_now = ink_masks(first)

    steps = []
    skipped = []
    for name in names[1:]:
        grid = load(os.path.join(directory, name))
        current = profile(grid, args.colour)
        current_ink = ink_masks(grid)
        match = best_ink_step(ink_now, current_ink)
        if match is not None and match[0] > args.max_ink:
            match = best_step(profile_now, current)
        if match is None or match[0] > args.max_diff:
            skipped.append((name, None if match is None else round(match[0], 1)))
            continue
        _, step = match
        steps.append(step)
        strip.extend(columns_of(grid, GAME_W - step, step))
        columns.extend(current[GAME_W - step:])
        profile_now = current
        ink_now = current_ink

    width = len(strip)
    sheet = bytearray(width * GAME_H)
    for index, column in enumerate(strip):
        for y in range(GAME_H):
            sheet[y * width + index] = column[y][0]
    os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
    png.write_indexed(args.out, width, GAME_H, sheet, scale=1)

    from collections import Counter
    print(f"level {args.level}: {len(columns)} columns -> {args.out} "
          f"({width}x{GAME_H})")
    print(f"  frames {len(names)}, used {len(names) - len(skipped)}, "
          f"skipped {len(skipped)}")
    print(f"  steps: {dict(sorted(Counter(steps).items()))}")
    if skipped:
        print(f"  first skips: {skipped[:5]}")


if __name__ == "__main__":
    main()
