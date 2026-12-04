// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// The only embedded asset: the public-domain 8x8 font.  Everything else the
// game draws comes from the user's own binary or is drawn by the port.
#pragma once

#include <cstddef>
#include <cstdint>

namespace pulsar::assets {

// 256 glyphs, 8 bytes each, one byte per row, MSB = leftmost pixel.
extern const std::uint8_t font8x8[];
extern const std::size_t font8x8_size;

}  // namespace pulsar::assets
