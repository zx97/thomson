// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// The title and menu screens.
//
// The original screens were drawn by the game's code from a 320x48 tiled logo
// and strings in the binary, with the TO7 ROM character generator for text.
// The ROM font is not part of pulsar.bin and the port must not ship the
// artwork, so the screens keep the original's *layout*, colours and words
// (read from the binary) but draw a port-original banner and use the free 8x8
// font for text.  Without a binary, the screens fall back to the port's own
// design.
#pragma once

#include <cstdint>

#include "gfx/frame.h"
#include "gfx/screen.h"

namespace pulsar::data {
struct GameData;
}

namespace pulsar::game {

void draw_title_screen(gfx::Frame& frame, const data::GameData& data);

void draw_menu_screen(gfx::Frame& frame, const data::GameData& data,
                      int players, int difficulty, int best_score, bool blink);

// HUD pieces: a small rocket for a remaining life, the 24x8 frame of one
// level-gauge block, and a star for a whole group of nine levels passed.
void draw_life_mark(gfx::Frame& frame, int x, int y);
void draw_gauge_frame(gfx::Frame& frame, int x, int y);
void draw_star_mark(gfx::Frame& frame, int x, int y);
}  // namespace pulsar::game
