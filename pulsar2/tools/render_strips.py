#!/usr/bin/env python3
"""Draw one strip per level from the data pack, exactly as the engine does.

The pack stores the profiles (version 4) and the engine rasterises them at
load; this tool repeats that rule in Python so a strip shows what the game
draws, without running it.  Version 3 packs, which carry the bitmap, are
also understood.

    python3 render_strips.py --out /dev/shm/opencode-verif/strips
"""

import argparse
import os
import struct

from PIL import Image, ImageDraw

MAGIC = b"PULSAR2D"
HEIGHT = 200
# Palette of the machine, index order (src/gfx/palette.h).
PALETTE = [
    (0, 0, 0), (255, 0, 0), (0, 255, 0), (255, 255, 0),
    (0, 0, 255), (255, 0, 255), (0, 255, 255), (255, 255, 255),
]
CLOSE_END = 0x01

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read_pack(path):
    data = open(path, "rb").read()
    magic, version, count = struct.unpack_from("<8sII", data, 0)
    if magic != MAGIC:
        raise SystemExit(f"{path}: bad magic")
    offset = 16
    levels = []
    for _ in range(count):
        colour, width, height, start = struct.unpack_from("<BHHH", data, offset)
        offset += 7
        flags = 0
        if version >= 4:
            flags, = struct.unpack_from("<B", data, offset)
            offset += 1
        ground_count, = struct.unpack_from("<H", data, offset)
        offset += 2
        ground = list(struct.unpack_from(f"<{ground_count}h", data, offset))
        offset += 2 * ground_count
        ceiling_count, = struct.unpack_from("<H", data, offset)
        offset += 2
        ceiling = list(struct.unpack_from(f"<{ceiling_count}h", data, offset))
        offset += 2 * ceiling_count
        terrain = None
        if version < 4:
            terrain = data[offset:offset + width * height]
            offset += width * height
        object_count, = struct.unpack_from("<I", data, offset)
        offset += 4 + 4 * object_count
        levels.append({
            "colour": colour, "width": width, "height": height,
            "start": start, "flags": flags, "ground": ground,
            "ceiling": ceiling, "terrain": terrain,
        })
    return version, levels


def plot(pixels, width, x, y, value):
    if 0 <= x < width and 0 <= y < HEIGHT:
        pixels[y * width + x] = value


def connect(pixels, width, x, frm, to, is_ceiling, colour):
    if frm < 0 or to < 0:
        if to >= 0:
            plot(pixels, width, x, to, colour)
        return
    if is_ceiling:
        if to > frm + 1 and x > 0:
            for y in range(frm, to + 1):
                plot(pixels, width, x - 1, y, colour)
        elif to < frm - 1:
            for y in range(to, frm + 1):
                plot(pixels, width, x, y, colour)
    else:
        if to > frm + 1:
            for y in range(frm, to + 1):
                plot(pixels, width, x, y, colour)
        elif to < frm - 1 and x > 0:
            for y in range(to, frm + 1):
                plot(pixels, width, x - 1, y, colour)
    plot(pixels, width, x, to, colour)


def rasterise(level):
    width = level["width"]
    if level["terrain"] is not None:
        return width, level["terrain"]
    pixels = bytearray(width * HEIGHT)
    colour = level["colour"]
    previous = level["ground"][0]
    for x in range(width):
        connect(pixels, width, x, previous, level["ground"][x], False, colour)
        previous = level["ground"][x]
    if level["ceiling"]:
        previous = level["ceiling"][0]
        for x in range(width):
            value = level["ceiling"][x]
            if value < 0 or previous < 0:
                previous = value
                continue
            connect(pixels, width, x, previous, value, True, colour)
            previous = value
    if level["flags"] & CLOSE_END:
        last = width - 1
        while last > 0 and (level["ground"][last] < 0 or
                            level["ceiling"][last] < 0):
            last -= 1
        for y in range(level["ceiling"][last], level["ground"][last] + 1):
            plot(pixels, width, last, y, colour)
    return width, bytes(pixels)


def strip_image(level):
    width, pixels = rasterise(level)
    image = Image.new("RGB", (width, HEIGHT), (0, 0, 0))
    draw = ImageDraw.Draw(image)
    for x in range(width):
        column = x
        for y in range(HEIGHT):
            value = pixels[y * width + column]
            if value:
                image.putpixel((x, y), PALETTE[value & 7])
    return image


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pack", default=os.path.join(
        ROOT, "work/game.dat"))
    parser.add_argument("--out", default="/dev/shm/opencode-verif/strips")
    args = parser.parse_args()

    version, levels = read_pack(args.pack)
    os.makedirs(args.out, exist_ok=True)
    strips = []
    for index, level in enumerate(levels, start=1):
        image = strip_image(level)
        path = os.path.join(args.out, f"niveau_{index}.png")
        image.save(path)
        strips.append((index, image))
        print(f"niveau {index}: {image.width} px -> {path}")

    width = 1400
    scale = width / 3400.0
    rows = [(i, im.resize((width, int(HEIGHT * scale)), Image.LANCZOS))
            for i, im in strips]
    row_h = rows[0][1].height
    canvas = Image.new("RGB", (width + 170, len(rows) * (row_h + 18) + 30),
                       (18, 18, 18))
    draw = ImageDraw.Draw(canvas)
    draw.text((8, 8), f"Pulsar II - pack v{version} - terrains lus dans le pack",
              fill=(255, 255, 0))
    y = 30
    for index, small in rows:
        canvas.paste(small, (170, y))
        draw.text((8, y + 4), f"niv {index}", fill=(255, 255, 0))
        draw.text((8, y + 18), f"{strips[index - 1][1].width} px",
                  fill=(180, 180, 180))
        y += row_h + 18
    canvas.save(os.path.join(args.out, "planche.png"))
    print(f"planche -> {os.path.join(args.out, 'planche.png')}")


if __name__ == "__main__":
    main()
