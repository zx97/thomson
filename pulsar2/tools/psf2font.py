#!/usr/bin/env python3
"""Convert a Linux console font (PSF1/PSF2) to a flat 8-bit glyph table.

The Thomson character generator holds one byte per glyph row, read backwards by
the game's text routine.  This tool only produces the flat table; the harness
lays it out in its fake ROM.

    python3 psf2font.py /usr/lib/kbd/consolefonts/iso01.08.gz out.bin
"""

import gzip
import sys


def load_psf(path):
    data = gzip.open(path, "rb").read() if path.endswith(".gz") else open(path, "rb").read()
    magic = data[:4]
    if magic == b"\x36\x04":                        # PSF1
        mode = data[2]
        charsize = data[3]
        count = 512 if mode & 0x01 else 256
        start = 4
        height = charsize
    elif magic == b"\x72\xb5\x4a\x86":              # PSF2
        header_size = int.from_bytes(data[8:12], "little")
        count = int.from_bytes(data[16:20], "little")
        charsize = int.from_bytes(data[20:24], "little")
        height = int.from_bytes(data[24:28], "little")
        start = header_size
    else:
        raise SystemExit(f"{path}: not a PSF font")
    glyphs = data[start:start + count * charsize]
    return glyphs, count, charsize, height


def main(argv):
    glyphs, count, charsize, height = load_psf(argv[0])
    out = bytearray()
    for code in range(256):
        base = (code % count) * charsize
        for row in range(8):
            out.append(glyphs[base + row] if row < height else 0x00)
    with open(argv[1], "wb") as fh:
        fh.write(out)
    print(f"{argv[0]}: {count} glyphs, {charsize} bytes/glyph, "
          f"height {height} -> {argv[1]} (256 x 8 bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
