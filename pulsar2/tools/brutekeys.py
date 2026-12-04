#!/usr/bin/env python3
"""Find which key codes the game reacts to.

Runs the same binary once per candidate key code, with the $E806 stub returning
that constant, and compares the sequence of distinct screens produced.  A key
the game uses changes what is drawn; any other key leaves the run identical to
the "no key" baseline.

Offline analysis tool only.
"""

import sys

from analyze import load
from trace import Machine

KEYS = list(range(1, 33))


def fingerprint(machine):
    return hash(bytes(machine.banks[machine.shape_bank]) +
                bytes(machine.banks[machine.colour_bank]))


def run_once(code, base, key, steps):
    machine = Machine(code, base)
    machine.no_gameport = True
    machine.key = key
    seen = []
    chunk = 2000
    target = 0
    while target < steps:
        target += chunk
        machine.run(target, idle_limit=10 ** 9)
        fp = fingerprint(machine)
        if not seen or seen[-1] != fp:
            seen.append(fp)
    return seen


def run_in_game(code, base, warm, key, steps):
    """Enter the game with key 9, then hold `key` and watch the screen."""
    machine = Machine(code, base)
    machine.no_gameport = True
    machine.key = 9
    machine.run(warm, idle_limit=10 ** 9)
    machine.key = key
    seen = []
    target = warm
    while target < warm + steps:
        target += 2000
        machine.run(target, idle_limit=10 ** 9)
        fp = fingerprint(machine)
        if not seen or seen[-1] != fp:
            seen.append(fp)
    return seen


def main(argv):
    path = argv[0] if argv else "../work/extract/PULSAR.bin"
    steps = int(argv[1]) if len(argv) > 1 else 1_200_000
    after_game = "--in-game" in argv
    code, base = load(path)

    if after_game:
        print("entering the game with key 9, then testing each key")
        baseline = run_in_game(code, base, 1_400_000, 0, 400_000)
        print(f"baseline: {len(baseline)} distinct screens")
        for key in KEYS:
            seen = run_in_game(code, base, 1_400_000, key, 400_000)
            marker = "  <-- differs" if seen != baseline else ""
            print(f"key {key:3d}: {len(seen):3d} screens{marker}")
        return 0

    baseline = run_once(code, base, 0, steps)
    print(f"baseline: {len(baseline)} distinct screens, "
          f"final {baseline[-1]:016x}")

    for key in KEYS:
        seen = run_once(code, base, key, steps)
        marker = ""
        if seen != baseline:
            marker = "  <-- differs"
        print(f"key {key:3d}: {len(seen):3d} screens, final {seen[-1]:016x}"
              f"{marker}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
