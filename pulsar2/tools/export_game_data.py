#!/usr/bin/env python3
"""Pack the extracted game data into a platform-independent binary.

The terrain is stored as the pixels the machine actually displayed: one
byte per pixel column and row, 0 for empty and the level colour for terrain.
The engine blits that strip; it does not model slopes or staircases.

Format (little-endian):

    "PULSAR2D"            8 bytes
    version               u32 (3)
    level_count           u32
    for each level:
        colour            u8
        width             u16   (pixel columns)
        height            u16   (200)
        start_column      u16   (global game column)
        ground_count      u16
        ground[]          i16
        ceiling_count     u16
        ceiling[]         i16   (-1 = open)
        terrain[]         u8[width*height]
        object_count      u32
        objects[]         type u8, variant u8, column u16

Every level is rasterised from its per-pixel profile in terrain.json.  The
profiles come from the machine capture where one exists, from the joined
recording otherwise.

Usage:
    python3 export_game_data.py \
        ../work/reference/data/terrain.json \
        ../work/game.dat
"""

import json
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import png  # noqa: E402

MAGIC = b"PULSAR2D"
VERSION = 3
WIDTH = 320
HEIGHT = 200
HUD_ROWS = 16


def nearest_index(rgb):
    return min(range(8), key=lambda k: sum(
        (a - b) ** 2 for a, b in zip(rgb, png.RGB[k])))


def clean_edge(values, max_jump=18, max_run=16):
    """Remove isolated spikes that return to the same level.

    A real cliff keeps its new level; a one-to-four-column spur that goes up
    and immediately comes back is a capture artefact and becomes a wall in
    the renderer and in collision.
    """
    out = list(values)
    n = len(out)
    i = 0
    while i < n:
        j = i
        while j + 1 < n and abs(out[j + 1] - out[i]) <= 8:
            j += 1
        if i > 0 and j < n - 1:
            left = out[i - 1]
            right = out[j + 1]
            if (left >= 0 and right >= 0 and abs(left - right) <= 20
                    and abs(out[i] - left) > max_jump
                    and abs(out[i] - right) > max_jump
                    and j - i + 1 <= max_run):
                span = j - i + 1
                for k in range(i, j + 1):
                    out[k] = round(left + (right - left) * (k - i + 1) / (span + 1))
        i = j + 1
    return out


def clean_ceiling(values, max_gap=10000, max_step=40):
    """Remove ceiling spikes, then fill short holes between ceiling segments.

    A long gap is a real open section and stays open; a short hole is a lost
    pixel in the capture and is interpolated between the two ceiling ends.
    """
    out = clean_edge(values)
    n = len(out)
    i = 0
    while i < n:
        if out[i] >= 0:
            i += 1
            continue
        start = i
        while i < n and out[i] < 0:
            i += 1
        end = i - 1
        if start > 0 and i < n:
            left = out[start - 1]
            right = out[i]
            if (left >= 0 and right >= 0
                    and end - start + 1 <= max_gap
                    and abs(left - right) <= max_step):
                span = end - start + 1
                for k in range(start, i):
                    out[k] = round(left + (right - left) * (k - start + 1) / (span + 1))
    return out


def clamp_slope(values, max_step=8, threshold=8):
    """Turn a near-vertical wall into a short ramp.

    The ship climbs 1.4 px per tick while the world scrolls 0.96 px, so a
    slope of at most eight rows per eight-pixel column is flyable.  A capture
    seam that jumps 70 rows in one column is not: clamp the jump and let the
    following columns cover the rest of the height.
    """
    out = list(values)
    for i in range(1, len(out)):
        if out[i] is None or out[i - 1] is None:
            continue
        delta = out[i] - out[i - 1]
        if delta > threshold:
            out[i] = out[i - 1] + max_step
        elif delta < -threshold:
            out[i] = out[i - 1] - max_step
    return out


# For every level the machine agrees with itself: the last object sits a few
# pixels before the end of the level (level 1: 2936 px of 2999, level 4: 3000
# of 2976, level 5: 1536 of 1584).  The streams of levels 3, 7, 8 and 9 decode
# past the real end and add thousands of empty columns, so those levels are
# cut where their own object table ends.
LEVEL_LIMITS = {
    3: 2984,    # objects end at 2936
    4: 2976,    # 62 s
    5: 1584,    # 33 s
    # Levels 6-9 are mirrored copies of 4-1 (built below), so they take their
    # source's length and need no limit.
}
MIN_CEILING_GAP = 48


