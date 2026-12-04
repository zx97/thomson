#!/usr/bin/env python3
"""Rebuild the data pack from the machine capture.

The per-column rows come from `machine_terrain.py --sequence` (the renderer
run under the harness).  Each column is eight pixels wide and the machine
joins two consecutive columns with either a 45-degree diagonal (a step of at
most eight rows) or a flat run followed by a vertical wall — the rule decoded
in `$BF5C`.  The expansion below reproduces that.

Levels 6-9 are not captured: the machine builds them at start-up by mirroring
levels 4-1, so they are generated here the same way.

Objects keep their tables, but their pixel positions are rescaled to the new
level width (the capture gives a different number of columns than the old
profiles).

    python3 pack_from_capture.py
"""

import json
import os
import struct
import sys

from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from export_game_data import profile_terrain   # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
CAPTURE = os.path.join(ROOT, "work", "data", "machine_sequence.json")
EDITED = os.path.join(ROOT, "work", "strips_edited")
PALETTE = {5: (255, 0, 255), 7: (255, 255, 255), 2: (0, 255, 0),
           6: (0, 255, 255), 1: (255, 0, 0), 4: (0, 0, 255), 3: (255, 255, 0)}
PACK = os.path.join(ROOT, "assets", "pulsar2", "data", "game.dat")
BACKUP = os.path.join(ROOT, "work", "data", "game_backup.dat")

MAGIC = b"PULSAR2D"
VERSION = 3
HEIGHT = 200
HUD_ROWS = 16
SPRITE_WIDTH = {0: 16, 1: 16, 2: 8, 3: 16, 4: 8, 5: 24, 6: 16, 7: 16}
# Level 1 opens with 640 px of ground on the bottom border.  The pack drops
# the first 320 px: the line is shorter but still there, and the mountain's
# foot stays on the first screen.
TRIM_START_PIXELS = {1: 320}


def edges_from_strip(path, colour_index):
    """Terrain edges read from a rendered strip.

    A column may hold two separate runs of the level colour: the ceiling and
    the ground.  One run means there is no ceiling there.
    """
    image = Image.open(path).convert("RGB")
    width, height = image.size
    pixels = image.load()
    target = PALETTE.get(colour_index, (255, 255, 255))
    ground = []
    ceiling = []
    for x in range(width):
        ys = [y for y in range(height) if pixels[x, y] == target]
        if not ys:
            ground.append(-1)
            ceiling.append(-1)
            continue
        runs = []
        start = prev = ys[0]
        for y in ys[1:]:
            if y > prev + 1:
                runs.append((start, prev))
                start = y
            prev = y
        runs.append((start, prev))
        if len(runs) >= 2:
            ceiling.append(runs[0][0])
            ground.append(runs[-1][1])
        elif runs[0][1] - runs[0][0] > 1:
            # A single thick run is the wall that closes the corridor (the
            # back of the flower's chamber): both edges end on it.
            ceiling.append(runs[0][0])
            ground.append(runs[0][1])
        else:
            ceiling.append(-1)
            ground.append(runs[0][1])
    return ground, ceiling


def read_pack(path):
    """Read the level descriptors and objects of the current pack."""
    data = open(path, "rb").read()
    offset = 16
    levels = []
    for _ in range(9):
        colour = data[offset]; offset += 1
        width, height, start = struct.unpack_from("<HHH", data, offset)
        offset += 6
        count = struct.unpack_from("<H", data, offset)[0]; offset += 2
        offset += 2 * count
        count = struct.unpack_from("<H", data, offset)[0]; offset += 2
        offset += 2 * count
        offset += width * height
        count = struct.unpack_from("<I", data, offset)[0]; offset += 4
        objects = []
        for _ in range(count):
            kind, variant, column = struct.unpack_from("<BBH", data, offset)
            offset += 4
            objects.append((kind, variant, column))
        levels.append({"colour": colour, "width": width, "start": start,
                       "objects": objects})
    return levels


def expand(rows):
    """One row per pixel: diagonal when the step is eight rows or less,
    flat run followed by a wall otherwise."""
    out = []
    n = len(rows)
    for column in range(n):
        y0 = rows[column]
        y1 = rows[column + 1] if column + 1 < n else y0
        if y0 < 0:
            out.extend([-1] * 8)
            continue
        if y1 < 0:
            out.extend([y0] * 8)
            continue
        # The step of a command is the edge move for the whole column, so the
        # eight pixels of that column are joined by a straight line: a step of
        # 24 rows gives a steep diagonal, a step of 4 a shallow one.
        step = y1 - y0
        for i in range(8):
            out.append(int(round(y0 + step * i / 8)))
    return out


def mirror(ground, ceiling):
    return (list(reversed(ground)),
            list(reversed(ceiling)) if ceiling else [])


def local_objects(objects, old_start, columns, trim=0):
    """Object columns are global game columns, in the same 8-pixel unit as the
    level columns.

    Subtracting the descriptor's start is enough: the old pack measured the
    levels from the video and was slightly shorter, but the unit never
    changed.  Rescaling by the width ratio moved every object by up to two
    dozen columns, off the terrain feature it was authored on.

    `trim` removes the leading columns dropped with the flat bottom; the
    objects that sat on that stretch go with it.
    """
    out = []
    last = max(0, columns - 1)
    for kind, variant, column in objects:
        local = column - old_start - trim
        if local < 0:
            continue
        out.append((kind, variant, min(local, last)))
    return out


