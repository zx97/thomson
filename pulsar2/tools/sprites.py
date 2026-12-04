#!/usr/bin/env python3
"""Extract the sprite shapes from the game binary.

The sprite routine at $A255 consumes a small stream:

    $80|n, colour      set the pen colour (0x80 marks the command)
    width, height      a bitmap of `width` bytes by `height` rows
    ...                width*height bytes, most significant bit leftmost
    $00                end of sprite

Each sprite is a sequence of such blocks, so one sprite can mix colours
(the rocket is a white nose, a green body and a white base).

The addresses below are the ones the code loads into X before calling the
sprite routine; they were found by scanning $A800-$AE00 for well-formed streams and
keeping only those also referenced as a 16-bit constant.  The names are
provisional and come from looking at the shapes.

The port decodes the same shapes at run time (src/data/sprites.cpp); this
tool is the independent decoder tools/check_sprites.py compares it against,
and its sheet is written under work/ because the shapes are original data.
"""

import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import png                                   # noqa: E402
from analyze import load                     # noqa: E402

BINARY = "../work/extract/PULSAR.bin"

# address -> provisional name, guessed from the rendered shape
NAMES = {
    0xA838: "oil_drum",       # magenta drum with "OIL" in black, blue base
    0xA869: "radar_1",     # green dish on a yellow base: a radar
    0xA896: "radar_2",
    0xA898: "radar_3",
    0xA8C3: "radar_4",
    0xA8F0: "radar_5",
    0xA91D: "rocket_1",       # nose + body + base, three blocks
    0xA93A: "rocket_2",
    0xA957: "rocket_3",
    0xA974: "rocket_4",
    0xA991: "tower_1",        # blue lattice derrick, facing left
    0xA9B6: "tower_2",        # the same, facing right
    0xA9DB: "star",
    0xAA25: "explosion_white",
    0xAA4A: "pumpjack_1",     # oil well beam, down  (video: level 1)
    0xAA77: "pumpjack_2",     # oil well beam, up
    0xAAA4: "ship",           # 24x16, yellow, the player
    0xAAD9: "object_ship",    # 8x8 yellow: a level object drawn from the list at $BE27
    0xAB03: "end_mark",       # 8x4: the tick at each end of the menu's line
    0xAB0C: "cursor",         # 8x6: the difficulty cursor
    0xABF2: "shot",           # 24x1 white dash, drawn by the fire routine at $C884
    0xAAE6: "misc_wide",
    0xAB1B: "explosion_small",
    0xAB28: "explosion_red",
    0xABDD: "bomb",           # two blocks
    0xABFA: "frame",
    0xAEC2: "block_green",    # 8x8 solid green: debris
    0xAECF: "tri_up",
    0xAEDC: "tri_down",
    0xAEE9: "diag",
    0xAEF6: "block_blue",
}


def parse_sprite(code, base, address, limit=400):
    """Return (blocks, bytes_used); raise ValueError on a malformed stream."""
    blocks = []
    offset = 0

    def byte_at(index):
        position = address + index - base
        if position < 0 or position >= len(code):
            raise ValueError("read past the end of the image")
        return code[position]

    while offset < limit:
        control = byte_at(offset)
        offset += 1
        if control == 0:
            return blocks, offset
        if control & 0x80:
            blocks.append({"kind": "pen", "colour": byte_at(offset)})
            offset += 1
            continue
        width = control
        if width > 39:
            raise ValueError(f"width {width} too large")
        height = byte_at(offset)
        offset += 1
        if height > 64:
            raise ValueError(f"height {height} too large")
        rows = []
        for _ in range(height):
            rows.append([byte_at(offset + i) for i in range(width)])
            offset += width
        blocks.append({"kind": "bitmap", "width": width,
                       "height": height, "rows": rows})
    raise ValueError("no end marker")


def sprite_size(blocks):
    width = 0
    height = 0
    for block in blocks:
        if block["kind"] == "bitmap":
            width = max(width, block["width"] * 8)
            height += block["height"]
    return width, height


def render(blocks, pen=0):
    """Flatten a sprite into rows of palette indices (0 = transparent).

    The sprite routine writes the whole pen byte to the colour plane: form in bits
    5-3 and background in bits 2-0.  The oil drum body is pen $C4, i.e. a
    black form on a blue background; keeping only the form made the blue
    body disappear and left the magenta top floating.
    """
    width, height = sprite_size(blocks)
    pixels = [[0] * width for _ in range(height)]
    current = pen
    row = 0
    for block in blocks:
        if block["kind"] == "pen":
            current = block["colour"]
            continue
        form = (current >> 3) & 7
        background = current & 7
        for bits_row in block["rows"]:
            for index, bits in enumerate(bits_row):
                for bit in range(8):
                    x = index * 8 + bit
                    if x < width:
                        pixels[row][x] = form if bits & (0x80 >> bit) else background
            row += 1
    return pixels


CPP_NAMES = {
    "ship": "Ship",
    "shot": "Shot",
    "object_ship": "ObjectShip",
    "bomb": "Bomb",
    "rocket_1": "Rocket1",
    "rocket_2": "Rocket2",
    "rocket_3": "Rocket3",
    "rocket_4": "Rocket4",
    "radar_1": "Radar1",
    "radar_2": "Radar2",
    "radar_3": "Radar3",
    "radar_4": "Radar4",
    "radar_5": "Radar5",
    "pumpjack_1": "Pumpjack1",
    "pumpjack_2": "Pumpjack2",
    "tower_1": "Tower1",
    "tower_2": "Tower2",
    "explosion_white": "ExplosionWhite",
    "explosion_red": "ExplosionRed",
    "explosion_small": "ExplosionSmall",
    "star": "Star",
    "frame": "Frame",
    "block_green": "BlockGreen",
    "tri_up": "TriUp",
    "tri_down": "TriDown",
    "diag": "Diag",
    "block_blue": "BlockBlue",
    "oil_drum": "OilDrum",
    "misc_wide": "MiscWide",
}