def limit_level(ground, ceiling, level):
    """Cut the stream-derived levels to the recording length and keep the
    ceiling above the ground.

    The stream decoder read past the level end on 3-6 (levels never finished)
    and merged the two edges, so ground and ceiling crossed.  The recording
    gives the real duration; the ceiling is clamped to the same gap the game
    uses for collision.
    """
    width = LEVEL_LIMITS.get(level)
    if width is not None:
        ground = ground[:width]
        ceiling = ceiling[:width] if ceiling else ceiling
    if ceiling and len(ceiling) < len(ground):
        ceiling = list(ceiling) + [ceiling[-1]] * (len(ground) - len(ceiling))
    if ceiling:
        ceiling = list(ceiling)
        for i in range(min(len(ground), len(ceiling))):
            if ceiling[i] < 0:
                continue
            ceiling[i] = min(ceiling[i], ground[i] - MIN_CEILING_GAP)
            if ceiling[i] < HUD_ROWS:
                ceiling[i] = HUD_ROWS
    return ground, ceiling


def profile_terrain(ground, ceiling, colour):
    width = len(ground)
    pixels = bytearray(width * HEIGHT)

    def plot(x, y):
        # From the very top: a cliff that starts at row 0 must reach the
        # border, otherwise the ceiling looks like it floats under the HUD.
        if 0 <= x < width and 0 <= y < HEIGHT:
            pixels[y * width + x] = colour

    def connect(x, y0, y1, is_ceiling):
        # An absent edge (-1) must not be joined: filling towards -1 drew a
        # long vertical line where a level simply stops having a ceiling.
        if y0 < 0 or y1 < 0:
            if y1 >= 0:
                plot(x, y1)
            return
        if is_ceiling:
            if y1 > y0 + 1 and x > 0:
                for y in range(y0, y1 + 1):
                    plot(x - 1, y)
            elif y1 < y0 - 1:
                for y in range(y1, y0 + 1):
                    plot(x, y)
        else:
            if y1 > y0 + 1:
                for y in range(y0, y1 + 1):
                    plot(x, y)
            elif y1 < y0 - 1 and x > 0:
                for y in range(y1, y0 + 1):
                    plot(x - 1, y)
        plot(x, y1)

    prev = ground[0]
    for x, value in enumerate(ground):
        connect(x, prev, value, False)
        prev = value
    if ceiling:
        prev = ceiling[0]
        for x, value in enumerate(ceiling):
            if value < 0 or prev < 0:
                prev = value
                continue
            connect(x, prev, value, True)
            prev = value
    return width, HEIGHT, pixels


# The ship climbs 1.4 px per tick while the world scrolls 0.96 px, so it can
# follow an edge that moves at most ~1.4 px per column.  The captures contain
# stretches that rise much faster (a floor climbing 8 px per column): the ship
# cannot follow them and the passage is impossible.
MAX_EDGE_RATE = 1.2


def make_flyable(ground, ceiling):
    """Turn an unflyable climb into a ramp.

    Only the two dangerous directions are limited: a floor that rises faster
    than the ship can climb, and a ceiling that descends faster than it can
    dive.  A floor that drops or a ceiling that rises only widens the
    corridor, so they keep the captured shape.
    """
    out = list(ground)
    for i in range(1, len(out)):
        if out[i] < out[i - 1] - MAX_EDGE_RATE:
            out[i] = int(round(out[i - 1] - MAX_EDGE_RATE))
    if ceiling:
        # The ceiling cannot go higher than the top of the play area, so the
        # floor must leave room for the corridor under it: a floor that climbs
        # into the HUD closes the passage completely.
        floor_limit = HUD_ROWS + MIN_CEILING_GAP
        out = [max(value, floor_limit) for value in out]
    if ceiling:
        ceiling = list(ceiling)
        for i in range(1, len(ceiling)):
            if ceiling[i] >= 0 and ceiling[i - 1] >= 0:
                if ceiling[i] > ceiling[i - 1] + MAX_EDGE_RATE:
                    ceiling[i] = int(round(ceiling[i - 1] + MAX_EDGE_RATE))
    return out, ceiling


