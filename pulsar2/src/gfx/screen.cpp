// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gfx/screen.h"

namespace pulsar::gfx {

void draw_text(Frame& frame, const std::uint8_t* font, int x, int y,
               const char* text, std::uint8_t colour) {
    for (; *text; ++text) {
        const int code = static_cast<unsigned char>(*text);
        const std::uint8_t* glyph = font + code * 8;
        for (int row = 0; row < 8; ++row) {
            const int py = y + row;
            if (py < 0 || py >= Frame::kHeight) continue;
            const std::uint8_t bits = glyph[row];
            for (int bit = 0; bit < 8; ++bit) {
                if (!(bits & (0x80 >> bit))) continue;
                const int px = x + bit;
                if (px >= 0 && px < Frame::kWidth) {
                    frame.at(px, py) = colour;
                }
            }
        }
        x += 8;
    }
}

void draw_sprite(Frame& frame, const Sprite& sprite, int x0, int y0) {
    for (int row = 0; row < sprite.height; ++row) {
        for (int col = 0; col < sprite.width; ++col) {
            const std::uint8_t pixel =
                sprite.pixels[static_cast<std::size_t>(row) * sprite.width + col];
            if (pixel == kSpriteTransparent) continue;
            const int x = x0 + col;
            const int y = y0 + row;
            if (x >= 0 && x < Frame::kWidth && y >= 0 && y < Frame::kHeight) {
                frame.at(x, y) = pixel;
            }
        }
    }
}

}  // namespace pulsar::gfx
