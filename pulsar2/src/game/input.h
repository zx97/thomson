// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// Input abstraction: one struct, whatever the device.
#pragma once

#include <string>

namespace pulsar::game {

struct Input {
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool fire = false;      // shot / confirm
    bool bomb = false;      // bomb / cancel
    bool pause = false;
    bool start = false;     // enter or key 1

    // Menu choices and the name typed on the high-score screen.
    bool one = false;       // key 1: one player
    bool two = false;       // key 2: two players
    bool training = false;  // key E: practice mode
    bool erase = false;     // backspace on the name screen
    bool scores = false;    // menu: show the score table
    std::string text;       // characters typed this frame (UTF-8)

    // Edge detection is done by the game: this is the raw state of the frame.
};

}  // namespace pulsar::game
