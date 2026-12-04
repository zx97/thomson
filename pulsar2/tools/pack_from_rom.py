#!/usr/bin/env python3
"""Build the data pack from the terrain decoded out of the ROM.

The profiles come from `tools/rom_terrain.py` (the machine's own drawing
routine on the machine's own data), not from a capture.  The pack stores them
as one int16 row per pixel column and lets the engine rasterise the strip at
load, which takes the terrain from 5.1 MB to about 100 kB.

Rules applied here, all validated against the recordings:

* columns are joined by a straight segment when the profile has a hole
  (the neck of level 5's chamber);
* level 5's strip is closed by a vertical wall at its last drawn column
  (the back of the flower's chamber);
* level 1 loses its first 320 pixels, the long flat opening the port shortens;
* levels 6-9 are the mirror of 4-1, exactly as `$A4A6` builds them at start-up;
* no slope or corridor clamp: the ROM's cliffs and its 31-pixel neck are kept.

Version 5 stores each edge compressed: an absolute first row, then runs of a
constant slope, with an absolute escape for a cliff taller than 127 rows.
The pack drops to about ten kilobytes; the decoder is a running sum, so
loading costs nothing.

    python3 pack_from_rom.py --out ../work/reference/data/game_v4.dat
"""

import argparse
import json
import os
import struct
import sys

MAGIC = b"PULSAR2D"
VERSION = 5
HEIGHT = 200
COLUMNS = 9
MIRROR = {6: 4, 7: 3, 8: 2, 9: 1}
CLOSE_END = 0x01
SCREEN_WIDTH = 320
TRIM_START_PIXELS = {1: 320}


def read_pack(path):
    """Read the previous pack just for its object tables."""
    data = open(path, "rb").read()
    magic, version, count = struct.unpack_from("<8sII", data, 0)
    if magic != MAGIC:
        raise SystemExit(f"{path}: bad magic")
    offset = 16
    levels = []
    for _ in range(count):
        colour, width, height, start = struct.unpack_from("<BHHH", data, offset)
        offset += 7
        if version >= 4:
            offset += 1                      # flags
        ground_count, = struct.unpack_from("<H", data, offset)
        offset += 2 + 2 * ground_count
        ceiling_count, = struct.unpack_from("<H", data, offset)
        offset += 2 + 2 * ceiling_count
        if version < 4:
            offset += width * height
        object_count, = struct.unpack_from("<I", data, offset)
        offset += 4
        objects = [struct.unpack_from("<BBH", data, offset + 4 * i)
                   for i in range(object_count)]
        offset += 4 * object_count
        levels.append({"colour": colour, "start": start, "objects": objects})
    return levels


def bridge(values):
    """Draw a straight segment across a hole in a profile."""
    out = list(values)
    n = len(out)
    i = 0
    while i < n:
        if out[i] is None:
            j = i
            while j < n and out[j] is None:
                j += 1
            if i > 0 and j < n and out[i - 1] is not None and out[j] is not None:
                a, b = out[i - 1], out[j]
                span = j - i + 1
                for k in range(i, j):
                    out[k] = round(a + (b - a) * (k - i + 1) / span)
            i = j
        else:
            i += 1
    return out


def last_drawn(*profiles):
    last = None
    for profile in profiles:
        for x in range(len(profile) - 1, -1, -1):
            if profile[x] is not None:
                last = x if last is None else max(last, x)
                break
    return last


ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def load_profile(level):
    path = os.path.join(ROOT, "work", "data", f"rom_level{level:02d}.json")
    with open(path) as handle:
        data = json.load(handle)
    # Bridge while the values are still None: the -1 sentinel would hide the
    # holes from the routine.
    ground = [-1 if v is None else v for v in bridge(data["ground"])]
    ceiling = [-1 if v is None else v for v in bridge(data["ceiling"])]
    if level != 5:
        # The last frame of a decode leaves its newest column blank, which
        # showed as an eight-pixel hole just before the next level.  Level 5
        # keeps its tail on purpose: it is the stopped scroll, not a hole.
        last = None
        for profile in (ground, ceiling):
            for x in range(len(profile) - 1, -1, -1):
                if profile[x] >= 0:
                    last = x if last is None else max(last, x)
                    break
        if last is not None:
            ground = ground[:last + 1]
            ceiling = ceiling[:last + 1]
    return ground, ceiling


