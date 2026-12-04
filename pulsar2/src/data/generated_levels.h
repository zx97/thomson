// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// Generated levels, for when the player has neither pulsar.bin nor the
// development pack.  The game stays playable without shipping any original
// data (docs/11 step 5): the terrain is a continuously moving corridor, the
// objects are the port's own placement, and level 5 of each group ends on a
// wide chamber where the game puts its flower.
#pragma once

#include <cstdint>
#include <string>

#include "data/game_data.h"

namespace pulsar::data {

// Fill `out` with the first nine playable levels and the port's placeholder
// shapes.  `seed` 0 means "vary from run to run"; any other value reproduces
// the same levels (used by the tests).  With `keep_graphics`, the sprites and
// screen words already in `out` are kept: the in-game switch from the
// original game uses the player's own graphics on the generated levels.
void generate_game_data(GameData& out, std::uint32_t seed = 0,
                        bool keep_graphics = false);

// Append the next nine levels, always a little harder.  The game calls this
// when the player reaches the end of the levels it already has, so a run
// never stops after nine.
void append_generated_group(GameData& out);

// A short, shareable code for a generated seed (seven base32 characters).
// The same code reproduces exactly the same levels and groups.
std::string seed_code(std::uint32_t seed);
bool parse_seed_code(const std::string& text, std::uint32_t& seed);

}  // namespace pulsar::data
