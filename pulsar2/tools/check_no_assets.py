#!/usr/bin/env python3
"""Check that the delivered port carries no original game data.

Two independent checks:

1. **No payload bytes in the executable.**  Every window of the player's
   `pulsar.bin` payload (and of the v5 pack, when present) is looked up in
   the binary.  Only *data-like* windows are tested: at least ten distinct
   byte values and mostly not printable text, so a shared French word
   ("Meilleur score") or a run of zeros is not a false alarm.
2. **No stray artwork in `src/assets/`.**  Only the public-domain font and
   its header may live there.

    python3 tools/check_no_assets.py [--build build-release/pulsar2]

Exit status is 0 only when both checks pass.
"""

import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

from analyze import load                        # noqa: E402

WINDOW = 24
DISTINCT = 10
ASSET_WHITELIST = {"assets.h", "font.cpp"}


def data_like(sequence):
    """True when a window looks like graphics/code rather than a message."""
    if len(set(sequence)) < DISTINCT:
        return False
    printable = sum(1 for byte in sequence if 32 <= byte < 127)
    return printable < 0.8 * len(sequence)


def payload_windows(data, size=WINDOW):
    """Every data-like `size`-byte window of `data`, with its offset."""
    windows = {}
    for offset in range(0, len(data) - size + 1):
        sequence = bytes(data[offset:offset + size])
        if data_like(sequence):
            windows.setdefault(sequence, offset)
    return windows


def scan(blob, windows):
    """Return the hits of `windows` inside `blob` as (blob_offset, source)."""
    hits = []
    size = len(next(iter(windows)))
    for offset in range(0, len(blob) - size + 1):
        source = windows.get(bytes(blob[offset:offset + size]))
        if source is not None:
            hits.append((offset, source))
    return hits


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", default=None,
                        help="executable to check (default: "
                             "build-release/pulsar2, then build/pulsar2)")
    parser.add_argument("--pulsar", default=os.path.join(
        ROOT, "work/extract/PULSAR.bin"))
    parser.add_argument("--pack", default=os.path.join(ROOT, "work/game.dat"))
    args = parser.parse_args(argv)

    build = args.build
    if build is None:
        for candidate in ("build-release/pulsar2", "build/pulsar2"):
            path = os.path.join(ROOT, candidate)
            if os.access(path, os.X_OK):
                build = path
                break
    if build is None or not os.access(build, os.X_OK):
        print("pas de binaire pulsar2 ; lancer make release d'abord",
              file=sys.stderr)
        return 2

    executables = [build]
    failures = 0

    sources = []
    if os.path.exists(args.pulsar):
        payload, _base = load(args.pulsar)
        sources.append(("pulsar.bin", payload))
    else:
        print(f"note : {args.pulsar} absent, comparaison au binaire ignoree")
    if os.path.exists(args.pack):
        sources.append(("game.dat", open(args.pack, "rb").read()))

    for name, data in sources:
        windows = payload_windows(data)
        print(f"{name} : {len(windows)} fenetres de {WINDOW} octets")
        for executable in executables:
            blob = open(executable, "rb").read()
            hits = scan(blob, windows)
            if hits:
                failures += 1
                offsets = ", ".join(f"0x{offset:X}" for offset, _ in hits[:8])
                print(f"{os.path.basename(executable)} : {len(hits)} sequence(s) "
                      f"de {name} trouvee(s) en {offsets}  <-- ECHEC")
            else:
                print(f"{os.path.basename(executable)} : aucune sequence de "
                      f"{name}  ok")

    assets = os.path.join(ROOT, "src/assets")
    stray = []
    for directory, _dirs, files in os.walk(assets):
        for name in files:
            if name not in ASSET_WHITELIST:
                stray.append(os.path.relpath(os.path.join(directory, name), ROOT))
    if stray:
        failures += 1
        print("src/assets contient autre chose que la police libre : "
              + ", ".join(sorted(stray)) + "  <-- ECHEC")
    else:
        print(f"src/assets : seulement {', '.join(sorted(ASSET_WHITELIST))}  ok")

    print("tout concorde" if failures == 0 else f"{failures} difference(s)")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
