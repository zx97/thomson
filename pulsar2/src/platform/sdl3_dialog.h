// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// First-run help for Android: the package carries no game data, so the player
// has to point the port at their own pulsar.bin or .k7 cassette image.  SDL's file dialog returns a
// content:// URI there; the file is copied into the app's private directory
// (a real path the loader can find on the next start).
#pragma once

#include <string>

namespace pulsar::platform {

class Sdl3Renderer;

enum class DataChoice {
    Picked,      // the player chose a file: it is copied to `destination`
    Generated,   // the player asked to play the port's generated levels
    Quit,        // the window was closed (or back on the prompt screen)
};

// Draw a "where is the game file?" screen and open the system file picker when
// the player touches the screen or presses a key.  Touching the bottom band
// (or pressing G) plays the generated levels instead; Escape/back leaves.
DataChoice ask_for_data_file(Sdl3Renderer& renderer,
                             const std::string& destination);

}  // namespace pulsar::platform
