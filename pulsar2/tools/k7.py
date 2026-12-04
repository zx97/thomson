#!/usr/bin/env python3
"""Thomson TO7 cassette (.k7) reader.

The .k7 container stores the *demodulated* tape byte stream.  Each logical
block is:

    leader bytes ...            0x01 (or 0x80) filler written by the dumper
    sync                        0x3C
    [optional second sync]      0x5A (some dumpers)
    block type                  0x00 namefile / 0x01 data / 0xFF end of file
    block length                0..255, number of data bytes
    data                        <length> bytes
    checksum                    (type + length + sum(data)) & 0xFF

A file on tape is: namefile block, then one or more data blocks, then an
end-of-file block.  Many tapes carry several files back to back.

Usage:
    ./k7.py list  <image.k7>
    ./k7.py extract <image.k7> <outdir>
"""

import os
import sys

SYNC = 0x3C
SYNC2 = 0x5A
TYPE_NAME = 0x00
TYPE_DATA = 0x01
TYPE_EOF = 0xFF


class Block:
    __slots__ = ("offset", "kind", "length", "data", "checksum", "ok")

    def __init__(self, offset, kind, length, data, checksum):
        self.offset = offset
        self.kind = kind
        self.length = length
        self.data = data
        self.checksum = checksum
        self.ok = (kind + length + sum(data)) & 0xFF == checksum

    def __repr__(self):
        return f"<Block @{self.offset:#06x} type={self.kind:#04x} len={self.length}>"


def walk(buf):
    """Walk every block of the image, tolerating both sync variants."""
    pos = 0
    while pos < len(buf):
        i = buf.find(bytes([SYNC]), pos)
        if i < 0:
            return
        j = i + 1
        if j < len(buf) and buf[j] == SYNC2:
            j += 1
        if j + 1 >= len(buf):
            return
        kind = buf[j]
        length = buf[j + 1]
        start = j + 2
        end = start + length
        if end >= len(buf):
            pos = i + 1
            continue
        # Reject false syncs: the checksum must match and the block type must
        # be one of the three documented values.
        blk = Block(i, kind, length, buf[start:end], buf[end])
        if blk.ok and kind in (TYPE_NAME, TYPE_DATA, TYPE_EOF):
            yield blk
            pos = end + 1
        else:
            pos = i + 1


class TapeFile:
    def __init__(self, header):
        self.header = header
        self.name = header.data[0:8].decode("ascii", "replace").rstrip()
        self.ext = header.data[8:11].decode("ascii", "replace").rstrip()
        self.kind = header.data[11]
        self.extra = header.data[12:20]
        self.blocks = []

    @property
    def content(self):
        return b"".join(b.data for b in self.blocks)

    def __repr__(self):
        return (f"<TapeFile {self.name}.{self.ext} type={self.kind:#04x} "
                f"size={len(self.content)} blocks={len(self.blocks)}>")


def files(buf):
    """Group blocks into files (namefile -> data* -> end of file)."""
    cur = None
    out = []
    for blk in walk(buf):
        if blk.kind == TYPE_NAME:
            cur = TapeFile(blk)
            out.append(cur)
        elif blk.kind == TYPE_DATA and cur is not None:
            cur.blocks.append(blk)
        elif blk.kind == TYPE_EOF:
            cur = None
    return out


def main(argv):
    if len(argv) < 2:
        print(__doc__)
        return 1
    cmd = argv[0]
    buf = open(argv[1], "rb").read()
    if cmd == "list":
        for f in files(buf):
            print(f"{f.name:<8}.{f.ext:<3} type={f.kind:#04x} "
                  f"size={len(f.content):5d} blocks={len(f.blocks):3d} "
                  f"extra={f.extra.hex(' ')}")
        return 0
    if cmd == "extract":
        outdir = argv[2]
        os.makedirs(outdir, exist_ok=True)
        for f in files(buf):
            path = os.path.join(outdir, f"{f.name}.{f.ext.lower()}")
            with open(path, "wb") as fh:
                fh.write(f.content)
            print(f"{path}  {len(f.content)} bytes")
        return 0
    print(f"unknown command: {cmd}")
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
