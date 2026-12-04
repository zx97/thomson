// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// Thomson TO7/70 fixed 8-colour palette.
//
// The hardware maps each channel on 3 bits.  MAME documents the real levels as
// 4-bit values with a gamma of 2.8 (the same curve the TO8 palette chip
// applies), which is what we use here so the extracted artwork looks like the
// original machine rather than like a naive RGB cube.
#pragma once

#include <array>
#include <cstdint>

namespace pulsar::gfx {

inline constexpr int kPaletteSize = 8;

// 4-bit RGB triplets, index order of the Thomson palette.
inline constexpr std::array<std::array<uint8_t, 3>, kPaletteSize> kPalette4bit = {{
    {{0x0, 0x0, 0x0}},  // 0 black
    {{0xF, 0x0, 0x0}},  // 1 red
    {{0x0, 0xF, 0x0}},  // 2 green
    {{0xF, 0xF, 0x0}},  // 3 yellow
    {{0x0, 0x0, 0xF}},  // 4 blue
    {{0xF, 0x0, 0xF}},  // 5 purple
    {{0x0, 0xF, 0xF}},  // 6 cyan
    {{0xF, 0xF, 0xF}},  // 7 white
}};

// RGBA8888 values, gamma corrected.
using RgbaPalette = std::array<uint32_t, kPaletteSize>;

const RgbaPalette& rgba_palette();

}  // namespace pulsar::gfx
