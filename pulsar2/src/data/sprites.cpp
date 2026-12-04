// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "data/sprites.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>

namespace pulsar::data {
namespace {

// The addresses the game loads into X before calling the sprite routine at $A255.
// They are code facts, not artwork: the shapes themselves always come from
// the user's binary.
struct Entry {
    SpriteId id;
    const char* name;
    std::uint16_t address;
};

constexpr Entry kEntries[] = {
    {SpriteId::OilDrum, "oil_drum", 0xA838},
    {SpriteId::Radar1, "radar_1", 0xA869},
    {SpriteId::Radar2, "radar_2", 0xA896},
    {SpriteId::Radar3, "radar_3", 0xA898},
    {SpriteId::Radar4, "radar_4", 0xA8C3},
    {SpriteId::Radar5, "radar_5", 0xA8F0},
    {SpriteId::Rocket1, "rocket_1", 0xA91D},
    {SpriteId::Rocket2, "rocket_2", 0xA93A},
    {SpriteId::Rocket3, "rocket_3", 0xA957},
    {SpriteId::Rocket4, "rocket_4", 0xA974},
    {SpriteId::Tower1, "tower_1", 0xA991},
    {SpriteId::Tower2, "tower_2", 0xA9B6},
    {SpriteId::Star, "star", 0xA9DB},
    {SpriteId::ExplosionWhite, "explosion_white", 0xAA25},
    {SpriteId::Pumpjack1, "pumpjack_1", 0xAA4A},
    {SpriteId::Pumpjack2, "pumpjack_2", 0xAA77},
    {SpriteId::Ship, "ship", 0xAAA4},
    {SpriteId::ObjectShip, "object_ship", 0xAAD9},
    {SpriteId::MiscWide, "misc_wide", 0xAAE6},
    {SpriteId::ExplosionSmall, "explosion_small", 0xAB1B},
    {SpriteId::ExplosionRed, "explosion_red", 0xAB28},
    {SpriteId::Bomb, "bomb", 0xABDD},
    {SpriteId::Shot, "shot", 0xABF2},
    {SpriteId::Frame, "frame", 0xABFA},
    {SpriteId::BlockGreen, "block_green", 0xAEC2},
    {SpriteId::TriUp, "tri_up", 0xAECF},
    {SpriteId::TriDown, "tri_down", 0xAEDC},
    {SpriteId::Diag, "diag", 0xAEE9},
    {SpriteId::BlockBlue, "block_blue", 0xAEF6},
    {SpriteId::EndMark, "end_mark", 0xAB03},
    {SpriteId::Cursor, "cursor", 0xAB0C},
};

std::string hex_address(std::uint16_t address) {
    char text[8];
    std::snprintf(text, sizeof(text), "$%04X", address);
    return text;
}

// One bitmap block of the stream, with the pen that was current when it
// started: the pen byte is $80 | (form << 3) | background.
struct Block {
    std::uint8_t pen = 0;
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> bits;   // width*height, bit 7 leftmost
};

// The sprite routine's stream: pen commands and bitmaps, ended by a zero byte.
// Returns false when the stream is not well formed (wrong binary).
bool parse_sprite(const MachineImage& image, std::uint16_t address,
                  std::vector<Block>& blocks) {
    blocks.clear();
    std::uint16_t at = address;
    std::uint8_t pen = 0;
    for (int guard = 0; guard <= 4096; ++guard) {
        const std::uint8_t control = image.read(at++);
        if (control == 0) return true;
        if (control & 0x80) {
            pen = image.read(at++);
            continue;
        }
        Block block;
        block.pen = pen;
        block.width = control;
        block.height = image.read(at++);
        if (block.width > 39 || block.height > 64) return false;
        block.bits.resize(static_cast<std::size_t>(block.width) * block.height);
        for (auto& bits : block.bits) bits = image.read(at++);
        blocks.push_back(std::move(block));
    }
    return false;                            // no end marker
}

// Flatten the blocks the way the sprite routine paints them: a set bit is the form
// colour, a clear bit the background colour, both taken from the pen byte.
// Palette 0 is left transparent, as the char art the port used before did.
void render_sprite(const std::vector<Block>& blocks, gfx::Sprite& out) {
    int width = 0;
    int height = 0;
    for (const Block& block : blocks) {
        width = std::max(width, block.width * 8);
        height += block.height;
    }
    out.width = width;
    out.height = height;
    out.pixels.assign(static_cast<std::size_t>(width) * height,
                      gfx::kSpriteTransparent);
    int row = 0;
    for (const Block& block : blocks) {
        const std::uint8_t form = static_cast<std::uint8_t>((block.pen >> 3) & 7);
        const std::uint8_t background = static_cast<std::uint8_t>(block.pen & 7);
        for (int y = 0; y < block.height; ++y) {
            for (int index = 0; index < block.width; ++index) {
                const std::uint8_t bits =
                    block.bits[static_cast<std::size_t>(y) * block.width + index];
                for (int bit = 0; bit < 8; ++bit) {
                    const int x = index * 8 + bit;
                    if (x >= width) break;
                    const std::uint8_t value =
                        (bits & (0x80 >> bit)) ? form : background;
                    if (value == 0) continue;   // palette 0: not drawn
                    out.pixels[static_cast<std::size_t>(row + y) * width + x] =
                        value;
                }
            }
        }
        row += block.height;
    }
}

// ---- the port's own art ---------------------------------------------------
// The port must be playable without the game's binary, so every shape is
// drawn here: a palette digit per pixel ('0'-'7') and '.' for transparent.
// The *sizes* are the machine's own blit sizes, so an object still stands on
// the terrain and the ship is centred the same way; the drawings are ours and
// take the original's colours (yellow ship, magenta drum, green dish on a
// yellow base, blue derrick, red explosion, ...).
struct Art {
    const char* const* rows;
    int width;
    int height;
};

// A refined-oil storage tank: domed roof, banded body, ladder, blue base.
const char* const kOilDrum[] = {
    "................",
    "....55555555....",
    "...5555555555...",
    "..555555555555..",
    "..557555555055..",
    "..557555555055..",
    "..557555555055..",
    "..000000000000..",
    "..557555555055..",
    "..557555555055..",
    "..557555555055..",
    "..557555555055..",
    "..444444444444..",
    "..444444444444..",
    ".44444444444444.",
    "................",
};

const char* const kRadar1[] = {
    "................",
    "..2222..........",
    ".222222.........",
    "22222222........",
    ".222222.........",
    "..2222..........",
    "......7.........",
    "......7.........",
    "......7.........",
    "......7.........",
    "......7.........",
    "......333.......",
    "......333.......",
    ".....33333......",
    "....3333333.....",
    "...333333333....",
};

const char* const kRadar2[] = {
    "................",
    "................",
    "....2222........",
    "...222222.......",
    "...222222.......",
    "....2222........",
    "......7.........",
    "......7.........",
    "......7.........",
    "......7.........",
    "......7.........",
    "......333.......",
    "......333.......",
    ".....33333......",
    "....3333333.....",
    "...333333333....",
};

const char* const kRadar3[] = {
    "................",
    "..........2222..",
    ".........222222.",
    "........22222222",
    ".........222222.",
    "..........2222..",
    "......7.........",
    "......7.........",
    "......7.........",
    "......7.........",
    "......7.........",
    "......333.......",
    "......333.......",
    ".....33333......",
    "....3333333.....",
    "...333333333....",
};

const char* const kRadar4[] = {
    "................",
    "................",
    "................",
    ".......2222.....",
    "......222222....",
    ".....22222222...",
    ".....22222222...",
    "......222222....",
    ".......2222.....",
    "......7.........",
    "......7.........",
    "......333.......",
    "......333.......",
    ".....33333......",
    "....3333333.....",
    "...333333333....",
};

const char* const kRadar5[] = {
    "................",
    "................",
    "................",
    ".....2222.......",
    "....222222......",
    "...22222222.....",
    "...22222222.....",
    "....222222......",
    ".....2222.......",
    "......7.........",
    "......7.........",
    "......333.......",
    "......333.......",
    ".....33333......",
    "....3333333.....",
    "...333333333....",
};

// Surface-to-air missiles: pointed white nose, cylindrical white body with a
// green band, four tail fins, nozzle at the base.  Frames 1-2 point up (the
// launcher), 3-4 down (a dive); the second frame glows at the nozzle.
const char* const kRocket1[] = {
    "...77...",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7227..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    ".7.77.7.",
    "77.77.77",
    "7..77..7",
    "..7777..",
};

const char* const kRocket2[] = {
    "...77...",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7227..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    ".7.77.7.",
    "77.77.77",
    "7..77..7",
    "..3333..",
};

const char* const kRocket3[] = {
    "..7777..",
    "7..77..7",
    "77.77.77",
    ".7.77.7.",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7227..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    "...77...",
};

const char* const kRocket4[] = {
    "..3333..",
    "7..77..7",
    "77.77.77",
    ".7.77.7.",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7227..",
    "..7777..",
    "..7777..",
    "..7777..",
    "..7777..",
    "...77...",
};

const char* const kTower1[] = {
    ".....444444.....",
    ".......44.......",
    ".......44.......",
    ".....4.4.44.....",
    ".....44.4.4.....",
    "....44.4.4.4....",
    "....44444444....",
    "....44.4.4.4....",
    "...44.4.4.4.4...",
    "...4.4.4.4.44...",
    "...4444444444...",
    "..44.4.4.4.4.4..",
    "..4.4.4.4.4.44..",
    "..44.4.4.4.4.4..",
    ".44.4.4.4.4.4.4.",
    ".44444444444444.",
};

const char* const kTower2[] = {
    "......444444....",
    "........44......",
    "........44......",
    "......4.4.44....",
    "......44.4.4....",
    ".....44.4.4.4...",
    ".....44444444...",
    ".....44.4.4.4...",
    "....44.4.4.4.4..",
    "....4.4.4.4.44..",
    "....4444444444..",
    "..44.4.4.4.4.4..",
    "..4.4.4.4.4.44..",
    "..44.4.4.4.4.4..",
    ".44.4.4.4.4.4.4.",
    ".44444444444444.",
};

const char* const kStar[] = {
    "........................",
    "..........6666..........",
    "........66666666........",
    ".......6666666666.......",
    "......666666666666......",
    ".....66666666666666.....",
    "....6666666666666666....",
    "....6666677777666666....",
    "...666667777777766666...",
    "...66667777777777666666.",
    "...66667777777777666666.",
    "...666667777777766666...",
    "....6666677777666666....",
    "....6666666666666666....",
    ".....66666666666666.....",
    "......666666666666......",
    ".......6666666666.......",
    "........66666666........",
    "..........6666..........",
    "...........22...........",
    "..........2222..........",
    ".........222222.........",
    "........................",
};

const char* const kExplosionWhite[] = {
    ".......77.......",
    ".......77.......",
    "...7...77...7...",
    "...77..77..77...",
    "....77.77.77....",
    ".....777777.....",
    "..777777777777..",
    "7777777777777777",
    "7777777777777777",
    "..777777777777..",
    ".....777777.....",
    "....77.77.77....",
    "...77..77..77...",
    "...7...77...7...",
    ".......77.......",
    "................",
};

// An oil well pumpjack ("nodding donkey"): horse head over the well, walking
// beam through the tower pivot, counterweight at the other end.  Frame 1 has
// the head down, frame 2 up.
const char* const kPumpjack1[] = {
    "................",
    "................",
    ".............333",
    ".............333",
    ".............333",
    "...........3333.",
    "........33333...",
    "......33333.....",
    ".33333334.......",
    ".33333.4.4......",
    ".333...4.4......",
    "..00...4.4......",
    "..00..4...4.....",
    ".40044444444444.",
    ".44444444444444.",
    "................",
};

const char* const kPumpjack2[] = {
    "................",
    "................",
    "................",
    ".333............",
    ".333............",
    ".33333..........",
    "..0033333.......",
    "..00..33333..333",
    "..00....43333333",
    "..00...4.4.33333",
    "..00...4.4...33.",
    "..00...4.4......",
    "..00..4...4.....",
    ".40044444444444.",
    ".44444444444444.",
    "................",
};

// A space shuttle seen from the side: nose to the right, tail fin and engine
// at the rear, cockpit windows near the nose.  Yellow like the machine's own.
const char* const kShip[] = {
    "..3.....................",
    "..33....................",
    "..333...................",
    "..3333..................",
    "..33333.................",
    "..333333................",
    ".333333333333333333333..",
    ".3333333333333337777333.",
    "663333333333333377773333",
    "66333333333333333333333.",
    ".33333333333333333333...",
    "..333333333333333333....",
    "....33333333333333......",
    "......3333333333........",
    "........333333..........",
    "........................",
};

const char* const kObjectShip[] = {
    "........",
    "........",
    ".3333733",
    ".6333733",
    ".6333333",
    ".3333333",
    "........",
    "........",
};

const char* const kExplosionSmall[] = {
    "..7..7..",
    "...77...",
    ".777777.",
    "77777777",
    ".777777.",
    "...77...",
    "..7..7..",
    "........",
};

const char* const kExplosionRed[] = {
    "......11........",
    "...1..11..1.....",
    "...11.11.11.....",
    "....111111......",
    ".....1111.......",
    "..111111111111..",
    "1111333333111111",
    "1111333333111111",
    "1111333333111111",
    "..111111111111..",
    ".....1111.......",
    "....111111......",
    "...11.11.11.....",
    "...1..11..1.....",
    "......11........",
    "................",
};

const char* const kBomb[] = {
    "....3...",
    "...33...",
    "...3....",
    "........",
    "..7777..",
    ".777777.",
    ".777777.",
    ".777777.",
    ".777777.",
    "..7777..",
    "...77...",
    "........",
};

const char* const kShot[] = {
    "777777777777777777777777",
};

const char* const kFrame[] = {
    "111111111111111111111111",
    "1......................1",
    "1......................1",
    "1......................1",
    "1......................1",
    "1......................1",
    "1......................1",
    "111111111111111111111111",
};

const char* const kBlockGreen[] = {
    "22222222", "22222222", "22222222", "22222222",
    "22222222", "22222222", "22222222", "22222222",
};

const char* const kTriUp[] = {
    "...22...", "..2222..", ".222222.", "22222222",
    "........", "........", "........", "........",
};

const char* const kTriDown[] = {
    "........", "........", "........", "........",
    "22222222", ".222222.", "..2222..", "...22...",
};

const char* const kDiag[] = {
    "2.......", "22......", ".22.....", "..22....",
    "...22...", "....22..", ".....22.", "......22",
};

const char* const kBlockBlue[] = {
    "44444444", "44444444", "44444444", "44444444",
    "44444444", "44444444", "44444444", "44444444",
};

const char* const kEndMark[] = {
    ".......4", ".......4", ".......4", ".......4",
};

const char* const kCursor[] = {
    "1111111.", "1111111.", "1111111.", ".11111..", "..111...", "...1....",
};

constexpr Art kArt[kSpriteCount] = {
    {kOilDrum, 16, 16},        // OilDrum
    {kRadar1, 16, 16},         // Radar1
    {kRadar2, 16, 16},         // Radar2
    {kRadar3, 16, 16},         // Radar3
    {kRadar4, 16, 16},         // Radar4
    {kRadar5, 16, 16},         // Radar5
    {kRocket1, 8, 16},         // Rocket1
    {kRocket2, 8, 16},         // Rocket2
    {kRocket3, 8, 16},         // Rocket3
    {kRocket4, 8, 16},         // Rocket4
    {kTower1, 16, 16},         // Tower1
    {kTower2, 16, 16},         // Tower2
    {kStar, 24, 23},           // Star
    {kExplosionWhite, 16, 16}, // ExplosionWhite
    {kPumpjack1, 16, 16},      // Pumpjack1
    {kPumpjack2, 16, 16},      // Pumpjack2
    {kShip, 24, 16},           // Ship
    {kObjectShip, 8, 8},       // ObjectShip
    {nullptr, 192, 1},         // MiscWide: the gauge line, drawn below
    {kExplosionSmall, 8, 8},   // ExplosionSmall
    {kExplosionRed, 16, 16},   // ExplosionRed
    {kBomb, 8, 12},            // Bomb
    {kShot, 24, 1},            // Shot
    {kFrame, 24, 8},           // Frame
    {kBlockGreen, 8, 8},       // BlockGreen
    {kTriUp, 8, 8},            // TriUp
    {kTriDown, 8, 8},          // TriDown
    {kDiag, 8, 8},             // Diag
    {kBlockBlue, 8, 8},        // BlockBlue
    {kEndMark, 8, 4},          // EndMark
    {kCursor, 8, 6},           // Cursor
};

}  // namespace

const char* sprite_name(SpriteId id) {
    for (const Entry& entry : kEntries) {
        if (entry.id == id) return entry.name;
    }
    return "?";
}

bool load_sprites(const MachineImage& image, SpriteSet& out, std::string& error) {
    for (const Entry& entry : kEntries) {
        std::vector<Block> blocks;
        if (!parse_sprite(image, entry.address, blocks)) {
            error = std::string("sprite ") + entry.name + " at " +
                    hex_address(entry.address) + " is not a sprite stream";
            return false;
        }
        render_sprite(blocks, out.get(entry.id));
    }
    return true;
}

void make_placeholder_sprites(SpriteSet& out) {
    for (std::size_t index = 0; index < kSpriteCount; ++index) {
        gfx::Sprite& sprite = out.sprites[index];
        const Art& art = kArt[index];
        sprite.width = art.width;
        sprite.height = art.height;
        sprite.pixels.assign(static_cast<std::size_t>(art.width) * art.height,
                             gfx::kSpriteTransparent);
        if (art.rows == nullptr) {
            // The menu's gauge line: transparent except the drawn part, as the
            // machine's own 192x1 sprite is.
            if (art.height == 1 && art.width == 192) {
                for (int x = 7; x < art.width; ++x) sprite.pixels[x] = 2;
            }
            continue;
        }
        for (int y = 0; y < art.height; ++y) {
            const char* row = art.rows[y];
            const int length = static_cast<int>(std::strlen(row));
            for (int x = 0; x < art.width && x < length; ++x) {
                const char pixel = row[x];
                if (pixel < '0' || pixel > '7') continue;
                sprite.pixels[static_cast<std::size_t>(y) * art.width + x] =
                    static_cast<std::uint8_t>(pixel - '0');
            }
        }
    }
}

}  // namespace pulsar::data
