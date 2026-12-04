#!/usr/bin/env python3
"""Stitch the scrolling levels of the recording into horizontal strips.

The recording is the only complete picture of the levels, so instead of
trusting a decoder, the strips are rebuilt from it: every frame is resampled
to 320x200 (see video_frame.py for the geometry), its ground and ceiling
profiles are read, and consecutive frames are aligned by their overlap.  The
newly revealed columns on the right are appended to a strip.

A level change, a death or a jump breaks the overlap; the strip is then cut
and a new one begins, so the output is a list of segments rather than one
silently corrupted image.

Usage:
    video_strip.py ref/pulsar.mp4 34 70 --colour 5 -o level1
"""

import argparse
import json
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import png                                   # noqa: E402

GAME_W = 320
GAME_H = 200
TOP = 14.0
SCALE_Y = 1.663
X0 = 12.0
SCALE_X = 1.544

PALETTE = png.RGB


def read_raw(path, count):
    """Yield up to `count` frames of 520x360 rgb24 from a raw file."""
    with open(path, "rb") as handle:
        size = 520 * 360 * 3
        for _ in range(count):
            data = handle.read(size)
            if len(data) < size:
                return
            yield data


def extract_raw(video, start, duration, path, fps=25):
    subprocess.run(["ffmpeg", "-v", "error", "-ss", str(start), "-t", str(duration),
                    "-i", video, "-f", "rawvideo", "-pix_fmt", "rgb24",
                    "-r", str(fps), "-y", path], check=True)


def classify(r, g, b):
    """Palette index from the hue, ignoring brightness.

    The recording is dark and compressed: a magenta pixel arrives as something
    like (120, 0, 120), which is nearer to black than to (255, 0, 255) by
    Euclidean distance.  Normalising by the brightest channel and then asking
    which channels are present recovers the eight colours reliably.
    """
    brightest = max(r, g, b)
    if brightest < 45:
        return 0
    mask = 0
    if r * 255 >= brightest * 90:
        mask |= 1
    if g * 255 >= brightest * 90:
        mask |= 2
    if b * 255 >= brightest * 90:
        mask |= 4
    return mask if mask else 0


def to_game(data):
    """Resample one 520x360 frame to 320x200 palette indices."""
    out = [[0] * GAME_W for _ in range(GAME_H)]
    for y in range(GAME_H):
        vy = int(TOP + y * SCALE_Y)
        if vy >= 360:
            continue
        row = vy * 520 * 3
        line = out[y]
        for x in range(GAME_W):
            vx = int(X0 + x * SCALE_X)
            o = row + vx * 3
            line[x] = classify(data[o], data[o + 1], data[o + 2])
    return out


def profiles(grid, colour):
    """Ground row and ink count per byte column.

    The ink count is what makes the alignment unambiguous on a flat stretch:
    the ground is the same for every shift there, but the objects moving
    through the column are not.
    """
    ground = []
    ceiling = []
    ink = []
    for col in range(0, GAME_W, 8):
        rows = [y for y in range(16, GAME_H)
                if any(grid[y][x] == colour for x in range(col, col + 8))]
        ground.append(rows[-1] if rows else None)
        ceiling.append(rows[0] if rows and len(rows) > 6 else None)
        ink.append(sum(1 for y in range(16, GAME_H)
                       for x in range(col, col + 8) if grid[y][x] != 0))
    return ground, ceiling, ink


