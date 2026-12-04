// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "gfx/frame.h"

namespace pulsar::gfx {

void Frame::to_rgba(const RgbaPalette& palette, uint32_t* out) const {
    for (int i = 0; i < kPixels; ++i) {
        out[i] = palette[pixels[i] & 7];
    }
}

}  // namespace pulsar::gfx
