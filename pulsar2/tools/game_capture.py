#!/usr/bin/env python3
"""Run the whole game in the harness and capture what it draws.

The per-routine captures (`machine_terrain.py`) cannot reproduce the level
transitions: the engine installs level 2's second edge in a special case at
`$BEE1` that only fires on the real pointer walk, and level 5 ends on the
flower object, not on a stream end.  So this tool boots the program the way
the machine does, presses fire through the BIOS stub, and records the video
memory frame by frame.

The picture lives in the two video banks selected by PRC bit 0: the shape
plane holds the bit masks, the colour plane holds the pen byte.  For the
terrain, the edge of the level colour is what matters, so each frame is
reduced to the top and bottom row that carry the level colour.

    python3 game_capture.py --steps 20000000 --out ../../work/data/game_frames.json
"""

import argparse
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from analyze import load                       # noqa: E402
from trace import BIOS_ENTRIES, Machine        # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
BINARY = os.path.join(ROOT, "work", "extract", "PULSAR.bin")
FONT = os.path.join(ROOT, "work", "reference", "font", "8x8.bin")
VRAM = 0x4000
ROW = 40


def frame_edges(machine):
    """Top and bottom row holding the level colour, for each screen column.

    The engine selects the planes with PRC bit 0 and writes the pen byte in
    the even bank, the bit masks in the odd one.
    """
    base = machine.prc & 0xFE
    colour = machine.banks.get(base)
    shape = machine.banks.get(base | 1)
    if colour is None or shape is None:
        return None
    top = [None] * 320
    bottom = [None] * 320
    for x in range(320):
        col, bit = divmod(x, 8)
        mask = 0x80 >> bit
        for y in range(200):
            index = y * ROW + col
            if not (shape[index] & mask):
                continue
            c = colour[index]
            if c == 0:
                continue
            if top[x] is None:
                top[x] = y
            bottom[x] = y
    return top, bottom


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--steps", type=int, default=5_000_000)
    parser.add_argument("--sample", type=int, default=20000,
                        help="inspect the screen every N instructions")
    parser.add_argument("--out", default="")
    parser.add_argument("--fire-interval", type=int, default=300000,
                        help="press fire every N instructions (0 = never)")
    parser.add_argument("--fire-length", type=int, default=60000,
                        help="how long the button stays pressed")
    args = parser.parse_args(argv)

    code, base = load(BINARY)
    machine = Machine(code, base)
    machine.fast_delays = True
    machine.load_font(FONT)
    machine.cpu.pc = base
    machine.cpu.s = 0x3F00

    # Run the program itself (not a routine): step the CPU, answer the BIOS
    # stubs, and look at the screen every `sample` instructions.
    cpu = machine.cpu
    frames = []
    seen = set()
    steps = 0
    while steps < args.steps:
        if args.fire_interval:
            pressed = (steps % args.fire_interval) < args.fire_length
            machine.fire = 0x00 if pressed else 0x40
        if cpu.pc in BIOS_ENTRIES:
            machine.bios_call(cpu.pc)
            continue
        try:
            cpu.step()
        except Exception as exc:      # halt or illegal opcode: stop cleanly
            print(f"arrêt: {exc}")
            break
        steps += 1
        if steps % args.sample:
            continue
        edges = frame_edges(machine)
        if not edges:
            continue
        key = (tuple(edges[0][:40]), tuple(edges[1][:40]))
        if key in seen:
            continue
        seen.add(key)
        frames.append({"step": steps, "top": edges[0], "bottom": edges[1]})
        if len(frames) % 10 == 0:
            print(f"  {len(frames)} écrans à {steps} instructions", flush=True)

    print(f"{len(frames)} écrans distincts en {steps} instructions")
    if args.out:
        with open(args.out, "w") as handle:
            json.dump(frames, handle)
        print(f"-> {args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
