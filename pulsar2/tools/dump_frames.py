#!/usr/bin/env python3
"""Dump the recording as clean 320x200 frames, one per second, for stitching.

The automatic stitcher in video_strip.py gets lost on the levels where the
terrain is white (the HUD, the score digits and the shots are white too) and
where the player dies; a human eye sorts that out in a minute.  These frames
are already resampled to the game's own 320x200 with the measured geometry, so
they can be pasted next to each other directly, no scaling.

Naming: `NNNN_tXXX.Xs.png`, NNNN counting from zero inside the level window.

Usage:
    dump_frames.py ref/pulsar.mp4 98 164 work/reference/captures/level02
"""

import argparse
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import png                                   # noqa: E402
import video_strip as V                      # noqa: E402


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("video")
    parser.add_argument("start", type=float)
    parser.add_argument("end", type=float)
    parser.add_argument("outdir")
    parser.add_argument("--fps", type=float, default=1.0,
                        help="frames per second (1 = one every 1.0 s)")
    args = parser.parse_args()

    os.makedirs(args.outdir, exist_ok=True)
    raw = "/dev/shm/opencode/dump.raw"
    duration = args.end - args.start
    V.extract_raw(args.video, args.start, duration, raw, fps=args.fps)
    count = int(duration * args.fps) + 1

    written = 0
    for index, data in enumerate(V.read_raw(raw, count)):
        grid = V.to_game(data)
        pixels = bytearray(V.GAME_W * V.GAME_H)
        for y in range(V.GAME_H):
            row = y * V.GAME_W
            line = grid[y]
            for x in range(V.GAME_W):
                pixels[row + x] = line[x]
        seconds = args.start + index / args.fps
        name = f"{index:04d}_t{seconds:06.1f}s.png"
        png.write_indexed(os.path.join(args.outdir, name),
                          V.GAME_W, V.GAME_H, pixels, scale=1)
        written += 1

    print(f"{written} frames -> {args.outdir}")


if __name__ == "__main__":
    main()
