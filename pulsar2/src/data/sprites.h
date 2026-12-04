// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// The game's sprites, decoded at run time from the user's own binary with the
// sprite routine's own format ($A255): `$80|colour` sets the pen, then `width`,
// `height` and `width*height` bytes (bit 7 leftmost), `$00` ends the sprite.
//
// No shape is stored in the port: the addresses below are the ones the game
// loads into X, and the pixels come from the binary.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "gfx/screen.h"
#include "data/terrain_stream.h"

namespace pulsar::data {

// The shapes the port draws.  The order is the one tools/check_sprites.py
// compares against; the names come from the analysis (docs/09).
enum class SpriteId {
    OilDrum,
    Radar1,
    Radar2,
    Radar3,
    Radar4,
    Radar5,
    Rocket1,
    Rocket2,
    Rocket3,
    Rocket4,
    Tower1,
    Tower2,
    Star,
    ExplosionWhite,
    Pumpjack1,
    Pumpjack2,
    Ship,
    ObjectShip,
    MiscWide,
    ExplosionSmall,
    ExplosionRed,
    Bomb,
    Shot,
    Frame,
    BlockGreen,
    TriUp,
    TriDown,
    Diag,
    BlockBlue,
    EndMark,        // $AB03: the gauge line's end tick, 8x4
    Cursor,         // $AB0C: the difficulty cursor, 8x6
    Count,
};

constexpr std::size_t kSpriteCount = static_cast<std::size_t>(SpriteId::Count);

struct SpriteSet {
    std::array<gfx::Sprite, kSpriteCount> sprites;

    const gfx::Sprite& get(SpriteId id) const {
        return sprites[static_cast<std::size_t>(id)];
    }
    gfx::Sprite& get(SpriteId id) {
        return sprites[static_cast<std::size_t>(id)];
    }
};

// The name used by `--dump-sprites` and tools/check_sprites.py.
const char* sprite_name(SpriteId id);

// Decode every shape from the image.  Returns false and fills `error` when a
// stream does not parse (a wrong binary, not a wrong shape).
bool load_sprites(const MachineImage& image, SpriteSet& out, std::string& error);

// Port-original sprites used when there is no binary to decode (the pack and
// generated levels): the same sizes and palette as the machine's shapes, but
// drawn here, so the game is playable with no Loriciels bytes at all.
void make_placeholder_sprites(SpriteSet& out);

}  // namespace pulsar::data