def ground_offset(edited_ground, capture_ground):
    """Pixel shift of an edited strip relative to the machine capture.

    The hand-edited picture may be cropped on the left; the object columns
    still count from the capture's first column, so the shift has to come off
    them too.  The ground row is matched over the common width.
    """
    width = len(edited_ground)
    best = None
    for offset in range(0, max(1, len(capture_ground) - width + 1)):
        total = 0
        tested = 0
        for i in range(0, width):
            a = edited_ground[i]
            b = capture_ground[offset + i] if offset + i < len(capture_ground) else -1
            if a < 0 or b < 0:
                continue
            total += abs(a - b)
            tested += 1
        if tested < 200:
            continue
        mean = total / tested
        if best is None or mean < best[0]:
            best = (mean, offset)
    return best[1] if best else 0


def main(argv):
    capture = json.load(open(CAPTURE))
    # The object tables are read from the last known-good pack (the one saved
    # before the first capture build); reading the pack being rewritten would
    # feed a broken file back into itself.
    source = BACKUP if os.path.exists(BACKUP) else PACK
    levels = read_pack(source)
    if not os.path.exists(BACKUP):
        os.replace(PACK, BACKUP) if False else None
        open(BACKUP, "wb").write(open(PACK, "rb").read())

    prepared = []
    for level in range(1, 6):
        edited = os.path.join(EDITED, f"level_{level:02d}.png")
        pixels_override = None
        trim_columns = 0
        if os.path.exists(edited):
            colour_index = levels[level - 1]["colour"] & 7
            ground, ceiling = edges_from_strip(edited, colour_index)
            # The edited picture may be cropped: find where it sits in the
            # capture and take that shift off the object columns.
            capture_ground = expand(capture[str(level)]["ground"])
            offset = ground_offset(ground, capture_ground)
            trim_columns = int(round(offset / 8))
            # The edited picture is the truth, walls included: use its pixels
            # instead of re-rasterising the edges.
            picture = Image.open(edited).convert("RGB")
            target = PALETTE.get(colour_index, (255, 255, 255))
            pw, ph = picture.size
            image_data = picture.load()
            pixels_override = bytearray(pw * HEIGHT)
            for y in range(min(ph, HEIGHT)):
                for x in range(pw):
                    if image_data[x, y] == target:
                        pixels_override[y * pw + x] = colour_index
            print(f"niveau {level}: tracé relu depuis {os.path.basename(edited)} "
                  f"({pw} px, décalage {offset} px = {trim_columns} colonnes, "
                  f"{sum(1 for v in pixels_override if v)} pixels)")
        else:
            data = capture[str(level)]
            trim_pixels = min(TRIM_START_PIXELS.get(level, 0),
                              len(data["ground"]) * 8)
            trim_columns = trim_pixels // 8
            ground = expand(data["ground"])[trim_pixels:]
            ceiling = expand(data["ceiling"])[trim_pixels:]
            if trim_pixels:
                print(f"niveau {level}: début raccourci de {trim_pixels} px "
                      f"({trim_columns} colonnes), la ligne de sol reste")
        old = levels[level - 1]
        objects = local_objects(old["objects"], old.get("start", 0),
                                len(ground) // 8, trim_columns)
        prepared.append({"colour": old["colour"], "ground": ground,
                         "ceiling": ceiling, "objects": objects,
                         "start": 0, "pixels": pixels_override})
        print(f"niveau {level}: {len(ground) // 8} colonnes = "
              f"{len(ground)} px, {len(objects)} objets")

    # 6-9 are mirrors of 4-1.  The mirror is applied to the level just built,
    # not to the object table of the old pack: that table already held the
    # machine's mirrored columns, so mirroring it again put the enemies back in
    # the source order on a mirrored terrain (empty stretches and dense
    # clusters).  The machine offsets the rocket types by one column.
    for level, source in ((6, 4), (7, 3), (8, 2), (9, 1)):
        base = prepared[source - 1]
        ground, ceiling = mirror(base["ground"], base["ceiling"])
        width = len(ground)
        columns = width // 8
        objects = [(kind, variant,
                    max(0, columns - 1 - column
                        + (1 if kind in (2, 4) else 0)))
                   for kind, variant, column in base["objects"]]
        old = levels[level - 1]
        # A mirror is rasterised from its own edges, never from an edited
        # strip: the override belongs to the source level only.
        prepared.append({"colour": old["colour"], "ground": ground,
                         "ceiling": ceiling, "objects": objects,
                         "start": 0, "pixels": None})
        print(f"niveau {level}: miroir du {source}, {width} px, "
              f"{len(objects)} objets")

    out = bytearray(MAGIC)
    out += struct.pack("<II", VERSION, 9)
    for entry in prepared:
        ground = entry["ground"]
        ceiling = entry["ceiling"]
        width = len(ground)
        colour = entry["colour"]
        width = len(ground)
        if entry.get("pixels") is not None:
            pixels = entry["pixels"]
        else:
            # Same rasteriser as the exporter: one pixel per column plus the
            # vertical fill between two columns, otherwise the edge is a
            # dotted line instead of a continuous wall.
            width, _, pixels = profile_terrain(ground, ceiling, colour)
        out += struct.pack("<BHHH", colour, width, HEIGHT, entry["start"])
        out += struct.pack("<H", len(ground))
        out += struct.pack("<%dh" % len(ground), *ground)
        out += struct.pack("<H", len(ceiling))
        if ceiling:
            out += struct.pack("<%dh" % len(ceiling), *ceiling)
        out += pixels
        out += struct.pack("<I", len(entry["objects"]))
        for kind, variant, column in entry["objects"]:
            out += struct.pack("<BBH", kind, variant, column)


    with open(PACK, "wb") as handle:
        handle.write(out)
    print(f"{PACK}: {len(out)} octets")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
