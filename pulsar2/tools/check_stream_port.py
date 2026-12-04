#!/usr/bin/env python3
"""Check the C++ terrain painter against the machine's own code.

`src/data/terrain_stream.cpp` is a literal translation of the ROM routines
`$BE2D` (driver) and `$BF4A` (column painter).  Its only honest test is to run
both and compare every byte of the shape plane, frame by frame, then to compare
the ground and ceiling profiles the harness produced.

    python3 tools/check_stream_port.py

The C++ side is asked to dump the shape plane after every call through
`pulsar2 --stream-vram <level> <out> <pulsar.bin>` (one 8192-byte record per
call).  The Python side runs `tools/rom_terrain.py`'s harness, which executes
the real 6809 code on the real data.

Exit status is 0 only when all nine levels match byte for byte and their
assembled profiles match `work/data/rom_levelNN.json` when those files exist.
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

import rom_terrain as rt                         # noqa: E402
from analyze import load                         # noqa: E402

# `write_vram_frames` dumps painter.shape, which is kVramBytes (8192) long.
RECORD = 0x2000
SCREEN_BYTES = 8000
PIXEL_WIDTH = 320


def decode_reference(rom, level, binary, base):
    """Run the machine for one level; return its frames and profile."""
    end = rt.level_end(binary, base, level)
    frames = []
    while rom.stream_pointer() < end:
        rom.call(0xBE2D)
        frames.append(bytes(rom.m.banks[1][:SCREEN_BYTES]))
        if len(frames) > 2000:
            raise RuntimeError(f"level {level} never reached ${end:04X}")
    return frames


def assemble(frames):
    """Lay every frame at its offset, exactly as rom_terrain.decode does."""
    width = 8 * 2000 + PIXEL_WIDTH
    ground = [None] * width
    ceiling = [None] * width
    conflicts = 0
    for k, shape in enumerate(frames):
        g, c = rt.column_profile(shape, None, None)
        base = k * 8
        for x in range(PIXEL_WIDTH):
            i = base + x
            if (ground[i] is not None and g[x] is not None
                    and abs(ground[i] - g[x]) > 1):
                conflicts += 1
            if ground[i] is None:
                ground[i] = g[x]
            if ceiling[i] is None:
                ceiling[i] = c[x]
    ground = ground[PIXEL_WIDTH:PIXEL_WIDTH + len(frames) * 8]
    ceiling = ceiling[PIXEL_WIDTH:PIXEL_WIDTH + len(frames) * 8]
    return ground, rt.clean_ceiling(ground, ceiling), conflicts


def compare_profiles(mine, reference):
    """Count differing entries of ground and ceiling, plus length mismatch."""
    dg = sum(1 for a, b in zip(mine[0], reference["ground"]) if a != b)
    dg += abs(len(mine[0]) - len(reference["ground"]))
    dc = sum(1 for a, b in zip(mine[1], reference["ceiling"]) if a != b)
    dc += abs(len(mine[1]) - len(reference["ceiling"]))
    return dg, dc


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--binary", default=os.path.join(
        ROOT, "work/extract/PULSAR.bin"))
    parser.add_argument("--build", default=None,
                        help="pulsar2 binary (default: build/pulsar2, "
                             "then build-release/pulsar2)")
    parser.add_argument("--data-dir", default=os.path.join(ROOT, "work/data"))
    parser.add_argument("--levels", default="1-9")
    args = parser.parse_args(argv)

    build = args.build
    if build is None:
        for candidate in ("build/pulsar2", "build-release/pulsar2"):
            path = os.path.join(ROOT, candidate)
            if os.access(path, os.X_OK):
                build = path
                break
    if build is None or not os.access(build, os.X_OK):
        print("no pulsar2 binary found; run make first", file=sys.stderr)
        return 2

    binary, base = load(args.binary)
    if base != 0xA000:
        print(f"warning: payload loads at ${base:04X}, not $A000",
              file=sys.stderr)
    rom_data = (binary, base)

    first, _, last = args.levels.partition("-")
    levels = range(int(first), int(last or first) + 1)

    # Temporary files stay in RAM, in a private directory (0700).
    tmp = tempfile.mkdtemp(prefix="pulsar-stream-", dir="/dev/shm")
    os.chmod(tmp, 0o700)
    failures = 0
    try:
        for level in levels:
            dump = os.path.join(tmp, f"shape{level}.bin")
            result = subprocess.run(
                [build, "--stream-vram", str(level), dump, args.binary],
                capture_output=True, text=True)
            if result.returncode != 0:
                print(f"niveau {level}: dump failed: {result.stderr.strip()}")
                failures += 1
                continue
            data = open(dump, "rb").read()

            rom = rt.Rom(*rom_data)
            rom.build_banks()
            rom.set_level(level)
            frames = decode_reference(rom, level, binary, base)

            total = len(data) // RECORD
            bad_frames = 0
            bad_bytes = 0
            for k in range(min(total, len(frames))):
                mine = data[k * RECORD:k * RECORD + SCREEN_BYTES]
                if mine != frames[k]:
                    bad_frames += 1
                    bad_bytes += sum(1 for a, b in zip(mine, frames[k])
                                     if a != b)

            reference = os.path.join(args.data_dir, f"rom_level{level:02d}.json")
            profiles = ""
            if os.path.exists(reference):
                import json
                ref = json.load(open(reference))
                mine = assemble(frames)
                dg, dc = compare_profiles(mine, ref)
                failures += dg + dc
                profiles = (f", profil sol/plafond {dg}/{dc} diff "
                            f"({len(mine[0])} px)")
                if len(mine[0]) != len(ref["ground"]):
                    profiles += f" [longueur {len(mine[0])} vs {len(ref['ground'])}]"

            frames_ok = (total == len(frames) and bad_frames == 0)
            if not frames_ok:
                failures += 1
            print(f"niveau {level}: {total} appels (machine {len(frames)}), "
                  f"{bad_frames} frame(s) different(s), {bad_bytes} octet(s)"
                  + profiles + ("" if frames_ok else "  <-- ECHEC"))
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    print("tout concorde" if failures == 0 else f"{failures} difference(s)")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
