#!/usr/bin/env python3
"""Dump every identified data structure of a Thomson binary to files.

The point is to stop re-running the 6809 harness to look at bytes: everything
lands in `work/data/` as plain binary plus a JSON manifest that says what each
blob is, where it came from and how sure we are.

    python3 extract_data.py ../work/extract/PULSAR.bin
"""

import json
import os
import sys

from analyze import load

# (name, start, end, confidence, note)
REGIONS = [
    ("strings.menu",       0xAC66, 0xAD9D, "high", "menu/status strings"),
    ("strings.bonus",      0xAD7F, 0xAD8D, "high", "'Demonstration'"),
    ("table.sine64",       0xAC1F, 0xAC5F, "high", "64 signed slopes, sine table"),
    ("table.rowscale_a",   0xAC5F, 0xAC62, "medium", "height code -> row count (a)"),
    ("table.rowscale_b",   0xAC62, 0xAC66, "medium", "height code -> row count (b)"),
    ("table.level",        0xBC6D, 0xBC89, "high", "10 x {stream ptr, param}"),
    ("table.sprites",      0xBB99, 0xBBE9, "medium", "4-byte sprite entries"),
    ("blob.shapes_rle",    0xADCC, 0xAF03, "high", "terrain/title shapes, RLE"),
    ("blob.colours",       0xAF03, 0xB409, "high", "colour plane bytes"),
    ("blob.stream2",       0xB462, 0xB764, "medium", "second stream (ceiling?)"),
    ("stream.end",         0xB08B, 0xB08C, "high", "stream end marker"),
    ("table.islands",      0xBC6D, 0xBC89, "high", "level table"),
    ("blob.c9e3",          0xC9E3, 0xCA2C, "low", "pointed to by the renderer"),
    ("table.ca2c",         0xCA4C, 0xCAED, "low", "unclassified tables"),
]


def b(code, base, addr):
    return code[addr - base]


def parse_level_table(code, base):
    levels = []
    for i in range(10):
        a = 0xBC6D + 3 * i
        ptr = (b(code, base, a) << 8) | b(code, base, a + 1)
        levels.append({"level": i + 1, "stream": ptr, "param": b(code, base, a + 2)})
    return levels


def main(argv):
    path = argv[0] if argv else "../work/extract/PULSAR.bin"
    out = argv[1] if len(argv) > 1 else "../work/data"
    code, base = load(path)
    end = base + len(code)
    os.makedirs(out, exist_ok=True)

    manifest = {"source": path, "load_address": base, "size": len(code),
                "regions": [], "levels": []}

    for name, start, stop, confidence, note in REGIONS:
        if start < base or stop > end or stop <= start:
            print(f"skip {name}: out of range")
            continue
        blob = code[start - base:stop - base]
        target = os.path.join(out, name + ".bin")
        with open(target, "wb") as fh:
            fh.write(blob)
        manifest["regions"].append({
            "name": name, "start": start, "end": stop, "size": len(blob),
            "confidence": confidence, "note": note, "file": target,
        })
        print(f"{name:22s} ${start:04X}-${stop - 1:04X} {len(blob):5d}  {note}")

    # level streams: from each table pointer to the next one
    levels = parse_level_table(code, base)
    manifest["levels"] = levels
    print("\nlevel table:")
    # Streams live between their own start and the next one; the last one in
    # the image stops where the next packed blob begins.
    limit = 0xB462
    starts = [lvl["stream"] for lvl in levels if base <= lvl["stream"] < end]
    for index, lvl in enumerate(levels):
        ptr = lvl["stream"]
        if ptr < base or ptr >= end:
            print(f"  level {lvl['level']:2d}: ${ptr:04X} outside the image")
            continue
        # The end of a stream is the next level's start, or the marker.
        candidates = [s for s in starts if s > ptr] + [limit]
        stop = min(candidates)
        if stop <= ptr:
            continue
        blob = code[ptr - base:stop - base]
        target = os.path.join(out, f"level{lvl['level']:02d}.bin")
        with open(target, "wb") as fh:
            fh.write(blob)
        lvl["size"] = len(blob)
        lvl["file"] = target
        print(f"  level {lvl['level']:2d}: ${ptr:04X} ${stop:04X} "
              f"{len(blob):4d} bytes  param={lvl['param']:#04x}")

    with open(os.path.join(out, "manifest.json"), "w") as fh:
        json.dump(manifest, fh, indent=2)
    print(f"\nmanifest -> {os.path.join(out, 'manifest.json')}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