def encode_profile(profile):
    """Compress one edge: a first absolute row, then runs of a constant slope.

    A cliff bigger than a byte is stored as an absolute column (count 0), so
    the result is exact for every profile, not just the smooth ones.
    """
    out = bytearray(struct.pack("<h", profile[0]))
    previous = profile[0]
    index = 1
    count = len(profile)
    while index < count:
        delta = profile[index] - previous
        if -127 <= delta <= 127:
            end = index
            while (end < count and end - index < 255 and
                   profile[end] - profile[end - 1] == delta):
                end += 1
            out += bytes([end - index, delta & 0xFF])
            previous = profile[end - 1]
            index = end
        else:
            out += bytes([0]) + struct.pack("<h", profile[index])
            previous = profile[index]
            index += 1
    return bytes(out)


def mirror_profile(ground, ceiling):
    return list(reversed(ground)), list(reversed(ceiling))


def overlap(previous, current, limit=400):
    """Columns of `current` that repeat the end of `previous`.

    Every level starts with the last screen of the one before: the streams
    overlap by one screen so the machine can keep drawing without a seam.
    Putting the levels end to end without removing the duplicate shows that
    screen twice and leaves a step in the ground.
    """
    best = 0
    for k in range(1, min(limit, len(previous), len(current)) + 1):
        tested = same = 0
        for i in range(k):
            a, b = previous[len(previous) - k + i], current[i]
            if a < 0 or b < 0:
                continue
            tested += 1
            if abs(a - b) <= 1:
                same += 1
        if tested >= 0.8 * k and same == tested:
            best = k
    return best


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    parser.add_argument("--source-pack",
                        default=os.path.join(root, "work/game_v3.dat"),
                        help="previous pack, used for the object tables")
    parser.add_argument("--out",
                        default=os.path.join(root, "work/game.dat"))
    args = parser.parse_args()

    objects = read_pack(args.source_pack)
    profiles = {}
    for level in range(1, 6):
        ground, ceiling = load_profile(level)
        trim = TRIM_START_PIXELS.get(level, 0) // 8 * 8
        if trim:
            ground = ground[trim:]
            ceiling = ceiling[trim:]
        profiles[level] = (ground, ceiling)
    for level, source in MIRROR.items():
        ground, ceiling = profiles[source]
        profiles[level] = mirror_profile(ground, ceiling)

    # Every level but the sixth opens with the last screen of the one before.
    # The duplication is kept: it is what lets the engine swap levels while
    # the camera sits on that screen, so the world scrolls on without a jump.
    # The level ends one screen early (see game.cpp), which is where the swap
    # happens: the screen is the same before and after, only the colour and
    # the level number change.
    starts = {level: objects[level - 1]["start"] for level in range(1, 10)}
    # Make the duplicated screen exactly match: the engine swaps levels while
    # the camera sits on it, so the pixels must be identical or the screen
    # would shift at the boundary.  Level 6 is the one that starts fresh.
    for level in range(2, 10):
        if level == 6:
            continue
        ground, ceiling = profiles[level]
        prev_ground, prev_ceiling = profiles[level - 1]
        if len(prev_ground) < SCREEN_WIDTH or len(ground) < SCREEN_WIDTH:
            continue
        profiles[level] = (prev_ground[-SCREEN_WIDTH:] + ground[SCREEN_WIDTH:],
                           prev_ceiling[-SCREEN_WIDTH:] + ceiling[SCREEN_WIDTH:])


    out = bytearray(MAGIC)
    out += struct.pack("<II", VERSION, COLUMNS)
    total_px = 0
    for level in range(1, 10):
        ground, ceiling = profiles[level]
        width = len(ground)
        colour = objects[level - 1]["colour"]
        start = starts[level]
        flags = CLOSE_END if level == 5 else 0
        out += struct.pack("<BHHHB", colour, width, HEIGHT, start, flags)
        ground_blob = encode_profile(ground)
        ceiling_blob = encode_profile(ceiling)
        out += struct.pack("<I", len(ground_blob)) + ground_blob
        out += struct.pack("<I", len(ceiling_blob)) + ceiling_blob
        table = objects[level - 1]["objects"]
        out += struct.pack("<I", len(table))
        for kind, variant, column in table:
            out += struct.pack("<BBH", kind, variant, column)
        total_px += width
        print(f"  niveau {level}: {width} px, {len(table)} objets"
              + (", fermeture" if flags & CLOSE_END else ""))

    with open(args.out, "wb") as handle:
        handle.write(out)
    print(f"pack {VERSION}: {len(out)} octets ({total_px} colonnes, "
          f"{total_px * 4} octets de profils) -> {args.out}")


if __name__ == "__main__":
    main()
