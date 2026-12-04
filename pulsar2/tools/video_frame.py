#!/usr/bin/env python3
"""Turn a frame of the reference video into a 320x200 image of the game.

The recording is 520x360 but the game does **not** fill it: the picture is
upscaled by about 1.63 and centred inside black bands.  Scaling the frame as
if the game filled 520x360 vertically (factor 1.8) squeezes the image and
moves every row by up to seven pixels — which is enough to make a correct
port look wrong, and is exactly the mistake that made earlier comparisons
useless.

The geometry below was measured on the recording itself:

    vertical    y_game = (y_video - 14) / 1.663
    horizontal  x_game = (x_video - 12) / 1.544

Anchors: the top of the first HUD glyph sits at y_video 14, and the flat
ground of level 1 — which the game draws at row 199 — sits at y_video 345.
(The earlier pair, 19 and 1.6362, pinned the ground correctly but put every
HUD row five pixels too low, which made the level number unreadable.)

Usage:
    video_frame.py ref/pulsar.mp4 39.0 -o frame_39.png
    video_frame.py ref/pulsar.mp4 39.0 --ppm frame_39.ppm
"""

import argparse
import os
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import png                                   # noqa: E402

# Measured on the recording; see the note above.
TOP = 14.0
SCALE_Y = 1.663
X0 = 12.0
SCALE_X = 1.544
GAME_W = 320
GAME_H = 200


def read_ppm(path):
    data = open(path, "rb").read()
    parts = data.split(b"\n", 3)
    if parts[0] != b"P6":
        raise SystemExit(f"{path}: not a binary PPM")
    width, height = map(int, parts[1].split())
    body = parts[3]
    rows = [[tuple(body[(y * width + x) * 3:(y * width + x) * 3 + 3])
             for x in range(width)] for y in range(height)]
    return width, height, rows


def extract_frame(video, seconds, out_ppm):
    subprocess.run(["ffmpeg", "-v", "error", "-ss", str(seconds), "-i", video,
                    "-frames:v", "1", "-y", out_ppm], check=True)
    return out_ppm


def resample(path):
    width, height, rows = read_ppm(path)
    out = [[(0, 0, 0)] * GAME_W for _ in range(GAME_H)]
    for y in range(GAME_H):
        vy = int(TOP + y * SCALE_Y)
        if vy < 0 or vy >= height:
            continue
        for x in range(GAME_W):
            vx = int(X0 + x * SCALE_X)
            if 0 <= vx < width:
                out[y][x] = rows[vy][vx]
    return out


def to_png(rows, path):
    palette = png.RGB

    def index(colour):
        return min(range(8), key=lambda k: sum(
            (a - b) ** 2 for a, b in zip(colour, palette[k])))

    pixels = bytearray(GAME_W * GAME_H)
    for y in range(GAME_H):
        for x in range(GAME_W):
            pixels[y * GAME_W + x] = index(rows[y][x])
    png.write_indexed(path, GAME_W, GAME_H, pixels, scale=2)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("video")
    parser.add_argument("seconds", type=float)
    parser.add_argument("-o", "--out", default=None)
    parser.add_argument("--ppm", default=None)
    args = parser.parse_args()

    tmp = args.ppm or "/dev/shm/opencode/video_frame.ppm"
    os.makedirs(os.path.dirname(tmp), exist_ok=True)
    extract_frame(args.video, args.seconds, tmp)
    rows = resample(tmp)
    out = args.out or f"/dev/shm/opencode/frame_{args.seconds:06.2f}.png"
    to_png(rows, out)
    print(out)


if __name__ == "__main__":
    main()
