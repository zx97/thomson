#!/usr/bin/env python3
"""Check the sprites the port decodes against the analysis tool.

`src/data/sprites.cpp` decodes every shape at run time from the user's binary,
using the sprite routine's stream format ($A255): `$80|colour` sets the pen, then
`width`, `height` and `width*height` bytes, `$00` ends the sprite.  The pen
byte is `$80 | (form << 3) | background`, and the sprite routine paints a whole
block: a set bit is the form colour, a clear bit the background colour.

`tools/sprites.py` is the independent decoder used to bake the shapes before:
it parses the same addresses and renders them to char art.  This tool runs
both and compares every pixel of every named sprite.

    python3 tools/check_sprites.py

Exit status is 0 only when all shapes are identical.
"""

import argparse
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)

import sprites as analysis                        # noqa: E402
from analyze import load                          # noqa: E402


def expected_sprites(binary):
    """Decode every named shape with the analysis tool."""
    code, base = load(binary)
    expected = {}
    for address, name in sorted(analysis.NAMES.items()):
        blocks, _used = analysis.parse_sprite(code, base, address)
        pixels = analysis.render(blocks)
        expected[name] = ["".join(str(value) if value else "." for value in line)
                          for line in pixels]
    return expected


def port_sprites(build, binary):
    """Run the port's dump and read back the char art."""
    result = subprocess.run([build, "--binary", binary, "--dump-sprites"],
                            capture_output=True, text=True)
    if result.returncode != 0:
        raise RuntimeError(f"{build}: {result.stderr.strip()}")
    sprites = {}
    current = None
    for line in result.stdout.splitlines():
        if line.startswith("# "):
            _, name, width, height = line.split()
            current = name
            sprites[name] = {"width": int(width), "height": int(height),
                             "rows": []}
            continue
        if current is not None:
            sprites[current]["rows"].append(line)
    return sprites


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

    expected = expected_sprites(args.binary)
    port = port_sprites(build, args.binary)

    failures = 0
    for name, rows in expected.items():
        mine = port.get(name)
        problems = []
        if mine is None:
            problems.append("absent du port")
        elif mine["rows"] != rows:
            problems.append("pixels differents")
            for position, (a, b) in enumerate(zip(mine["rows"], rows)):
                if a != b:
                    problems.append(f"premiere ligne {position} : {a!r} "
                                    f"au lieu de {b!r}")
                    break
            if len(mine["rows"]) != len(rows):
                problems.append(f"{len(mine['rows'])} lignes au lieu de "
                                f"{len(rows)}")
        if problems:
            failures += 1
            print(f"{name} : " + ", ".join(problems) + "  <-- ECHEC")
        else:
            print(f"{name} : {mine['width']}x{mine['height']}, {len(rows)} "
                  f"lignes  ok")

    extra = sorted(set(port) - set(expected))
    if extra:
        print(f"en plus dans le port : {', '.join(extra)}")

    print("tout concorde" if failures == 0 else f"{failures} difference(s)")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
