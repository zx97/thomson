// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// Rendering backend abstraction.
//
// Only the indexed-framebuffer path exists today: the game produces a Frame and
// the backend pushes it to the screen.  When the project moves to GPU/3D, a
// second implementation takes a scene description instead (sprites with
// position, depth and material) and the Game code keeps working unchanged.
#pragma once

#include "gfx/frame.h"

namespace pulsar::gfx {

class Renderer {
public:
    virtual ~Renderer() = default;

    // Push one frame to the display.  Called once per game tick.
    virtual void submit(const Frame& frame) = 0;

    // Block until the frame is actually on screen (or the backend is done).
    virtual void present() = 0;
};

}  // namespace pulsar::gfx
