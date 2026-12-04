#!/usr/bin/env python3
"""Place a recorded pass on the game strip by matching its terrain.

The recording starts a few seconds into each level, so its strips are shifted
by a few hundred pixels and may run past the level's end into the next one.
Sliding each 320-pixel frame's ground row along the game strip's ground row
locates the frame exactly; the frames are then appended in world order, and a
frame that restarts the level (the player died) breaks the run.  The result is
one clean pass, from the first recorded screen to the level's last column.

    python3 video_pass_strip.py 1 --colour 5
"""
import argparse
import os
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
PALETTE = np.array([(0, 0, 0), (255, 0, 0), (0, 255, 0), (255, 255, 0),
                    (0, 0, 255), (255, 0, 255), (0, 255, 255),
                    (255, 255, 255)], dtype=np.int32)


def index(path):
    """Nearest palette entry for every pixel (the captures are already flat)."""
    a = np.asarray(Image.open(path).convert("RGB")).astype(np.int32)
    flat = a.reshape(-1, 3)
    out = np.zeros(len(flat), np.uint8)
    best = np.full(len(flat), 10 ** 9, np.int32)
    for i, colour in enumerate(PALETTE):
        distance = ((flat - colour) ** 2).sum(1)
        closer = distance < best
        out[closer] = i
        best[closer] = distance[closer]
    return out.reshape(a.shape[:2])


def ground(grid, colour):
    """Bottom row of the edge colour per pixel column, -1 when absent."""
    play = grid[16:200] == colour
    ys = np.where(play, np.arange(play.shape[0])[:, None], -1)
    rows = ys.max(0)
    rows[rows >= 0] += 16
    return rows


def match(frame_ground, strip_ground):
    """Offset in the game strip where this 320-pixel frame sits."""
    best = None
    for offset in range(0, len(strip_ground) - 320 + 1):
        segment = strip_ground[offset:offset + 320]
        shared = (frame_ground >= 0) & (segment >= 0)
        if shared.sum() < 250:
            continue
        difference = np.abs(frame_ground[shared] - segment[shared]).mean()
        if best is None or difference < best[0]:
            best = (difference, offset)
    return best


def pass_strip(level, colour, max_diff=4.0):
    game = index(os.path.join(ROOT, "work", "compare", "game",
                              f"level_{level:02d}.png"))
    strip_ground = ground(game, colour)
    folder = os.path.join(ROOT, "assets", "pulsar2", "captures",
                          f"level{level:02d}")
    names = sorted(name for name in os.listdir(folder) if name[0].isdigit())

    hits = []
    for order, name in enumerate(names):
        frame = index(os.path.join(folder, name))
        rows = ground(frame, colour)
        valid = rows[rows >= 0]
        if len(valid) < 250 or valid.std() < 10:
            continue
        found = match(rows, strip_ground)
        if found is not None and found[0] < max_diff:
            hits.append((order, found[1], found[0], frame))

    # Keep the longest run whose offset advances at the recorded scroll rate
    # (20..70 px per second); a restart breaks the sequence.
    runs, current = [], []
    for hit in hits:
        if not current:
            current = [hit]
            continue
        seconds = hit[0] - current[-1][0]
        pixels = hit[1] - current[-1][1]
        if seconds > 0 and 20 <= pixels / seconds <= 70:
            current.append(hit)
        else:
            runs.append(current)
            current = [hit]
    if current:
        runs.append(current)
    if not runs:
        raise SystemExit(f"level {level}: no clean pass in the recording")
    run = max(runs, key=len)
    origin = run[0][1]
    strip = run[0][3].copy()
    for _, offset, _, frame in run[1:]:
        new = (offset + 320) - (origin + strip.shape[1])
        if new > 0:
            strip = np.concatenate([strip, frame[:, 320 - new:320]], axis=1)
    return origin, strip


def compare(level, origin, width, out):
    """Stack the recorded pass over the game strip over the same world columns."""
    game = Image.open(os.path.join(
        ROOT, "work", "compare", "game", f"level_{level:02d}.png")).convert("RGB")
    video = Image.open(os.path.join(
        ROOT, "work", "compare", "video",
        f"level_{level:02d}_pass.png")).convert("RGB")
    played = game.crop((origin, 0, origin + width, 200))
    scale = 0.5
    size = (int(width * scale), 100)
    canvas = Image.new("RGB", (size[0], size[1] * 2 + 8), (40, 40, 40))
    canvas.paste(video.resize(size, Image.LANCZOS), (0, 0))
    canvas.paste(played.resize(size, Image.LANCZOS), (0, size[1] + 8))
    canvas.save(out)
    print(f"  comparison {out} over world {origin}..{origin + width - 1}")


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("level", type=int)
    parser.add_argument("--colour", type=int, required=True)
    parser.add_argument("--out", default="")
    parser.add_argument("--compare", action="store_true",
                        help="also stack the pass over the game strip")
    args = parser.parse_args(argv)

    origin, strip = pass_strip(args.level, args.colour)
    path = args.out or os.path.join(ROOT, "work", "compare", "video",
                                    f"level_{args.level:02d}_pass.png")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    Image.fromarray(PALETTE[strip].astype(np.uint8)).save(path)
    print(f"level {args.level}: {strip.shape[1]} px, world {origin}.."
          f"{origin + strip.shape[1] - 1} -> {path}")
    if args.compare:
        compare(args.level, origin, strip.shape[1], os.path.join(
            ROOT, "work", "compare", f"compare_level_{args.level:02d}.png"))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