def best_shift(previous, current, previous_ink=None, current_ink=None,
               expected_shift=1):
    """Return (mean absolute difference, shift); lower is better.

    Counting exact matches was too brittle: resampling the recording moves the
    thin terrain line by a pixel or two, so a perfect frame scored 0.84 and was
    rejected.  The mean row difference tolerates that and still separates a
    real shift of one column from a jump.
    """
    candidates = []
    for shift in range(0, 40):
        total = tested = 0
        for i in range(0, 40 - shift):
            a = previous[shift + i]
            b = current[i]
            if a is None or b is None:
                continue
            tested += 1
            total += abs(a - b)
            if previous_ink is not None and current_ink is not None:
                total += 0.05 * min(abs(previous_ink[shift + i]
                                        - current_ink[i]), 20)
        if tested < 8:
            continue
        candidates.append((total / tested, shift))
    if not candidates:
        return (1e9, 0)
    best_mean = min(mean for mean, _ in candidates)
    # On a flat stretch every shift scores the same, and taking the first
    # would stall the strip.  Among the equally good shifts, take the one
    # closest to what the previous frame did.
    good = [shift for mean, shift in candidates if mean <= best_mean + 0.5]
    return (best_mean, min(good, key=lambda s: abs(s - expected_shift)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("video")
    parser.add_argument("start", type=float)
    parser.add_argument("end", type=float)
    parser.add_argument("--colour", type=int, default=5,
                        help="palette index of the level's edge colour")
    parser.add_argument("-o", "--out", default="/dev/shm/opencode/strip")
    parser.add_argument("--max-diff", type=float, default=8.0)
    parser.add_argument("--merge", action="store_true",
                        help="superpose the fragments, which all start at column 0")
    args = parser.parse_args()

    frames = int((args.end - args.start) * 25)
    raw = "/dev/shm/opencode/video.raw"
    extract_raw(args.video, args.start, args.end - args.start, raw)
    print(f"{frames} frames extracted", flush=True)

    segments = []
    ground = []
    ceiling = []
    pixels = []           # one 8-pixel wide, 200 tall column per strip column
    previous = None
    previous_ink = None
    expected = 1
    breaks = []

    for index, data in enumerate(read_raw(raw, frames)):
        grid = to_game(data)
        prof, roof, ink = profiles(grid, args.colour)
        if previous is None:
            take = 40
            score = 0.0
        else:
            score, take = best_shift(previous, prof, previous_ink, ink, expected)
        if previous is not None and score > args.max_diff:
            breaks.append((index, round(score, 2), take))
            if ground:
                segments.append((ground, ceiling, pixels))
            ground, ceiling, pixels = [], [], []
            previous = prof
            continue
        for col in range(40 - take, 40):
            ground.append(prof[col])
            ceiling.append(roof[col])
            pixels.append([grid[y][col * 8:col * 8 + 8] for y in range(GAME_H)])
        previous = prof
        previous_ink = ink
        expected = min(take, 2) or 1

    if ground:
        segments.append((ground, ceiling, pixels))

    os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)

    # A death restarts the level at column zero, so every fragment of a level
    # begins at the same place: they can be superposed instead of aligned.
    # The longest one defines the length, the others fill its holes, and the
    # overlap between them is a free consistency check.
    if args.merge and len(segments) > 1:
        ordered = sorted(segments, key=lambda item: len(item[0]), reverse=True)
        length = len(ordered[0][0])
        merged = [None] * length
        merged_roof = [None] * length
        merged_pixels = [None] * length
        for grounds, roofs, cols in ordered:
            for i, value in enumerate(grounds[:length]):
                if merged[i] is None and value is not None:
                    merged[i] = value
                    merged_roof[i] = roofs[i] if i < len(roofs) else None
                    merged_pixels[i] = cols[i] if i < len(cols) else None
        for grounds, roofs, cols in ordered[1:]:
            shared = [i for i in range(min(len(grounds), length))
                      if grounds[i] is not None and ordered[0][0][i] is not None]
            if shared:
                diff = sum(abs(grounds[i] - ordered[0][0][i]) for i in shared) / len(shared)
                print(f"  fragment of {len(grounds)} columns agrees with the longest "
                      f"over {len(shared)}: mean diff {diff:.1f} px", flush=True)
        segments = [(merged, merged_roof, merged_pixels)]

    report = []
    for number, (grounds, roofs, cols) in enumerate(segments):
        if len(grounds) < 20:
            continue
        path = f"{args.out}_{number:02d}.png"
        width = len(cols) * 8
        sheet = bytearray(width * GAME_H)
        for i, column in enumerate(cols):
            for y in range(GAME_H):
                sheet[y * width + i * 8:y * width + i * 8 + 8] = bytes(column[y])
        png.write_indexed(path, width, GAME_H, sheet, scale=1)
        report.append({"segment": number, "columns": len(grounds),
                       "png": path, "ground": grounds,
                       "ceiling": roofs})
        print(f"segment {number}: {len(grounds)} columns -> {path} "
              f"({len(grounds) * 8}x{GAME_H})", flush=True)

    with open(f"{args.out}.json", "w") as handle:
        json.dump(report, handle)
    print(f"breaks: {breaks[:8]}")


if __name__ == "__main__":
    main()