def write_cpp(sprites, header_path, source_path):
    """Emit the shapes as char art, the format gfx::draw_art consumes."""
    guard = "PULSAR_ASSETS_SPRITES_H"
    header = [
        "// Generated by tools/sprites.py from the game binary. Do not edit.",
        f"#ifndef {guard}",
        f"#define {guard}",
        "",
        "#include <cstddef>",
        "",
        "namespace pulsar::assets {",
        "",
        "// One sprite: rows of chars, '0'-'7' = palette index, anything else is",
        "// transparent.  These are the original shapes from $A838-$ABFA, decoded",
        "// from the stream the sprite routine at $A255 consumes.",
        "struct SpriteArt {",
        "    const char* const* rows;",
        "    int width;",
        "    int height;",
        "};",
        "",
    ]
    for sprite in sprites:
        cpp = CPP_NAMES.get(sprite["name"])
        if cpp is None:
            continue
        header.append(f"extern const SpriteArt kSprite{cpp};")
    header += ["", "}  // namespace pulsar::assets", "", f"#endif  // {guard}", ""]

    source = [
        "// Generated by tools/sprites.py from the game binary. Do not edit.",
        "",
        '#include "assets/sprites.h"',
        "",
        "namespace pulsar::assets {",
        "namespace {",
        "",
    ]
    for sprite in sprites:
        cpp = CPP_NAMES.get(sprite["name"])
        if cpp is None:
            continue
        pixels = render(sprite["blocks"])
        source.append(f"// ${sprite['address']:04X}  {sprite['width']}x{sprite['height']}")
        source.append(f"const char* const rows{cpp}[] = {{")
        for line in pixels:
            text = "".join(str(value) if value else "." for value in line)
            source.append(f'    "{text}",')
        source.append("};")
        source.append("")
    source += ["}  // namespace", ""]
    for sprite in sprites:
        cpp = CPP_NAMES.get(sprite["name"])
        if cpp is None:
            continue
        source.append(f"const SpriteArt kSprite{cpp} = "
                      f"{{rows{cpp}, {sprite['width']}, {sprite['height']}}};")
    source += ["", "}  // namespace pulsar::assets", ""]

    os.makedirs(os.path.dirname(header_path), exist_ok=True)
    open(header_path, "w").write("\n".join(header))
    open(source_path, "w").write("\n".join(source))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", default=BINARY)
    parser.add_argument("--json", default="../work/data/sprites.json")
    parser.add_argument("--png", default="../work/sprites-sheet.png")
    parser.add_argument("--scale", type=int, default=4)
    parser.add_argument("--header", default="../work/sprites/sprites.h")
    parser.add_argument("--cpp", default="../work/sprites/sprites.cpp")
    args = parser.parse_args()

    code, base = load(args.binary)
    sprites = []
    for address, name in sorted(NAMES.items()):
        try:
            blocks, used = parse_sprite(code, base, address)
        except ValueError as error:
            print(f"${address:04X} {name}: {error}")
            continue
        width, height = sprite_size(blocks)
        sprites.append({"name": name, "address": address, "bytes": used,
                        "width": width, "height": height, "blocks": blocks})

    os.makedirs(os.path.dirname(args.json), exist_ok=True)
    with open(args.json, "w") as handle:
        json.dump(sprites, handle, indent=1)

    # Lay them out on a black sheet, eight per row.
    scale = args.scale
    columns = 8
    gap = 2
    # Sprites larger than 24x24 are almost certainly a misparse (the stream
    # ran into the next object): keep them in the JSON, leave them off the
    # sheet so the layout stays readable.
    placeable = [s for s in sprites if s["width"] <= 24 and s["height"] <= 24]
    cell_w = max(s["width"] for s in placeable) + gap
    cell_h = max(s["height"] for s in placeable) + gap
    rows = (len(placeable) + columns - 1) // columns
    width = cell_w * columns
    height = cell_h * rows
    sheet = bytearray(width * height)
    for index, sprite in enumerate(placeable):
        cx = (index % columns) * cell_w
        cy = (index // columns) * cell_h
        pixels = render(sprite["blocks"])
        for y, line in enumerate(pixels):
            for x, value in enumerate(line):
                if value:
                    sheet[(cy + y) * width + cx + x] = value
    if scale > 1:
        big = bytearray(width * scale * height * scale)
        for y in range(height * scale):
            for x in range(width * scale):
                big[y * width * scale + x] = sheet[(y // scale) * width + x // scale]
        sheet = big
        width *= scale
        height *= scale
    os.makedirs(os.path.dirname(args.png), exist_ok=True)
    png.write_indexed(args.png, width, height, sheet, scale=1)

    write_cpp(sprites, args.header, args.cpp)
    print(f"C++ -> {args.header}, {args.cpp}")
    print(f"{len(sprites)} sprites -> {args.json}")
    print(f"sheet -> {args.png} ({width}x{height})")
    for sprite in sprites:
        print(f"  {sprite['name']:16s} ${sprite['address']:04X} "
              f"{sprite['width']:2d}x{sprite['height']:2d} "
              f"{sprite['bytes']:3d} bytes, {len(sprite['blocks'])} block(s)")


if __name__ == "__main__":
    main()
