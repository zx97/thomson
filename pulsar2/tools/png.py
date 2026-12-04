#!/usr/bin/env python3
"""Minimal PNG writer for indexed images (no third-party dependency)."""

import struct
import zlib

# Thomson TO7 palette, gamma 2.8, as used by the C++ port.
PALETTE_4BIT = [
    (0x0, 0x0, 0x0), (0xF, 0x0, 0x0), (0x0, 0xF, 0x0), (0xF, 0xF, 0x0),
    (0x0, 0x0, 0xF), (0xF, 0x0, 0xF), (0x0, 0xF, 0xF), (0xF, 0xF, 0xF),
]


def _channel(v):
    return int(round(255.0 * (v / 15.0) ** (1.0 / 2.8)))


RGB = [(_channel(r), _channel(g), _channel(b)) for r, g, b in PALETTE_4BIT]


def write_indexed(path, width, height, pixels, palette=RGB, scale=1):
    """Write an 8-bit indexed image as RGB PNG, optionally nearest-scaled."""
    rows = []
    for y in range(height):
        row = bytearray([0])  # filter type 0
        for x in range(width):
            rgb = palette[pixels[y * width + x] & 7]
            row += bytes(rgb) * scale
        for _ in range(scale):
            rows.append(bytes(row))
    raw = b"".join(rows)
    w = width * scale
    h = height * scale

    def chunk(tag, data):
        body = tag + data
        return (struct.pack(">I", len(data)) + body +
                struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF))

    png = (b"\x89PNG\r\n\x1a\n" +
           chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(raw, 9)) +
           chunk(b"IEND", b""))
    with open(path, "wb") as fh:
        fh.write(png)


def write_mono(path, width, height, bits, scale=1):
    """Write a 1-bit-per-pixel image (0 = black, 1 = white)."""
    pal = [(0, 0, 0)] + [(255, 255, 255)] * 7
    write_indexed(path, width, height, bits, pal, scale)


def write_rgba_grid(path, width, height, colors, scale=1):
    """Write an image where each pixel is already an (r,g,b) tuple."""
    rows = []
    for y in range(height):
        row = bytearray([0])
        for x in range(width):
            row += bytes(colors[y * width + x]) * scale
        for _ in range(scale):
            rows.append(bytes(row))
    raw = b"".join(rows)
    w, h = width * scale, height * scale

    def chunk(tag, data):
        body = tag + data
        return (struct.pack(">I", len(data)) + body +
                struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF))

    png = (b"\x89PNG\r\n\x1a\n" +
           chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
           chunk(b"IDAT", zlib.compress(raw, 9)) +
           chunk(b"IEND", b""))
    with open(path, "wb") as fh:
        fh.write(png)


def read_rgb(path):
    """Read an 8-bit RGB PNG back into (width, height, rows of (r,g,b))."""
    import struct
    import zlib as _zlib
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "not a PNG"
    i = 8
    width = height = None
    idat = b""
    while i < len(data):
        length = struct.unpack(">I", data[i:i + 4])[0]
        tag = data[i + 4:i + 8]
        chunk = data[i + 8:i + 8 + length]
        i += 12 + length
        if tag == b"IHDR":
            width = struct.unpack(">I", chunk[0:4])[0]
            height = struct.unpack(">I", chunk[4:8])[0]
            assert chunk[8] == 8 and chunk[9] == 2, "expect 8-bit RGB"
        elif tag == b"IDAT":
            idat += chunk
    raw = _zlib.decompress(idat)
    stride = width * 3 + 1
    rows = []
    for y in range(height):
        line = raw[y * stride:(y + 1) * stride]
        assert line[0] == 0, "only filter 0 supported"
        rows.append([tuple(line[1 + x * 3:4 + x * 3]) for x in range(width)])
    return width, height, rows
