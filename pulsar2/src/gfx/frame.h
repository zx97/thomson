// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// Indexed framebuffer in the native resolution of the original machines.
//
// This is the "classic" presentation: 320x200, one palette index per pixel.
// It is deliberately kept separate from the renderer so that a future GPU/3D
// backend can consume the same game data without going through this type.
#pragma once

#include <array>
#include <cstdint>

#include "gfx/palette.h"

namespace pulsar::gfx {

struct Frame {
    static constexpr int kWidth = 320;
    static constexpr int kHeight = 200;
    static constexpr int kPixels = kWidth * kHeight;

    std::array<uint8_t, kPixels> pixels{};

    void clear(uint8_t index = 0) { pixels.fill(index); }

    uint8_t& at(int x, int y) { return pixels[y * kWidth + x]; }
    uint8_t at(int x, int y) const { return pixels[y * kWidth + x]; }

    // Expand to RGBA8888 using the given palette.
    void to_rgba(const RgbaPalette& palette, uint32_t* out) const;
};

}  // namespace pulsar::gfx