def join_edges(prepared):
    """Make both edges continuous across a level seam.

    Each level starts where the previous one ends.  When the two rows differ
    (the vertical alignment had to be capped, or the capture is off), the
    first columns of the new level are ramped from the previous end to the
    level's own height: a short slope instead of a step in the middle of the
    screen.  The ceiling is ramped by the same amount, so the corridor keeps
    its shape.
    """
    span_max = 48
    for i, entry in enumerate(prepared):
        ground, ceiling = entry[1], entry[2]
        if i == 0 or not ground:
            continue
        previous_ground = prepared[i - 1][1]
        if not previous_ground:
            continue
        delta = ground[0] - previous_ground[-1]
        if delta:
            span = min(span_max, len(ground))
            for k in range(span):
                shift = round(delta * (span - k) / span)
                ground[k] -= shift
                if ceiling and ceiling[k] >= 0:
                    ceiling[k] -= shift


def join_ceilings(prepared):
    """Make the ceiling continuous across a level seam.

    The capture stops the ceiling a little before the end of a level and
    starts it a little after the beginning of the next one, so the corridor
    showed a gap at every transition.  When both sides have a ceiling, each
    one is extended to the seam.  A level with no ceiling at all (1 and 9 are
    open sky) leaves its neighbour open, as on the machine.
    """
    for i, entry in enumerate(prepared):
        ground, ceiling = entry[1], entry[2]
        if not ceiling:
            continue
        valid = [k for k, value in enumerate(ceiling) if value >= 0]
        if not valid:
            continue
        first, last = valid[0], valid[-1]
        previous = prepared[i - 1][2] if i > 0 else []
        following = prepared[i + 1][2] if i + 1 < len(prepared) else []
        if any(value >= 0 for value in previous):
            for k in range(first):
                ceiling[k] = ceiling[first]
        if any(value >= 0 for value in following):
            for k in range(last + 1, len(ceiling)):
                ceiling[k] = ceiling[last]
        # Meet the previous level's ceiling exactly, then ease back to this
        # level's own height over a short ramp: the corridor stays linked
        # instead of showing a step at the seam.
        if previous and previous[-1] >= 0 and ceiling[0] >= 0:
            delta = ceiling[0] - previous[-1]
            span = min(48, len(ceiling))
            for k in range(span):
                ceiling[k] = round(ceiling[k] - delta * (span - k) / span)
        for k, value in enumerate(ceiling):
            if value >= 0:
                ceiling[k] = max(HUD_ROWS,
                                 min(value, ground[k] - MIN_CEILING_GAP))


