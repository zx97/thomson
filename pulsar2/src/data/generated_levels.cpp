// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "data/generated_levels.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <ctime>
#include <vector>

namespace pulsar::data {
namespace {

// Small xorshift: fast, no dependencies, and a fixed seed reproduces a level
// exactly when a bug has to be chased.
struct Rng {
    std::uint32_t state;

    explicit Rng(std::uint32_t seed) : state(seed ? seed : 1) {}

    std::uint32_t next() {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return state;
    }

    int range(int low, int high) {
        return low + static_cast<int>(next() % static_cast<unsigned>(high - low + 1));
    }
};

constexpr int kScreen = 320;                 // one screen of terrain, in pixels
constexpr int kHeight = 200;
constexpr int kTop = 12;                     // never above the HUD
constexpr int kMinGap = 48;                  // narrowest corridor, still flyable
constexpr int kChamber = 520;                // the flower's wide chamber
// Level 1 of every group opens on one flat screen of open sky.  The player
// gets time to see the ship and the corridor before it starts moving.
constexpr int kIntro = 1 * kScreen;
constexpr std::uint8_t kLevelColours[9] = {5, 7, 2, 6, 7, 6, 2, 7, 5};

// A level is a sequence of open-sky mountains and caves of different widths,
// not one permanent tunnel.  "Open" has no ceiling; the caves keep a roof
// whose gap shrinks with the group.
enum class Terrain { Open, WideCave, MediumCave, NarrowCave };

int terrain_gap(Terrain terrain, int group) {
    switch (terrain) {
        case Terrain::WideCave:
            return std::max(96, 140 - 4 * group);
        case Terrain::MediumCave:
            return std::max(72, 100 - 2 * group);
        case Terrain::NarrowCave:
            return std::max(kMinGap, 64 - 2 * group);
        case Terrain::Open:
            break;
    }
    return 0;
}

// The ground has a shape of its own, independent of the open/cave sections:
// a city skyline, long mountain diagonals, or rectangular terraces.  The
// levels rotate through the three so the eye gets a different silhouette
// instead of a permanent sawtooth.
enum class GroundStyle { City, Mountains, Terraces };

struct Pit {
    int x = 0;          // pixel centre
    int row = 0;        // flat bottom (ground) or flat top (ceiling)
    bool ceiling = false;
};

GroundStyle ground_style(int local) {
    static const GroundStyle styles[9] = {
        GroundStyle::City,       // 1: skyline
        GroundStyle::Mountains,  // 2
        GroundStyle::Terraces,   // 3
        GroundStyle::Mountains,  // 4
        GroundStyle::Terraces,   // 5
        GroundStyle::Mountains,  // 6
        GroundStyle::Terraces,   // 7
        GroundStyle::City,       // 8: second skyline
        GroundStyle::Mountains,  // 9: open finale
    };
    return styles[local];
}

// Rectangular buildings: flat tops and vertical sides, with the next top kept
// within 36 px of the previous one so the wall is always climbable.
void fill_city(std::vector<std::int16_t>& ground, int begin, int end,
               int start_row, Rng& rng) {
    int row = start_row;
    int x = begin;
    while (x < end) {
        const int width = std::min(end - x, rng.range(30, 130));
        int top = rng.range(60, 182);
        top = std::clamp(top, row - 44, row + 44);
        top = std::clamp(top, 55, 184);
        if (top == row) {
            // Keep every building visibly different from the previous one.
            top = std::clamp(row + (row < 184 ? 6 : -6), 55, 184);
        }
        for (int i = 0; i < width; ++i) {
            ground[x + i] = static_cast<std::int16_t>(top);
        }
        row = top;
        x += width;
    }
}

// Long diagonals joined by short plateaus: a mountain profile, not a zigzag.
void fill_mountains(std::vector<std::int16_t>& ground, int begin, int end,
                    int start_row, Rng& rng) {
    int row = start_row;
    int x = begin;
    while (x < end) {
        // A random summit or valley, reached at one pixel per pixel, with a
        // short ledge.  The next target is drawn freely: peaks and troughs of
        // all heights instead of a regular zigzag.
        int target = rng.range(55, 190);
        if (std::abs(target - row) < 6) {
            target = std::clamp(row + (row < 186 ? 6 : -6), 55, 190);
        }
        while (x < end && row != target) {
            row += (row < target) ? 1 : -1;
            ground[x++] = static_cast<std::int16_t>(row);
        }
        const int plateau = std::min(end - x, rng.range(10, 50));
        for (int i = 0; i < plateau; ++i) {
            ground[x++] = static_cast<std::int16_t>(row);
        }
    }
}

// Rectangular terraces: wide flat platforms with small vertical steps, the
// direction changing now and then so it reads as a staircase, not a ramp.
void fill_terraces(std::vector<std::int16_t>& ground, int begin, int end,
                   int start_row, Rng& rng) {
    int row = start_row;
    int x = begin;
    int direction = rng.range(0, 1) ? 1 : -1;
    while (x < end) {
        const int width = std::min(end - x, rng.range(40, 150));
        int top = std::clamp(row + direction * rng.range(10, 34), 55, 184);
        if (top == row) {
            // At a bound the clamp can swallow the step; turn before filling
            // so two platforms never merge into a screen-long flat.
            direction = -direction;
            top = std::clamp(row + direction * rng.range(10, 34), 55, 184);
        }
        for (int i = 0; i < width; ++i) {
            ground[x + i] = static_cast<std::int16_t>(top);
        }
        row = top;
        x += width;
        if (rng.range(0, 3) == 0) direction = -direction;
    }
}

void fill_terrain(std::vector<Terrain>& styles, int begin, int end,
                  Terrain terrain) {
    begin = std::clamp(begin, 0, static_cast<int>(styles.size()));
    end = std::clamp(end, 0, static_cast<int>(styles.size()));
    for (int x = begin; x < end; ++x) styles[x] = terrain;
}

// Mostly open mountains, with one or two caves per level.  Level 1 is the
// open city skyline, level 5 keeps a narrow screen before its flower chamber,
// and level 9 is entirely open for the starfield.  The short sections are
// deliberately varied so the eye and the hands get a different shape every
// screen or two.
std::vector<Terrain> level_terrains(int local, int group, Rng& rng, int first,
                                    int width) {
    (void)group;
    std::vector<Terrain> styles(width, Terrain::Open);
    int x = first;
    const auto add = [&](Terrain terrain, int length) {
        const int end = std::min(width, x + std::max(0, length));
        fill_terrain(styles, x, end, terrain);
        x = end;
    };

    if (local == 0 || local == 8) {
        // Only the first city and the final starfield are open sky.
        fill_terrain(styles, first, width, Terrain::Open);
        return styles;
    }
    if (local == 4) {
        // Level 5 is one long cave ending in the flower chamber; the last
        // screen before it is narrow so the boss stays in the chamber.
        const int pre_chamber = width - kChamber;
        add(Terrain::WideCave, rng.range(2 * kScreen, 3 * kScreen));
        while (x < pre_chamber) {
            const int pick = rng.range(0, 9);
            add(pick < 5 ? Terrain::WideCave
                         : (pick < 8 ? Terrain::MediumCave
                                     : Terrain::NarrowCave),
                rng.range(1 * kScreen, 2 * kScreen));
        }
        fill_terrain(styles, std::max(first, pre_chamber - kScreen),
                     pre_chamber, Terrain::NarrowCave);
        return styles;
    }

    // Levels 2-8 are under a roof from end to end; the width changes from
    // wide to medium and narrow, with the tight gates added by the profile.
    add(Terrain::WideCave, rng.range(2 * kScreen, 3 * kScreen));
    while (x < width) {
        const int pick = rng.range(0, 9);
        add(pick < 5 ? Terrain::WideCave
                     : (pick < 8 ? Terrain::MediumCave
                                 : Terrain::NarrowCave),
            rng.range(1 * kScreen, 2 * kScreen));
    }
    return styles;
}

// The ground follows a shape of its own: a city skyline (flat tops, vertical
// sides), long mountain diagonals joined by plateaus, or rectangular
// terraces.  The ship climbs 1.4 px/tick against 0.96 px/tick of scroll, so a
// one-pixel diagonal is always followable; a city or terrace wall is visible
// on the right of the screen long before it arrives, and its step is kept
// under 36 px so it can be climbed.
//
// The ceiling is a state: it appears at the top of the play area when a cave
// starts, follows the cave's gap, and climbs back to the top when the cave
// ends.  Moving it at most one pixel per pixel keeps every transition
// flyable, and `ground - kMinGap` is a hard floor so the corridor never
// closes below the ship.
//
// Every level but the first of a group and the sixth opens with the last
// screen of the one before; the ground starts after that screen at the row
// where the previous level ended, and the roof starts at the copied ceiling,
// so the seam is continuous instead of a wall.
void generate_profile(int local, int group, Rng& rng, int start_row,
                      const std::vector<std::int16_t>& previous_ground,
                      const std::vector<std::int16_t>& previous_ceiling,
                      std::vector<std::int16_t>& ground,
                      std::vector<std::int16_t>& ceiling,
                      std::vector<Pit>& pits) {
    pits.clear();
    const int width = 2400 + rng.range(0, 800);
    ground.assign(width, 0);
    ceiling.assign(width, 0);

    int first = 0;
    int row = 0;
    if (local == 0) {
        // Level 1 of every group opens on flat ground and open sky for one
        // screen.  Without it the player started inside a diagonal cave and
        // died before understanding what moved.
        const int intro_row = rng.range(140, 160);
        for (int x = 0; x < kIntro; ++x) {
            ground[x] = static_cast<std::int16_t>(intro_row);
            ceiling[x] = -1;
        }
        row = intro_row;
        first = kIntro;
    } else if (local != 5 && local != 8 &&
               previous_ground.size() >= static_cast<std::size_t>(kScreen) &&
               previous_ceiling.size() >= static_cast<std::size_t>(kScreen)) {
        std::copy(previous_ground.end() - kScreen, previous_ground.end(),
                  ground.begin());
        std::copy(previous_ceiling.end() - kScreen, previous_ceiling.end(),
                  ceiling.begin());
        first = kScreen;
    }

    const std::vector<Terrain> styles =
        level_terrains(local, group, rng, first, width);
    if (local != 0) row = std::clamp(start_row, 78, 178);

    switch (ground_style(local)) {
        case GroundStyle::City:
            fill_city(ground, first, width, row, rng);
            break;
        case GroundStyle::Mountains:
            fill_mountains(ground, first, width, row, rng);
            break;
        case GroundStyle::Terraces:
            fill_terraces(ground, first, width, row, rng);
            break;
    }

    // Tight gates: a wall to climb (city/terraces) or a roof that descends
    // (mountains), with a 48-56 px gap.  Three at first, up to five in later
    // groups; the player has to slow down/climb/dive, sometimes back up.
    std::vector<int> gate_gap(width, 0);
    const int usable_end = (local == 4) ? width - kChamber : width;
    if (local != 0 && local != 8) {
        const int usable = std::max(1, usable_end - first);
        const int gate_count = std::min(5, 3 + group / 2);
        for (int g = 0; g < gate_count; ++g) {
            const int length = rng.range(100, 150);
            // Level 2 gets its first gate near the beginning, like the
            // original's first ceiling squeeze.
            const int percent = (local == 1 && g == 0)
                                    ? 15
                                    : (g + 1) * 100 / (gate_count + 1);
            int begin = first + usable * percent / 100 - length / 2;
            begin = std::clamp(begin, first,
                               std::max(first, usable_end - length));
            const int end = std::min(usable_end, begin + length);
            const int gap = std::max(48, 54 - group);
            if (ground_style(local) != GroundStyle::Mountains) {
                const int base = ground[begin];
                const int top = std::clamp(
                    base - rng.range(24, 36), 55, 184);
                for (int x = begin; x < end; ++x) ground[x] = top;
            }
            for (int x = begin; x < end; ++x) gate_gap[x] = gap;
        }
    }

    // The roof starts where the copied screen left it; -1 is open sky.
    int roof = -1;
    if (first > 0 && ceiling[first - 1] >= 0) roof = ceiling[first - 1];
    int gap_bias = 0;
    int gap_bias_goal = 0;

    for (int x = first; x < width; ++x) {
        const Terrain terrain = styles[x];
        if (x % 160 == 0) gap_bias_goal = rng.range(-14, 14);
        if ((x & 1) == 0) {
            if (gap_bias < gap_bias_goal) ++gap_bias;
            else if (gap_bias > gap_bias_goal) --gap_bias;
        }
        const int base_gap =
            (terrain == Terrain::Open) ? 0 : terrain_gap(terrain, group);
        int gap = std::clamp(base_gap + gap_bias, kMinGap, 160);
        if (gate_gap[x] > 0) gap = gate_gap[x];
        const int desired =
            (terrain == Terrain::Open)
                ? -1
                : std::max(kTop, ground[x] - gap);
        if (desired < 0) {
            if (roof < 0) {
                ceiling[x] = -1;
            } else {
                roof = std::max(kTop, roof - 1);
                ceiling[x] = (roof > kTop)
                                 ? static_cast<std::int16_t>(roof)
                                 : static_cast<std::int16_t>(-1);
            }
        } else {
            if (roof < 0) roof = kTop;
            if (roof < desired) roof = std::min(desired, roof + 1);
            else if (roof > desired) roof = std::max(desired, roof - 1);
            roof = std::min(roof, ground[x] - kMinGap);
            roof = std::max(roof, kTop);
            ceiling[x] = static_cast<std::int16_t>(roof);
        }
    }

    // Pits: deep flat-bottomed holes in the ground (or recesses in the roof)
    // holding launchers.  Three to five in a row, so the player meets a
    // series of hidden rockets and has to fly over the holes or shoot into
    // them.  Ground pits are used where the floor is a city/terrace; ceiling
    // pits anywhere there is a roof.
    const bool has_roof = (local != 0 && local != 8);
    const int pit_usable = std::max(1, usable_end - first);
    const auto clear_of_gate = [&](int start, int length) {
        for (int k = 0; k < length; ++k) {
            if (gate_gap[start + k] > 0) return false;
        }
        return true;
    };
    const auto add_ground_pits = [&](int members) {
        int x = first + pit_usable * 35 / 100 - members * 40;
        for (int i = 0; i < members; ++i) {
            const int width = rng.range(30, 60);
            if (x < first || x + width >= usable_end) break;
            if (!clear_of_gate(x, width)) {
                x += width + rng.range(20, 40);
                continue;
            }
            const int base = ground[x > first ? x - 1 : x];
            const int bottom = std::min(184, base + rng.range(20, 40));
            for (int k = 0; k < width; ++k) {
                ground[x + k] = static_cast<std::int16_t>(bottom);
            }
            Pit pit;
            pit.x = x + width / 2;
            pit.row = bottom;
            pit.ceiling = false;
            pits.push_back(pit);
            x += width + rng.range(20, 40);
        }
    };
    const auto add_ceiling_pits = [&](int members) {
        int x = first + pit_usable * 65 / 100 - members * 40;
        for (int i = 0; i < members; ++i) {
            const int width = rng.range(30, 60);
            if (x < first || x + width >= usable_end) break;
            if (!clear_of_gate(x, width)) {
                x += width + rng.range(20, 40);
                continue;
            }
            const int base = ceiling[x > first ? x - 1 : x];
            if (base < 0) break;
            const int top = std::max(kTop, base - rng.range(20, 40));
            for (int k = 0; k < width; ++k) {
                ceiling[x + k] = static_cast<std::int16_t>(top);
            }
            Pit pit;
            pit.x = x + width / 2;
            pit.row = top;
            pit.ceiling = true;
            pits.push_back(pit);
            x += width + rng.range(20, 40);
        }
    };
    if (has_roof) add_ceiling_pits(rng.range(3, 4));
    if (ground_style(local) != GroundStyle::Mountains) {
        add_ground_pits(rng.range(3, 5));
    }

    if (local == 4) {
        // The flower's chamber: the game looks for a run at least 60 rows
        // high and parks the boss there; the level ends when it is shot.
        const int begin = width - kChamber;
        // Long enough that neither edge moves more than one pixel per pixel,
        // so the entry into the chamber is never a wall.
        const int ramp = std::max({80, std::abs(172 - ground[begin - 1]),
                                   std::abs(92 - ceiling[begin - 1])});
        for (int x = begin; x < width; ++x) {
            const int step = std::min(ramp, x - begin);
            const int floor_row = ground[begin - 1] +
                                  (172 - ground[begin - 1]) * step / ramp;
            const int roof_row = ceiling[begin - 1] +
                                 (92 - ceiling[begin - 1]) * step / ramp;
            ground[x] = static_cast<std::int16_t>(floor_row);
            ceiling[x] = static_cast<std::int16_t>(roof_row);
        }
    }
}

// More objects, and more launchers, as the groups go by.
void place_objects(int local, int group, Rng& rng, int width,
                   ObjectRecord* out, int& count,
                   const std::vector<Pit>& pits) {
    // No object in level 1's open-sky intro: it is a breather, and a launcher
    // there would shoot a ship that has not started moving yet.  Every other
    // level starts its first object on the copied opening screen, which used
    // to be empty.
    const int first = local == 0 ? kIntro + 40
                                 : ((local == 5 || local == 8) ? 40 : kScreen);
    const int last = width - (local == 4 ? kChamber + 40 : 160);
    // Dense enough that no screen is empty: an object every 100-160 px at
    // first (70-100 later), a launcher at least every 160 px and a third of
    // the other slots, with the static scenery between them.
    const int spacing_low = std::max(70, 100 - 4 * group);
    const int spacing_high = std::max(100, 160 - 6 * group);
    int last_launcher = -1000;
    for (int x = first; x < last; x += rng.range(spacing_low, spacing_high)) {
        ObjectRecord record;
        const int pick = rng.range(0, 9);
        const bool launcher = (x - last_launcher >= 160) || pick >= 7;
        if (launcher) {
            record.type = 2;                    // ground launcher
            if (group > 0 && rng.range(0, 1) == 0) {
                record.type = 4;                // ceiling launcher in a cave
            }
            last_launcher = x;
        } else if (pick < 2) {
            record.type = 0;                    // storage tank
        } else if (pick < 5) {
            record.type = 1;                    // radar dish
        } else if (pick < 6) {
            record.type = 3;                    // derrick
        } else {
            record.type = 7;                    // pumpjack
        }
        record.variant = static_cast<std::uint8_t>(rng.range(1, 22));
        record.column = static_cast<std::uint16_t>(x / 8);
        out[count++] = record;
    }
    // Two or three grouped attacks: four to six objects close together,
    // mostly launchers.  These are the memorable passages — several rockets
    // rise at once and the player has to shoot or dodge.
    static constexpr int kClusterPercent[4] = {8, 35, 62, 88};
    const int clusters = local == 4 ? 2 : 3;
    for (int c = 0; c < clusters; ++c) {
        const int centre =
            first + (last - first) * kClusterPercent[c] / 100;
        const int jitter = rng.range(-40, 40);
        int x = std::clamp(centre + jitter, first,
                           std::max(first, last - 160));
        const int members = rng.range(4, 6);
        for (int i = 0; i < members && x < last; ++i) {
            ObjectRecord record;
            if (rng.range(0, 9) < 7) {
                record.type = 2;                // ground launcher
                if (group > 0 && rng.range(0, 1) == 0) {
                    record.type = 4;            // ceiling launcher
                }
            } else {
                const int pick = rng.range(0, 3);
                record.type = pick == 0 ? 0 : (pick == 1 ? 1 : 3);
            }
            record.variant = static_cast<std::uint8_t>(rng.range(1, 22));
            record.column = static_cast<std::uint16_t>(x / 8);
            out[count++] = record;
            x += rng.range(20, 40);
        }
    }
    for (const Pit& pit : pits) {
        ObjectRecord record;
        record.type = pit.ceiling ? 4 : 2;
        if (pit.ceiling) {
            // Put the authored row near the roof so the game hangs this
            // launcher from the pit's flat top.
            record.variant = static_cast<std::uint8_t>(
                std::clamp(24 - (pit.row + 1) / 8, 1, 22));
        } else {
            record.variant = static_cast<std::uint8_t>(rng.range(1, 22));
        }
        record.column = static_cast<std::uint16_t>(pit.x / 8);
        out[count++] = record;
    }
    if (local == 4) {
        // The last two screens before the flower are a missile barrage: many
        // launchers, on the ground and under the ceiling, protecting the
        // flower.  There is room to shoot them and pass; the flower stays the
        // only way to end the level.
        const int barrier_end = last;
        const int barrier_start = std::max(first, barrier_end - 2 * kScreen);
        int x = barrier_start;
        while (x < barrier_end) {
            ObjectRecord record;
            record.type = rng.range(0, 1) ? 2 : 4;
            record.variant = static_cast<std::uint8_t>(rng.range(1, 22));
            record.column = static_cast<std::uint16_t>(x / 8);
            out[count++] = record;
            x += rng.range(30, 50);
        }
        // The flower, inside the chamber; the game centres it on the widest
        // run, so this column only has to be in the chamber.
        ObjectRecord flower;
        flower.type = 5;
        flower.variant = 12;
        flower.column = static_cast<std::uint16_t>((width - kChamber / 2) / 8);
        out[count++] = flower;
    }
}

// Append one group of nine levels.  The group's difficulty grows with
// `generation.group`: a narrower corridor, objects closer together and more
// launchers, always within what the ship can fly through.
void append_group(GameData& out) {
    const int group = out.generation.group;
    Rng rng(out.generation.seed + 0x9e3779b9U * static_cast<unsigned>(group + 1));
    if (!out.generation.keep_graphics) {
        make_placeholder_sprites(out.sprites);
        out.text = ScreenText{};
    }
    out.fixture = false;
    out.generated = true;

    std::vector<std::int16_t> previous_ground;
    std::vector<std::int16_t> previous_ceiling;
    const std::size_t first_level = out.levels.size();
    out.levels.resize(first_level + 9);
    for (int local = 0; local < 9; ++local) {
        const int start_row =
            previous_ground.empty()
                ? rng.range(110, 150)
                : static_cast<int>(previous_ground.back());
        std::vector<std::int16_t> ground;
        std::vector<std::int16_t> ceiling;
        std::vector<Pit> pits;
        generate_profile(local, group, rng, start_row, previous_ground,
                         previous_ceiling, ground, ceiling, pits);
        previous_ground = ground;
        previous_ceiling = ceiling;

        LevelData& data = out.levels[first_level + local];
        data.colour = kLevelColours[local];
        data.height = kHeight;
        data.width = static_cast<std::uint16_t>(ground.size());
        data.close_end = local == 4;
        data.start_column = 0;
        data.copied_opening =
            (local != 0 && local != 5 && local != 8)
                ? static_cast<std::uint16_t>(kScreen)
                : 0;
        data.ground = ground;
        data.ceiling = ceiling;
        data.objects.clear();
        ObjectRecord records[128];
        int count = 0;
        place_objects(local, group, rng, data.width, records, count, pits);
        data.objects.assign(records, records + count);
        rasterise_level(data);
    }
    ++out.generation.group;
}

}  // namespace

void generate_game_data(GameData& out, std::uint32_t seed,
                        bool keep_graphics) {
    if (seed == 0) seed = static_cast<std::uint32_t>(std::time(nullptr));
    out.generation.active = true;
    out.generation.seed = seed;
    out.generation.group = 0;
    out.generation.keep_graphics = keep_graphics;
    out.levels.clear();
    append_group(out);
}

void append_generated_group(GameData& out) {
    if (!out.generation.active) return;
    append_group(out);
}

namespace {

// 32 unambiguous characters (no I, O, 0 or 1).
constexpr char kCodeAlphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";

}  // namespace

std::string seed_code(std::uint32_t seed) {
    std::string code(7, 'A');
    for (int index = 0; index < 7; ++index) {
        code[static_cast<std::size_t>(index)] =
            kCodeAlphabet[(seed >> (5 * index)) & 31];
    }
    return code;
}

bool parse_seed_code(const std::string& text, std::uint32_t& seed) {
    std::uint32_t value = 0;
    int count = 0;
    for (char raw : text) {
        if (raw == ' ' || raw == '-') continue;
        const char c = static_cast<char>(
            std::toupper(static_cast<unsigned char>(raw)));
        const char* at = std::strchr(kCodeAlphabet, c);
        if (at == nullptr || count >= 7) return false;
        value |= static_cast<std::uint32_t>(at - kCodeAlphabet)
                 << (5 * count);
        ++count;
    }
    if (count != 7) return false;
    seed = value;
    return true;
}

}  // namespace pulsar::data
