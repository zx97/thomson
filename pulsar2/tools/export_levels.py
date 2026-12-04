#!/usr/bin/env python3
"""Export the level data as a self-contained, reusable package.

The streams are exported as whole *regions* rather than cut per level: the
descriptors only give a start address, and cutting at the next start would be a
guess (the streams of levels 1-5 live in one shared region).  So the package
holds the bytes and the addresses, and says exactly where each stream begins —
no information is lost, and nothing depends on my reading of the format.

    python3 export_levels.py ../work/extract/PULSAR.bin ../../work/reference/data
"""

import json
import os
import sys

from analyze import load
from render_level import TABLE, ENTRY, unpack

# Regions that hold the level streams, and the banks built at start-up.
REGION_STREAMS = (0xAF7B, 0xB462)      # streams of levels 1-5
REGION_B_SECOND = (0xB462, 0xB763)     # source of the $D601 bank
BANK_A_DST = 0xCD9B                    # built from REGION_STREAMS
BANK_B_DST = 0xD601                    # built from REGION_B_SECOND


def word(mem, addr):
    return (mem[addr] << 8) | mem[addr + 1]


def main(argv):
    path = argv[0] if argv else "../work/extract/PULSAR.bin"
    out = argv[1] if len(argv) > 1 else "../../work/reference/data"
    code, base = load(path)
    os.makedirs(out, exist_ok=True)

    # --- raw regions -----------------------------------------------------
    streams = code[REGION_STREAMS[0] - base:REGION_STREAMS[1] - base]
    second = code[REGION_B_SECOND[0] - base:REGION_B_SECOND[1] - base]
    with open(os.path.join(out, "leveldata.bin"), "wb") as fh:
        fh.write(streams)
    with open(os.path.join(out, "leveldata_b.bin"), "wb") as fh:
        fh.write(second)
    print(f"leveldata.bin   {len(streams):5d} bytes  "
          f"${REGION_STREAMS[0]:04X}-${REGION_STREAMS[1] - 1:04X}")
    print(f"leveldata_b.bin {len(second):5d} bytes  "
          f"${REGION_B_SECOND[0]:04X}-${REGION_B_SECOND[1] - 1:04X}")

    # --- the two banks the game builds in RAM ----------------------------
    bank_a = unpack(streams)
    bank_b = unpack(second)
    for name, blob, addr in (("bank_cd9b.bin", bank_a, BANK_A_DST),
                             ("bank_d601.bin", bank_b, BANK_B_DST)):
        with open(os.path.join(out, name), "wb") as fh:
            fh.write(blob)
        print(f"{name:15s} {len(blob):5d} bytes  ${addr:04X} (built at start-up)")

    # A memory image, so a stream address can be resolved to a file + offset.
    mem = bytearray(0x10000)
    mem[base:base + len(code)] = code
    mem[BANK_A_DST:BANK_A_DST + len(bank_a)] = bank_a
    mem[BANK_B_DST:BANK_B_DST + len(bank_b)] = bank_b

    def locate(addr):
        if REGION_STREAMS[0] <= addr < REGION_STREAMS[1]:
            return "leveldata.bin", addr - REGION_STREAMS[0]
        if REGION_B_SECOND[0] <= addr < REGION_B_SECOND[1]:
            return "leveldata_b.bin", addr - REGION_B_SECOND[0]
        if BANK_A_DST <= addr < BANK_A_DST + len(bank_a):
            return "bank_cd9b.bin", addr - BANK_A_DST
        if BANK_B_DST <= addr < BANK_B_DST + len(bank_b):
            return "bank_d601.bin", addr - BANK_B_DST
        return None, None

    # --- descriptors -----------------------------------------------------
    levels = []
    for index in range(9):
        a = TABLE + ENTRY * index
        entry = {
            "level": index + 1,
            "table_offset": a - TABLE,
            "streams": [],
            "objects": word(mem, a + 2),
            "ptr4": word(mem, a + 6),
            "vram1": word(mem, a + 8),
            "vram2": word(mem, a + 10),
            "timing": mem[a + 12],
            "colour_byte": mem[a + 13],
            "edge_colour": (mem[a + 13] >> 3) & 7,
        }
        for name, addr in (("edge1", word(mem, a)),
                           ("edge2", word(mem, a + 4))):
            if not addr:
                continue
            file, offset = locate(addr)
            entry["streams"].append({"edge": name, "address": addr,
                                     "file": file, "offset": offset})
        levels.append(entry)

    manifest = {
        "source": path,
        "game": "Pulsar II (Loriciels 1984)",
        "table": {"address": TABLE, "entry_size": ENTRY, "entries": 9},
        "screen": {"width": 320, "height": 200, "colours": 8,
                   "row_bytes": 40},
        "files": {
            "leveldata.bin": {"address": REGION_STREAMS[0],
                              "note": "streams of levels 1-5"},
            "leveldata_b.bin": {"address": REGION_B_SECOND[0],
                                "note": "source of the second bank"},
            "bank_cd9b.bin": {"address": BANK_A_DST,
                              "note": "built at start-up from leveldata.bin"},
            "bank_d601.bin": {"address": BANK_B_DST,
                              "note": "built at start-up from leveldata_b.bin"},
        },
        "stream_format": {
            "unit": "2 bytes per command",
            "byte0": "count: columns in this run (0 = end of stream)",
            "byte1": "bit7 1 = edge goes down, 0 = up; bit6 selects the "
                     "second row-scale table; bits5-0 index that table",
            "rowscale_a": {"address": 0xAC5F, "values": [0x00, 0x08, 0x04]},
            "rowscale_b": {"address": 0xAC62, "values": [0x01, 0x08, 0x10, 0x18]},
        },
        "divergence": {
            "vram1": "start address of the first edge ($4000 + y*40)",
            "vram2": "start address of the second edge (0 = single edge)",
            "levels_with_one_edge": [1, 2, 9],
        },
        "open_question": "The vertical step is (table*count)&0xFF rows, but "
                         "whether it is applied once per command or spread over "
                         "the run is not settled: the best model still differs "
                         "from a reference screenshot by 16.7 px on average.",
        "levels": levels,
    }
    with open(os.path.join(out, "levels.json"), "w") as fh:
        json.dump(manifest, fh, indent=2)

    print(f"\n{'lvl':>3} {'edge1':>9} {'edge2':>9} {'vram1':>7} {'vram2':>7} "
          f"{'col':>3}")
    for e in levels:
        s1 = next((s for s in e["streams"] if s["edge"] == "edge1"), None)
        s2 = next((s for s in e["streams"] if s["edge"] == "edge2"), None)
        print(f"{e['level']:3d} "
              f"{('%s@%d' % (s1['file'], s1['offset'])) if s1 else '-':>9} "
              f"{('%s@%d' % (s2['file'], s2['offset'])) if s2 else '-':>9} "
              f"${e['vram1']:04X} {('$%04X' % e['vram2']) if e['vram2'] else '-':>7} "
              f"{e['edge_colour']:3d}")
    print(f"\nmanifest -> {os.path.join(out, 'levels.json')}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