def main(argv):
    source = argv[0] if argv else "../work/reference/data/terrain.json"
    destination = argv[1] if len(argv) > 1 else "../work/game.dat"
    with open(source) as handle:
        data = json.load(handle)

    levels = [data[str(i)] for i in range(1, 10)]
    previous_end = None
    prepared = []
    # Levels 1-5 come from their profiles; 6-9 are built below by mirroring.
    for index, level in enumerate(levels[:5], 1):
        colour = int(level["colour_index"]) & 7
        raw_ground = [int(v) for v in level["edge1"]["heights"]]
        raw_ceiling = [int(v) for v in level.get("edge2", {}).get("heights", [])]
        # The manually joined strips overlap at the seam: level 2 starts with
        # eight columns of level 1's tail (ground 55-69 before the jump to
        # 135).  Remove them, or the level starts with crossed edges.
        trim = 8 if index == 2 else 0
        if trim:
            raw_ground = raw_ground[trim:]
            raw_ceiling = raw_ceiling[trim:] if raw_ceiling else raw_ceiling
        ground = clamp_slope(clean_edge(raw_ground))
        ceiling = clamp_slope(clean_ceiling(raw_ceiling))
        ground, ceiling = limit_level(ground, ceiling, index)

        # Make the levels one continuous world: shift each level vertically
        # so its first ground row continues the previous level's last one.
        # Without this the level 1 -> 2 seam jumps and the corridor is
        # discontinuous or too narrow.
        if previous_end is not None:
            delta = previous_end - ground[0]
            ground = [max(0, min(HEIGHT - 1, v + delta)) for v in ground]
            if ceiling:
                ceiling = [
                    (max(HUD_ROWS, min(g - MIN_CEILING_GAP, v + delta))
                     if v >= 0 else -1)
                    for v, g in zip(ceiling, ground)
                ]
        ground, ceiling = make_flyable(ground, ceiling)
        previous_end = ground[-1]
        prepared.append([colour, ground, ceiling, level.get("objects", []),
                         int(level.get("start_column", 0))])

    # The machine builds levels 6-9 at start-up: $A4A6 copies a source stream
    # backwards flipping bit 7 of each command (a horizontal mirror), and
    # $A4D8 copies the object tables with `column' = $0590 - column` (+1 for
    # the rocket types).  Level 6 mirrors 4, 7 mirrors 3, 8 mirrors 2 and 9
    # mirrors 1; the scroll still runs right to left.
    MIRROR_BASE = 0x0590
    MIRROR_PAIRS = {6: 4, 7: 3, 8: 2, 9: 1}
    for index in (6, 7, 8, 9):
        source = MIRROR_PAIRS[index]
        colour, ground, ceiling, objects, _start = prepared[source - 1]
        n = len(ground)
        ground_m = [ground[n - 1 - i] for i in range(n)]
        ceiling_m = ([ceiling[n - 1 - i] for i in range(n)]
                     if ceiling else [])
        # A pure mirror is not flyable: a descent the ship could follow
        # becomes a climb it cannot (the reachable window closes on levels 6
        # and 8), so the mirrored edges get the same rate limit as the rest.
        # The limit comes after the alignment, which can push the floor back
        # up under the HUD and close the corridor.
        if previous_end is not None:
            delta = previous_end - ground_m[0]
            # A negative shift moves the corridor up; never push the ceiling
            # under the top margin, or the clamp would squeeze the corridor
            # and break the mirror.  A small vertical step at the seam is
            # preferable to a deformed level.
            if ceiling_m and delta < 0:
                lowest = min(v for v in ceiling_m if v >= 0)
                if lowest + delta < HUD_ROWS:
                    delta = HUD_ROWS - lowest
            ground_m = [max(0, min(HEIGHT - 1, v + delta)) for v in ground_m]
            if ceiling_m:
                ceiling_m = [
                    (max(HUD_ROWS, min(g - MIN_CEILING_GAP, v + delta))
                     if v >= 0 else -1)
                    for v, g in zip(ceiling_m, ground_m)
                ]
        previous_end = ground_m[-1]
        objects_m = [
            (kind, variant,
             (MIRROR_BASE - column + (1 if kind in (2, 4) else 0)) & 0xFFFF)
            for kind, variant, column in objects
        ]
        start_m = int(levels[index - 1].get("start_column", 0))
        prepared.append([colour, ground_m, ceiling_m, objects_m, start_m])

    join_edges(prepared)
    join_ceilings(prepared)

    out = bytearray(MAGIC)
    out += struct.pack("<II", VERSION, len(levels))
    for index, (colour, ground, ceiling, objects, start_column) in enumerate(
            prepared, 1):
        width, height, pixels = profile_terrain(ground, ceiling, colour)
        out += struct.pack("<BHHH", colour, width, height,
                           start_column & 0xFFFF)
        # The collision edges travel with the pack.  Deriving them from the
        # strip's topmost/bottommost pixel confused a vertical terrain jump
        # with a ceiling, which is exactly the invisible "spike" that killed.
        out += struct.pack("<H", len(ground))
        out += struct.pack("<%dh" % len(ground), *ground)
        out += struct.pack("<H", len(ceiling))
        if ceiling:
            out += struct.pack("<%dh" % len(ceiling), *ceiling)
        out += pixels
        out += struct.pack("<I", len(objects))
        for kind, variant, column in objects:
            out += struct.pack("<BBH", kind, variant, column)
        print(f"  level {index}: {width}x{height}, {len(objects)} objects, "
              f"ceiling {sum(1 for v in ceiling if v >= 0)}/{len(ceiling)}")

    with open(destination, "wb") as handle:
        handle.write(out)
    print(f"{destination}: {len(out)} bytes, {len(levels)} levels")


if __name__ == "__main__":
    main(sys.argv[1:])
