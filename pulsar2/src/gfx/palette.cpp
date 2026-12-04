// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gfx/palette.h"

#include <cmath>

namespace pulsar::gfx {
namespace {

constexpr double kGamma = 1.0 / 2.8;

uint8_t channel(uint8_t v4) {
    return static_cast<uint8_t>(std::lround(255.0 * std::pow(v4 / 15.0, kGamma)));
}

RgbaPalette build() {
    RgbaPalette out{};
    for (int i = 0; i < kPaletteSize; ++i) {
        const auto& c = kPalette4bit[i];
        const uint8_t r = channel(c[0]);
        const uint8_t g = channel(c[1]);
        const uint8_t b = channel(c[2]);
        out[i] = (uint32_t{0xFF} << 24) | (uint32_t{r} << 16) |
                 (uint32_t{g} << 8) | uint32_t{b};  // RGBA8888, little endian
    }
    return out;
}

}  // namespace

const RgbaPalette& rgba_palette() {
    static const RgbaPalette palette = build();
    return palette;
}

}  // namespace pulsar::gfx
