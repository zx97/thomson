#!/usr/bin/env python3
"""Check the port's level objects against the machine's own spawner.

`src/data/game_data.cpp` reads each level's object records from the block at
`$B7D5` (levels 6-9 from the mirrored tables `$A4D8` builds at `$D233`) and
cuts them the way the spawner `$BEFA` consumes them: `<$20>` starts at the
descriptor's `ptr4` and grows by one per painted column, so a record is taken
while `column <= ptr4 + frames`; a type byte with bit 7 set ends the table.

The machine side here is the real code: the harness of `rom_terrain.py` sets
the zero page as `$BD2F` does, runs `$A4A6` and `$A4D8` once, then calls
`$BE2D` per frame and records every record the spawner takes, in order.

    python3 tools/check_object_tables.py

Exit status is 0 only when all nine levels match record for record and the
start columns are the descriptors' `ptr4`.
"""

import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

import rom_terrain as rt                         # noqa: E402
from analyze import load                         # noqa: E402

DP = 0xCC
V_OBJECTS = 0x22
V_COLUMN = 0x20
TABLE = 0xBBEF
ENTRY = 14


def word(mem, address):
    return (mem[address] << 8) | mem[address + 1]


def machine_levels(binary, base):
    """Run the real spawner; return per level (start, records, frames)."""
    rom = rt.Rom(binary, base)
    rom.build_banks()
    rom.call(0xA4D8)                     # the mirrored object tables
    levels = []
    for level in range(1, 10):
        rom.set_level(level)
        mem = rom.mem
        ptr4 = word(mem, TABLE + ENTRY * (level - 1) + 6)
        end = rt.level_end(binary, base, level)
        records = []
        frames = 0
        while rom.stream_pointer() < end:
            before = word(mem, DP * 0x100 + V_OBJECTS)
            rom.call(0xBE2D)
            after = word(mem, DP * 0x100 + V_OBJECTS)
            while before != after:
                records.append((mem[before], mem[before + 1],
                                word(mem, before + 2)))
                before += 4
            frames += 1
            if frames > 2000:
                raise RuntimeError(f"level {level} never reached ${end:04X}")
        levels.append((ptr4, records, frames))
    return levels


def port_levels(build, binary):
    """Run the port's loader and read back its GameData."""
    result = subprocess.run([build, "--binary", binary, "--dump-objects"],
                            capture_output=True, text=True)
    if result.returncode != 0:
        raise RuntimeError(f"{build}: {result.stderr.strip()}")
    levels = []
    current = None
    for line in result.stdout.splitlines():
        if line.startswith("L"):
            fields = dict(part.split("=") for part in line.split()[1:])
            current = {
                "start": int(fields["start"]),
                "width": int(fields["width"]),
                "objects": [],
            }
            levels.append(current)
            continue
        if current is None or not line.strip():
            continue
        kind, variant, column = (int(value) for value in line.split())
        current["objects"].append((kind, variant, column))
    return levels


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", default=os.path.join(
        ROOT, "work/extract/PULSAR.bin"))
    parser.add_argument("--build", default=None,
                        help="pulsar2 binary (default: build/pulsar2, "
                             "then build-release/pulsar2)")
    args = parser.parse_args(argv)

    build = args.build
    if build is None:
        for candidate in ("build/pulsar2", "build-release/pulsar2"):
            path = os.path.join(ROOT, candidate)
            if os.access(path, os.X_OK):
                build = path
                break
    if build is None or not os.access(build, os.X_OK):
        print("pas de binaire pulsar2 ; lancer make d'abord", file=sys.stderr)
        return 2

    binary, base = load(args.binary)
    if base != 0xA000:
        print(f"attention : la charge utile est en ${base:04X}",
              file=sys.stderr)

    machine = machine_levels(binary, base)
    port = port_levels(build, args.binary)
    if len(port) != len(machine):
        print(f"{len(port)} niveaux decodes au lieu de {len(machine)}")
        return 1

    failures = 0
    for index, ((start, records, frames), level) in enumerate(
            zip(machine, port), 1):
        problems = []
        if level["start"] != start:
            problems.append(f"debut {level['start']} au lieu de {start}")
        if level["objects"] != records:
            problems.append(f"{len(level['objects'])} objets au lieu de "
                            f"{len(records)}")
            for position, (mine, reference) in enumerate(
                    zip(level["objects"], records)):
                if mine != reference:
                    problems.append(f"premier ecart au rang {position} : "
                                    f"{mine} au lieu de {reference}")
                    break
        if problems:
            failures += 1
            print(f"niveau {index} : " + ", ".join(problems) + "  <-- ECHEC")
        else:
            print(f"niveau {index} : {len(records)} objets, {frames} colonnes, "
                  f"debut {start}  ok")

    print("tout concorde" if failures == 0 else f"{failures} difference(s)")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
