// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// Small drawing helpers on top of gfx::Frame: 8x8 text and runtime sprites.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "gfx/frame.h"

namespace pulsar::gfx {

// 8x8 text using the recovered character generator layout.
void draw_text(Frame& frame, const std::uint8_t* font, int x, int y,
               const char* text, std::uint8_t colour);

// A decoded sprite: one palette index per pixel, kSpriteTransparent where the
// pixel is not drawn.  The machine's sprite routine paints a whole block, background
// included, so the shapes decoded from the binary are opaque inside a block.
constexpr std::uint8_t kSpriteTransparent = 0xFF;

struct Sprite {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pixels;   // width*height
};

void draw_sprite(Frame& frame, const Sprite& sprite, int x, int y);

}  // namespace pulsar::gfx
