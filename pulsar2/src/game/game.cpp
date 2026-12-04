// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "game/game.h"
#include "i18n.h"

#include <cctype>
#include <cstring>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "assets/assets.h"
#include "game/screens.h"
#include "gfx/screen.h"

namespace pulsar::game {

namespace {
// Controlled by set_debug_messages(): the play modes keep stderr silent.
bool debug_messages = false;
}  // namespace

void set_debug_messages(bool on) { debug_messages = on; }

using gfx::Frame;

namespace {

// ---- sprites -------------------------------------------------------------
// Every shape below is decoded from the game binary by tools/sprites.py: the
// sprite routine at $A255 consumes a stream of (pen, width, height, bitmap) blocks,
// and the addresses used here are the ones the game loads into X before
// calling it.  No shape is redrawn by hand.

constexpr int kTerrainScale = 8;   // pixels per game column
constexpr float kShipHalfWidth = 12.0f;  // sprite is 24 px wide

// The recording fixes the pace: level 1 lasts 62 s for 2999 pixels, level 2
// 67 s for 2956, i.e. about 6 terrain columns (48 pixels) per second.
constexpr float kPixelsPerTick = 6.0f * kTerrainScale * 0.020f;
constexpr int kMinGap = 48;         // keep the corridor flyable
constexpr int kTopMargin = 20;      // below the HUD: the play area starts there

}  // namespace

Game::Game(const data::GameData& data) : data_(&data) {
    for (auto& s : stars_) {
        s[0] = std::rand() % 320;
        s[1] = 16 + std::rand() % 184;
    }
    load_level();
}

// ---- terrain -------------------------------------------------------------

void Game::load_level() {
    // The level data is loaded from the platform-independent pack, one row
    // per pixel column.  Nothing here knows how the terrain was captured.
    const data::LevelData& level = data_->levels[level_];

    edge_colour_ = level.colour;
    has_ceiling_ = std::any_of(level.ceiling.begin(), level.ceiling.end(),
                               [](std::int16_t row) { return row >= 0; });

    const int columns = static_cast<int>(level.ground.size());
    ground_ = level.ground;
    // The captured strips already overlap at the level seams: the first
    // columns of a level are the last ones of the previous level, so the
    // image is continuous without an artificial vertical shift.
    ceiling_.assign(columns, 0);
    if (has_ceiling_) {
        for (int i = 0; i < columns; ++i) {
            const int row = level.ceiling[i % level.ceiling.size()];
            // The ceiling may reach the top of the play area: clamping it to
            // kTopMargin lifted a cliff that starts at row 0 into a line
            // floating under the HUD.
            ceiling_[i] = (row < 0)
                              ? -1
                              : static_cast<std::int16_t>(std::clamp(
                                    row, 0,
                                    std::max(0, ground_[i] - kMinGap)));
        }
    }

    // The level ends when its last column reaches the right edge of the
    // screen, so the final screenful is still full.  Scrolling a whole
    // screen further would show a widening black band, which is what the
    // duplicated opening screen used to hide.
    level_length_ = columns > std::max(1, Frame::kWidth)
                        ? columns - Frame::kWidth
                        : columns;
    level_done_at_ = 0;

    // The object columns are global game columns; the descriptor's ptr4 is
    // the global column where this level starts.  Subtracting it puts every
    // object at its real local position, instead of clustering them at the
    // left or pushing them off the right.
    // The final boss (the flower's star) belongs inside the last wide chamber:
    // centred horizontally, halfway between its ceiling and floor, so the
    // player has to aim at it.  The binary column puts it on the ground one
    // screen before the chamber, which reads as a different object.
    int ball_left = -1;
    int ball_right = -1;
    int run_left = -1;
    int run_right = -1;
    for (int i = 0; i < columns; ++i) {
        // The corridor is clamped to kMinGap (48); the chamber is wider.
        const bool wide = ground_[i] >= 0 && ceiling_[i] >= 0
                          && ground_[i] - ceiling_[i] >= 60;
        if (wide) {
            if (run_left < 0) run_left = i;
            run_right = i;
        } else if (run_left >= 0) {
            ball_left = run_left;
            ball_right = run_right;
            run_left = -1;
        }
    }
    if (run_left >= 0) {
        ball_left = run_left;
        ball_right = run_right;
    }

    radars_.clear();
    for (const auto& record : level.objects) {
        const int local_column = static_cast<int>(record.column) - level.start_column;
        const int pixel_x = local_column * kTerrainScale;
        // The opening screen repeats the previous level's last screen: its
        // objects were already passed and must not pop into view here.
        if (pixel_x < 0 || pixel_x >= columns ||
            pixel_x < static_cast<int>(level.copied_opening)) {
            continue;
        }
        Radar object;
        object.world_x = static_cast<float>(pixel_x);
        if (record.type == 5 && ball_left >= 0) {
            const int ball_x = (ball_left + ball_right) / 2;
            object.world_x = static_cast<float>(ball_x);
            // The star is 23 pixels tall: its bottom row is the chamber's
            // centre plus half the sprite, so the sprite is centred.
            object.y = (ceiling_at(ball_x) + ground_at(ball_x)) / 2 + 11;
            object.ceiling = false;
            object.kind = 5;
            object.visible_ticks = 0;
            radars_.push_back(object);
            continue;
        }
        // The descriptor's second byte gives the row the author placed the
        // object on: (24 - variant) * 8 - 1.  It is only an orientation hint:
        // the object is stood on the real edge, with no floating.
        const int authored = (24 - static_cast<int>(record.variant)) * 8 - 1;
        // Width of the sprite, so its centre is the column the author used.
        const int half = (record.type == 2 || record.type == 4) ? 4 : 8;
        const int centre_x = pixel_x + half;
        const int floor_y = ground_at(centre_x);
        const int roof_y = has_ceiling_ ? ceiling_at(centre_x) : -1;
        // Only the upside-down rocket (type 4) may hang from the ceiling.
        // Radars, fuel drums, towers and oil wells are always on the ground.
        bool ceiling_object = false;
        if (record.type == 4 && roof_y >= 0 &&
            std::abs(authored - roof_y) < std::abs(authored - floor_y)) {
            ceiling_object = true;
        }
        object.y = ceiling_object ? roof_y : floor_y;
        object.ceiling = ceiling_object;
        object.kind = record.type;
        object.visible_ticks = 0;
        radars_.push_back(object);
    }

    // Difficulty adds launchers, evenly spread through the level.  The easy
    // setting keeps the original's own enemies, so a run is never empty.
    if (difficulty_ > 1) {
        // Generated levels get more bonus launchers: terrain alone is not
        // the game, shooting and dodging rockets is.
        const int extra = (difficulty_ - 1) * (data_->generated ? 4 : 2);
        const int first = 420;
        const int last = std::max(first + 1, columns - 640);
        for (int i = 0; i < extra; ++i) {
            const int x = first + (last - first) * (i + 1) / (extra + 1);
            if (x <= 0 || x >= columns) continue;
            Radar object;
            object.world_x = static_cast<float>(x);
            object.y = ground_at(x);
            object.ceiling = false;
            object.kind = 2;             // a rocket standing on its pad
            object.visible_ticks = 0;
            radars_.push_back(object);
        }
    }

    // Level 5 ends on the big flower at the end of the level: shooting it is
    // what closes the level, the scroll alone does not.
    boss_index_ = -1;
    for (int i = 0; i < static_cast<int>(radars_.size()); ++i) {
        if (radars_[i].kind == 5) {
            boss_index_ = i;
            break;
        }
    }

    scroll_ = 0.0f;
    scroll_speed_ = kPixelsPerTick;
    // The hardest settings walk a little faster, the world itself unchanged.
    if (difficulty_ > 6) {
        scroll_speed_ *= 1.0f + 0.05f * static_cast<float>(difficulty_ - 6);
    }
    // The starfield marks the open sky of a world's last stretch: the ninth
    // level of the binary, or the ninth level of every generated group.  A
    // roofed level has no sky, so it draws no stars (they would sit inside the
    // corridor and read as enemy fire).
    const bool last_of_world = data_->generated
                                   ? ((level_ % kLevels) == kLevels - 1)
                                   : (level_ == kLevels - 1);
    starfield_ = last_of_world && !has_ceiling_;
    banner_ = 70;                       // "ETAPE n" while the level opens
}

void Game::debug_enter_level(int zero_based) {
    level_ = std::clamp(zero_based, 0,
                        static_cast<int>(data_->levels.size()) - 1);
    load_level();
    reset_play();
    lives_ = 5;           // a capture/test run needs room for its mistakes
    banner_ = 0;          // a capture must not carry the opening banner
    state_ = State::Playing;
    ship_.alive = true;
    respawn_ = 0;
    level_done_at_ = 0;
}

int Game::ground_at(int pixel_x) const {
    // A finite level: outside the strip, clamp to the first/last column.
    // Wrapping turned the last 60 pixels into a false wall from column 0.
    const int n = static_cast<int>(ground_.size());
    if (n == 0) return Frame::kHeight - 1;
    int column = pixel_x;
    if (column < 0) column = 0;
    if (column >= n) column = n - 1;
    return ground_[column];
}

int Game::ceiling_at(int pixel_x) const {
    if (!has_ceiling_) return 0;
    const int n = static_cast<int>(ceiling_.size());
    if (n == 0) return 0;
    int column = pixel_x;
    if (column < 0) column = 0;
    if (column >= n) column = n - 1;
    return ceiling_[column];
}

float Game::safe_ship_y(int column) const {
    const int floor_y = ground_at(column);
    const int roof_y = has_ceiling_ ? ceiling_at(column) : -1;
    if (roof_y < 0 && data_->generated) {
        // A generated level opens on flat open sky.  Start low, just above
        // the ground, so the roof that slides in later is already above the
        // ship instead of dropping on it.
        return std::clamp(static_cast<float>(floor_y) - 28.0f,
                          static_cast<float>(kTopMargin) + 12.0f,
                          static_cast<float>(floor_y) - 16.0f);
    }
    float top = (roof_y >= 0) ? static_cast<float>(roof_y) + 10.0f
                              : static_cast<float>(kTopMargin);
    float bottom = static_cast<float>(floor_y) - 8.0f;
    if (bottom - top < 16.0f) {
        const float middle = (top + bottom) * 0.5f;
        top = middle - 8.0f;
        bottom = middle + 8.0f;
    }
    return std::clamp((top + bottom) * 0.5f, top + 4.0f, bottom - 4.0f);
}

// ---- game flow -----------------------------------------------------------

void Game::start_game() {
    for (int i = 0; i < 2; ++i) {
        lives_of_[i] = 5;        // the original shows five ship icons
        score_of_[i] = 0;
    }
    player_ = 0;
    score_ = 0;
    lives_ = lives_of_[0];
    level_ = start_level_ - 1;   // level 1 unless a test asks otherwise
    difficulty_ = std::clamp(difficulty_, 1, 9);
    // A run with infinite lives is never recorded, whether it comes from the
    // practice mode or from the debug switch.
    score_eligible_ = !training_ && !infinite_lives_;
    victory_ = false;
    carry_ground_ = -1;          // a new game starts its own world
    load_level();
    reset_play();
    // A generated level starts its tube immediately; one second of rest gives
    // the player time to see where it is before the corridor starts moving.
    if (data_->generated) intro_hold_ = 60;
    state_ = State::Playing;
}

// The two players share the world: the turn passes on every lost life, as on
// the machine, and each keeps its own score and lives.
void Game::set_start_level(int level) {
    start_level_ =
        std::clamp(level, 1, static_cast<int>(data_->levels.size()));
}

void Game::start_demo() {
    demo_ = true;
    training_ = false;
    difficulty_ = 5;
    start_game();
    score_eligible_ = false;   // a demo never writes the table
    idle_ticks_ = 0;
}

void Game::switch_player() {
    if (players_ != 2) return;
    score_of_[player_] = score_;
    lives_of_[player_] = lives_;
    player_ = 1 - player_;
    score_ = score_of_[player_];
    lives_ = lives_of_[player_];
}

void Game::end_run(bool victory) {
    if (demo_) {
        demo_ = false;
        state_ = State::Title;
        level_ = 0;
        load_level();
        ticks_ = 0;
        return;
    }
    victory_ = victory;
    score_of_[player_] = score_;
    lives_of_[player_] = lives_;
    if (score_eligible_ && score_qualifies(score_)) {
        begin_name_entry();
        return;
    }
    state_ = victory ? State::Victory : State::GameOver;
    ticks_ = 0;
}

bool Game::score_qualifies(int score) const {
    if (score <= 0) return false;
    for (const auto& entry : highscores_) {
        if (entry.name[0] == '\0') return true;   // a free line
    }
    return score > highscores_[kHighScoreCount - 1].score;
}

void Game::begin_name_entry() {
    name_length_ = 0;
    name_entry_[0] = '\0';
    state_ = State::NameEntry;
    ticks_ = 0;
}

void Game::insert_score(const char* name, int score) {
    int at = kHighScoreCount - 1;
    while (at > 0 && highscores_[at - 1].score < score) --at;
    for (int i = kHighScoreCount - 1; i > at; --i) highscores_[i] = highscores_[i - 1];
    std::snprintf(highscores_[at].name, sizeof(highscores_[at].name), "%s", name);
    highscores_[at].score = score;
}

void Game::confirm_name() {
    insert_score(name_entry_, score_);
    scores_dirty_ = true;
    scores_return_ = State::Title;
    state_ = State::HighScores;
    ticks_ = 0;
    sound(2);
}

void Game::reset_play() {
    for (auto& rocket : rockets_) rocket = Rocket{};
    for (auto& shot : shots_) shot = Shot{};
    for (auto& boom : booms_) boom = Boom{};
    for (auto& radar : radars_) {
        radar.alive = true;
        radar.visible_ticks = 0;
    }
    ship_.x = 48.0f;
    ship_.y = safe_ship_y(static_cast<int>(scroll_ + ship_.x + kShipHalfWidth));
    ship_.alive = true;
    shot_cooldown_ = 0;
    death_timer_ = 0;
    respawn_ = 0;
    invuln_ticks_ = 60;
    death_notice_ = 0;
    death_cause_ = nullptr;
    ship_boom_ = 0;
}

void Game::add_score(int points) {
    score_ += points;
    if (score_ > best_) best_ = score_;
}

// A rocket object (type 2 on the ground, type 4 under the ceiling) takes off.
//
// It leaves from the exact place it was drawn: the launcher is the rocket, so
// nothing ever appears away from a visible craft.  As on the machine the
// take-off is vertical: the rocket climbs off the ground (or dives off the
// ceiling) straight up in the world, and only the scroll moves it sideways on
// screen.  `rockets_lateral_` keeps the aiming/tracking variant as an option.
void Game::launch_rocket(Radar& object) {
    for (auto& rocket : rockets_) {
        if (rocket.active) continue;
        const float x = object.world_x - scroll_ + 4.0f;   // 8 px wide sprite
        const float y = static_cast<float>(object.y) +
                        (object.ceiling ? 8.0f : -8.0f);
        const float speed = 1.0f + 0.04f * static_cast<float>(level_);
        rocket.x = x;
        rocket.y = y;
        rocket.vx = 0.0f;
        rocket.vy = object.ceiling ? speed : -speed;
        if (rockets_lateral_) {
            // Optional behaviour: aim at the ship and track it.
            float dx = (ship_.x + kShipHalfWidth) - x;
            float dy = ship_.y - y;
            const float length = std::sqrt(dx * dx + dy * dy);
            if (length > 1.0f) {
                dx /= length;
                dy /= length;
            } else {
                dx = 0.0f;
                dy = object.ceiling ? 1.0f : -1.0f;
            }
            rocket.vx = dx * speed * 0.35f;
            rocket.vy = dy * speed;
            if (!object.ceiling && rocket.vy > -0.3f) rocket.vy = -0.3f;
            if (object.ceiling && rocket.vy < 0.3f) rocket.vy = 0.3f;
        }
        rocket.active = true;
        rocket.arming = 0;
        object.alive = false;          // it is the flying rocket from now on
        if (debug_messages) {
            std::fprintf(stderr,
                         "launch: kind %u at %.0f,%.0f -> ship %.0f,%.0f%s\n",
                         object.kind, rocket.x, rocket.y, ship_.x, ship_.y,
                         rockets_lateral_ ? " (lateral)" : "");
        }
        sound(3);
        return;
    }
}

void Game::update_playing(const Input& input) {
    ++ticks_;
    if (boss_boom_ > 0) {
        // Slow motion: the world is frozen while the flower goes up in
        // bursts, the ship can still be flown.
        if (boss_boom_ % 10 == 0) {
            for (auto& boom : booms_) {
                if (boom.ttl > 0) continue;
                boom.x = boss_x_ + static_cast<float>((ticks_ * 7) % 19) - 9.0f;
                boom.y = boss_y_ + static_cast<float>((ticks_ * 5) % 15) - 7.0f;
                boom.ttl = 18;
                break;
            }
        }
        if (--boss_boom_ == 0) {
            scroll_ = static_cast<float>(level_length_);   // the level is over
        }
    } else if (intro_hold_ > 0) {
        --intro_hold_;             // a beat before the new level starts moving
    } else {
        scroll_ += scroll_speed_;
    }
    // The flower keeps the level open: the scroll stops with it on screen
    // until the player destroys it.  Once it is gone the level is over: the
    // chamber behind it is closed, and carrying on would fly into its wall.
    if (boss_index_ >= 0 && boss_index_ < static_cast<int>(radars_.size())) {
        if (radars_[boss_index_].alive) {
            const float limit =
                std::max(0.0f, radars_[boss_index_].world_x - 160.0f);
            if (scroll_ > limit) scroll_ = limit;
        } else {
            const Radar& flower = radars_[boss_index_];
            boss_x_ = flower.world_x - scroll_ + 12.0f;
            boss_y_ = static_cast<float>(flower.y);
            boss_index_ = -1;
            boss_boom_ = 120;      // two seconds at sixty ticks a second
        }
    }
    if (invuln_ticks_ > 0) --invuln_ticks_;
    if (death_notice_ > 0) --death_notice_;
    if (ship_boom_ > 0) --ship_boom_;

    if (respawn_ > 0) {
        if (--respawn_ == 0) {
            ship_.alive = true;
            ship_.y = safe_ship_y(static_cast<int>(scroll_ + ship_.x + kShipHalfWidth));
            invuln_ticks_ = 60;
        }
    } else if (!ship_.alive) {
        if (--death_timer_ <= 0) {
            lives_of_[player_] = lives_;
            score_of_[player_] = score_;
            if (lives_ <= 0) {
                if (players_ == 2 && lives_of_[1 - player_] > 0) {
                    switch_player();
                    banner_ = 40;
                } else {
                    end_run(false);
                    return;
                }
            } else if (players_ == 2 && lives_of_[1 - player_] > 0) {
                switch_player();
                banner_ = 40;
            }
            respawn_ = 30;
        }
    }

    // --- ship ---
    if (ship_.alive && respawn_ == 0) {
        if (input.up) ship_.y -= 1.4f;
        if (input.down) ship_.y += 1.4f;
        if (input.left) ship_.x -= 1.4f;
        if (input.right) ship_.x += 1.4f;
        ship_.x = std::clamp(ship_.x, 8.0f, 150.0f);

        const int column = static_cast<int>(scroll_ + ship_.x + kShipHalfWidth);
        const int floor_y = ground_at(column);
        const int roof_row = has_ceiling_ ? ceiling_at(column) : -1;
        // Strict contact: the 16-pixel-high sprite touches the edge, it
        // explodes.  No tolerance and no clamping, so the ship is never
        // "pushed" by the ground or the ceiling.
        const bool hit_floor = ship_.y + 8.0f >= static_cast<float>(floor_y);
        const bool hit_ceiling =
            (roof_row >= 0) && ship_.y - 8.0f <= static_cast<float>(roof_row);
        if (invuln_ticks_ <= 0 && !invulnerable_ &&
            (hit_floor || hit_ceiling)) {
            if (debug_messages) {
                std::fprintf(stderr,
                             "death: terrain %s at x=%.0f y=%.0f floor=%d "
                             "roof=%d\n",
                             hit_floor ? "floor" : "ceiling", ship_.x, ship_.y,
                             floor_y, roof_row);
            }
            ship_.alive = false;
            death_timer_ = 40;
            death_cause_ = hit_floor ? "SOL" : "PLAFOND";
            death_notice_ = 90;
            ship_boom_ = 28;
            ship_boom_x_ = ship_.x + kShipHalfWidth;
            ship_boom_y_ = ship_.y;
            invuln_ticks_ = 0;
            for (auto& rocket : rockets_) rocket.active = false;
            if (!infinite_lives_ && !training_) --lives_;
            for (auto& boom : booms_) {
                if (boom.ttl > 0) continue;
                boom.x = ship_.x;
                boom.y = ship_.y;
                boom.ttl = 12;
                break;
            }
            sound(5);
        }

        // --- fire ---
        // The original has one fire input: both the shot routine ($C84D) and
        // the bomb routine ($C6D8) test bit 6 of $E7CD.  Each has its own
        // four-frame cooldown, so holding fire launches both when ready.
        const bool fire = input.fire || input.bomb;
        if (shot_cooldown_ > 0) --shot_cooldown_;
        if (fire && shot_cooldown_ == 0) {
            for (int i = 0; i < kShotSlots; ++i) {
                Shot& shot = shots_[i];
                if (shot.active) continue;
                // The original spawns the shot at x+10, y+6 ($C876) and draws
                // the 24x1 white dash at $ABF2, not a small ship.
                shot.x = ship_.x + 10.0f;
                shot.y = ship_.y - 2.0f;
                shot.vx = 4.0f;
                shot.vy = 0.0f;
                shot.active = true;
                shot.bomb = false;
                shot_cooldown_ = 4;
                if (debug_messages) std::fprintf(stderr, "fire shot\n");
                sound(1);
                break;
            }
        }
        // The bomb has its own slots and a four-frame guard, but it is
        // edge-triggered now: holding fire only drops one; each new press
        // drops another, up to three in flight.  This keeps the forward shot
        // continuous without letting the player rain bombs.
        const bool fire_edge = fire && !(previous_.fire || previous_.bomb);
        if (bomb_cooldown_ > 0) --bomb_cooldown_;
        if (fire_edge && bomb_cooldown_ == 0) {
            for (int i = kShotSlots; i < kMaxShots; ++i) {
                Shot& bomb = shots_[i];
                if (bomb.active) continue;
                bomb.x = ship_.x + 16.0f;
                bomb.y = ship_.y + 3.0f;
                bomb.vx = 0.0f;
                bomb.vy = 2.4f;
                bomb.active = true;
                bomb.bomb = true;
                bomb_cooldown_ = 4;
                if (debug_messages) std::fprintf(stderr, "fire bomb\n");
                sound(3);
                break;
            }
        }
    }

    for (auto& shot : shots_) {
        if (!shot.active) continue;
        shot.x += shot.vx;
        shot.y += shot.vy;
        const int column = static_cast<int>(scroll_ + shot.x);
        const int floor_y = ground_at(column);
        const int roof_y = has_ceiling_ ? ceiling_at(column) : -1;
        const float half = shot.bomb ? 6.0f : 0.0f;
        const bool hit_floor = shot.y + half >= static_cast<float>(floor_y);
        const bool hit_ceiling =
            (roof_y >= 0) && shot.y - half <= static_cast<float>(roof_y);
        if (hit_floor || hit_ceiling ||
            shot.x > Frame::kWidth + 4 || shot.y > Frame::kHeight + 4) {
            if (hit_floor || hit_ceiling) {
                for (auto& boom : booms_) {
                    if (boom.ttl > 0) continue;
                    boom.x = shot.x;
                    boom.y = hit_floor ? static_cast<float>(floor_y)
                                       : static_cast<float>(roof_y);
                    boom.ttl = 8;
                    break;
                }
            }
            shot.active = false;
        }
    }

    // --- rockets leave the ground when the ship comes near ---
    // The rocket objects are the only launchers: type 2 stands nose up on the
    // ground, type 4 hangs nose down from the ceiling.  The radars, towers,
    // drums and pumpjacks never fire, and a rocket object must have been on
    // screen for a few ticks before it can take off: nothing pops up away
    // from a craft the player could see.
    for (auto& object : radars_) {
        if (!object.alive) continue;
        if (object.kind != 2 && object.kind != 4) continue;
        const float screen_x = object.world_x - scroll_;
        if (screen_x < -8.0f || screen_x > Frame::kWidth + 8.0f) {
            object.visible_ticks = 0;    // it left the screen: not seen any more
            continue;
        }
        if (object.visible_ticks < 8) {
            ++object.visible_ticks;
            continue;
        }
        const float centre = screen_x + 4.0f;
        // Easy settings give the player some warning, but only for half of
        // the launchers: the others still wait for the usual distance, or the
        // level would just be an empty fairway.  Harder settings close in.
        float trigger = 48.0f;
        if (difficulty_ > 5) {
            trigger = std::max(24.0f, 48.0f - (difficulty_ - 5) * 10.0f);
        } else if (difficulty_ < 5) {
            const bool early = (static_cast<int>(object.world_x) / 16) % 2 == 0;
            if (early) trigger = 48.0f + (5 - difficulty_) * 10.0f;
        }
        if (std::fabs((ship_.x + kShipHalfWidth) - centre) > trigger) continue;
        launch_rocket(object);
    }

    // --- rockets ---
    for (auto& rocket : rockets_) {
        if (!rocket.active) continue;
        // Optional tracking, only in the lateral variant: the original
        // rocket keeps climbing straight up.
        if (rockets_lateral_ && ship_.alive) {
            const float dx = (ship_.x + kShipHalfWidth) - rocket.x;
            const float dy = ship_.y - rocket.y;
            const float length = std::sqrt(dx * dx + dy * dy);
            const float speed = std::sqrt(rocket.vx * rocket.vx +
                                          rocket.vy * rocket.vy);
            if (length > 1.0f && speed > 0.01f) {
                rocket.vx += (dx / length * speed - rocket.vx) * 0.08f;
                rocket.vy += (dy / length * speed - rocket.vy) * 0.08f;
            }
        }
        rocket.x += rocket.vx - scroll_speed_;
        rocket.y += rocket.vy;
        if (rocket.arming > 0) --rocket.arming;
        const int column = static_cast<int>(scroll_ + rocket.x);
        const float floor_y = static_cast<float>(ground_at(column));
        const float roof_y = has_ceiling_
                                 ? static_cast<float>(ceiling_at(column))
                                 : -1.0f;
        if (rocket.x < -8.0f || rocket.y < 4.0f ||
            rocket.y < roof_y - 12.0f || rocket.y > floor_y + 12.0f) {
            rocket.active = false;
        }
    }

    // --- shot vs rocket ---
    for (auto& shot : shots_) {
        if (!shot.active) continue;
        for (auto& rocket : rockets_) {
            if (!rocket.active) continue;
            if (std::fabs(shot.x - rocket.x) < 8.0f &&
                std::fabs(shot.y - rocket.y) < 8.0f) {
                shot.active = false;
                rocket.active = false;
                add_score(shot.bomb ? 20 : 10);
                for (auto& boom : booms_) {
                    if (boom.ttl > 0) continue;
                    boom.x = rocket.x;
                    boom.y = rocket.y;
                    boom.ttl = 8;
                    break;
                }
                sound(2);
                break;
            }
        }
    }

    // --- shots and bombs vs objects ---
    // The original shot routine ($C88D) tests the object list, not only the
    // flying rockets: a shot at the object's row destroys it, and a bomb does
    // the same while falling.  Only checking bombs left ground targets
    // indestructible by fire.
    for (auto& shot : shots_) {
        if (!shot.active) continue;
        for (auto& radar : radars_) {
            if (!radar.alive) continue;
            const float screen_x = radar.world_x - scroll_;
            const float centre_x = screen_x + 8.0f;
            // The level-5 flower is 24x23: give it its real box, otherwise
            // its upper half cannot be hit.
            const float height = (radar.kind == 5) ? 24.0f : 16.0f;
            const float half_width = (radar.kind == 5) ? 12.0f : 12.0f;
            const float top = radar.ceiling
                                  ? static_cast<float>(radar.y)
                                  : static_cast<float>(radar.y) - height;
            const float bottom = radar.ceiling
                                     ? static_cast<float>(radar.y) + height + 1.0f
                                     : static_cast<float>(radar.y) + 1.0f;
            if (std::fabs(shot.x - centre_x) < half_width &&
                shot.y >= top && shot.y <= bottom) {
                shot.active = false;
                radar.alive = false;
                add_score(50);
                for (auto& boom : booms_) {
                    if (boom.ttl > 0) continue;
                    boom.x = screen_x;
                    boom.y = static_cast<float>(radar.y) - 8.0f;
                    boom.ttl = 12;
                    break;
                }
                sound(2);
                break;
            }
        }
    }

    // --- rocket vs ship ---
    if (ship_.alive && invuln_ticks_ <= 0 && !invulnerable_) {
        for (auto& rocket : rockets_) {
            if (!rocket.active) continue;
            if (rocket.arming == 0 &&
                std::fabs(rocket.x - (ship_.x + kShipHalfWidth)) < 10.0f &&
                std::fabs(rocket.y - ship_.y) < 8.0f) {
                rocket.active = false;
                if (debug_messages) {
                    std::fprintf(stderr,
                                 "death: rocket x=%.0f y=%.0f ship=%.0f,%.0f\n",
                                 rocket.x, rocket.y, ship_.x, ship_.y);
                }
                ship_.alive = false;
                if (!infinite_lives_ && !training_) --lives_;
                death_timer_ = 40;
                death_cause_ = "FUSEE";
                death_notice_ = 90;
                ship_boom_ = 28;
                ship_boom_x_ = ship_.x + kShipHalfWidth;
                ship_boom_y_ = ship_.y;
                invuln_ticks_ = 0;
                for (auto& other : rockets_) other.active = false;
                for (auto& boom : booms_) {
                    if (boom.ttl > 0) continue;
                    boom.x = ship_.x;
                    boom.y = ship_.y;
                    boom.ttl = 12;
                    break;
                }
                sound(5);
                break;
            }
        }
    }

    for (auto& boom : booms_) {
        if (boom.ttl > 0) --boom.ttl;
    }

    // --- level progression ---
    ++tick_;
    if (banner_ > 0) --banner_;
    if (scroll_ >= static_cast<float>(level_length_)) {
        const int last_level = static_cast<int>(data_->levels.size()) - 1;
        if (level_ >= last_level) {
            if (data_->generated && level_grower_) {
                // The generated mode never ends after nine: append the next
                // group, which is always a little harder.
                level_grower_();
            } else {
                end_run(true);
                sound(4);
                if (state_ != State::Playing) return;
            }
        }
        if (level_ < static_cast<int>(data_->levels.size()) - 1) {
            // Level 5 to 6 is the turn-around: levels 6-9 walk the same world
            // backwards, so the change is a new run, not a continuation.  The
            // screen is cleared and the ship starts at the left, exactly as on
            // level 1; nothing of level 5's end is carried over.  A generated
            // group ends the same way, since its next group opens a new world.
            const bool group_end =
                data_->generated && (level_ % kLevels) == kLevels - 1;
            // The generated level 9 has no copied opening (it is fully open
            // for the starfield), so the swap to it is a fresh start too.
            const bool no_copy_start =
                data_->generated &&
                level_ + 1 < static_cast<int>(data_->levels.size()) &&
                data_->levels[level_ + 1].copied_opening == 0;
            const bool fresh_start = (level_ == 4) || group_end || no_copy_start;
            if (fresh_start) {
                ++level_;
                carry_ground_ = -1;
                load_level();
                reset_play();
                banner_ = 70;
                intro_hold_ = 60;      // one second before the world scrolls
            } else {
                // The other levels are one continuous world: keep the ship
                // where it is and only swap the terrain, instead of restarting
                // at the left.
                const float keep_x = ship_.x;
                const float keep_y = ship_.y;
                const bool keep_alive = ship_.alive;
                carry_ground_ = ground_.empty() ? -1 : ground_.back();
                ++level_;
                load_level();
                reset_play();
                ship_.x = keep_x;
                ship_.y = keep_y;
                ship_.alive = keep_alive;
                banner_ = 0;
            }
            sound(4);
        }
    }
}

namespace {
constexpr int kDemoAfterTicks = 600;   // ten seconds without a key

bool any_input(const Input& input) {
    return input.up || input.down || input.left || input.right || input.fire ||
           input.bomb || input.pause || input.start || input.one ||
           input.two || input.training || input.scores || input.erase ||
           !input.text.empty();
}
// Text centred on the screen: eight pixels per character in this font.
void centred_text(gfx::Frame& frame, int y, const char* text,
                  std::uint8_t colour) {
    const int width = 8 * static_cast<int>(std::strlen(text));
    gfx::draw_text(frame, assets::font8x8, (gfx::Frame::kWidth - width) / 2, y,
                   text, colour);
}
}  // namespace

void Game::use_data(const data::GameData& data) {
    data_ = &data;
    demo_ = false;
    training_ = false;
    victory_ = false;
    start_game();
}

void Game::update(const Input& input) {
    ++frame_;

    if (demo_) {
        // Any key takes the game back to the title and stops the demo.
        if (any_input(input)) {
            demo_ = false;
            idle_ticks_ = 0;
            state_ = State::Title;
            level_ = 0;
            load_level();
            return;
        }
        update_playing(autopilot_input());
        previous_ = input;
        return;
    }
    if (state_ == State::Title || state_ == State::Menu) {
        if (any_input(input)) {
            idle_ticks_ = 0;
        } else if (++idle_ticks_ > kDemoAfterTicks) {
            start_demo();
            return;
        }
    } else {
        idle_ticks_ = 0;
    }
    switch (state_) {
        case State::Title:
            // Edge, not level: the same press must not open the menu and then
            // start a game on the very next tick, which flashed the menu.
            if ((input.fire && !previous_.fire) ||
                (input.start && !previous_.start)) {
                state_ = State::Menu;
                sound(1);
            }
            break;
        case State::Menu:
            if (input.left && !previous_.left && difficulty_ > 1) { --difficulty_; sound(1); }
            if (input.right && !previous_.right && difficulty_ < kLevels) { ++difficulty_; sound(1); }
            if (input.scores && !previous_.scores) {
                scores_return_ = State::Menu;
                state_ = State::HighScores;
                ticks_ = 0;
                break;
            }
            if (input.one && !previous_.one) { players_ = 1; sound(1); }
            if (input.two && !previous_.two) { players_ = 2; sound(1); }
            if (input.training && !previous_.training) {
                training_ = true;
                start_game();
                sound(1);
                break;
            }
            if ((input.fire && !previous_.fire) ||
                (input.start && !previous_.start)) {
                training_ = false;
                start_game();
                sound(1);
            }
            break;
        case State::Playing:
            if (input.pause && !previous_.pause) {
                state_ = State::Paused;
                pause_guard_ = 12;   // ignore held fire/pause for 0.24 s
                break;
            }
            update_playing(input);
            break;
        case State::Paused: {
            if (pause_guard_ > 0) --pause_guard_;
            const bool fire_pressed =
                (input.fire || input.bomb) &&
                !(previous_.fire || previous_.bomb);
            const bool start_pressed =
                input.start && !previous_.start;
            const bool pause_pressed =
                input.pause && !previous_.pause;
            if (pause_guard_ == 0 &&
                (pause_pressed || fire_pressed || start_pressed)) {
                state_ = State::Playing;
            }
            break;
        }
        case State::NameEntry: {
            for (const char raw : input.text) {
                const auto c = static_cast<unsigned char>(raw);
                if (!(std::isalnum(c) || c == ' ' || c == '-' || c == '.')) continue;
                if (name_length_ >= kNameLength) continue;
                name_entry_[name_length_++] =
                    static_cast<char>(std::toupper(c));
                name_entry_[name_length_] = '\0';
            }
            if (input.erase && !previous_.erase && name_length_ > 0) {
                name_entry_[--name_length_] = '\0';
            }
            if ((input.fire || input.start) && name_length_ >= 3) {
                confirm_name();
            }
            break;
        }
        case State::HighScores:
            if (input.fire || input.start || ++ticks_ > 600) {
                state_ = scores_return_;
                ticks_ = 0;
            }
            break;
        case State::GameOver:
        case State::Victory:
            if (input.fire || input.start || ++ticks_ > 400) {
                state_ = State::Title;
                ticks_ = 0;
                level_ = 0;
                load_level();
            }
            break;
    }
    previous_ = input;
}

// ---- rendering -----------------------------------------------------------

void Game::draw_terrain(gfx::Frame& frame) const {
    // The terrain is the captured strip: one byte per pixel column and row,
    // 0 for empty and the level colour otherwise.  Blitting it preserves the
    // machine's pixelated diagonals, vertical jumps and ceiling exactly.
    const data::LevelData& level = data_->levels[level_];
    // The levels join exactly: each one used to start with a duplicate of the
    // previous level's last screen, and that duplicate is no longer stored.
    // Nothing of the next level is previewed here, so the colour changes on
    // the column where its terrain begins.
    const int first = static_cast<int>(scroll_);
    for (int x = 0; x < Frame::kWidth; ++x) {
        const int source_x = first + x;
        if (source_x < 0 || source_x >= static_cast<int>(level.width)) continue;
        for (int y = 0; y < Frame::kHeight; ++y) {
            const std::uint8_t pixel =
                level.terrain[static_cast<std::size_t>(y) * level.width + source_x];
            if (pixel) frame.at(x, y) = pixel;
        }
    }
}

// Objects placed by the level: pumpjacks, derricks, radar dishes, oil drums
// and the rockets standing on their pads or hanging from the ceiling.
void Game::draw_objects(gfx::Frame& frame) const {
    for (const auto& object : radars_) {
        if (!object.alive) continue;
        const int sx = static_cast<int>(object.world_x - scroll_);
        if (sx < -16 || sx > Frame::kWidth) continue;
        data::SpriteId id = data::SpriteId::Radar1;
        switch (object.kind) {
            case 0:
                id = data::SpriteId::OilDrum;
                break;
            case 1:  // radar: two animation frames
                id = ((tick_ / 16) % 2) ? data::SpriteId::Radar2
                                        : data::SpriteId::Radar1;
                break;
            case 2:  // a rocket waiting on its pad, two frames
            case 4:  // the same rocket hanging from the ceiling
                // The sprite follows where the rocket actually stands, not the
                // record's type: a record authored near the floor can end up
                // on the ground and must not be drawn upside down.
                id = object.ceiling
                         ? (((tick_ / 16) % 2) ? data::SpriteId::Rocket4
                                              : data::SpriteId::Rocket3)
                         : (((tick_ / 16) % 2) ? data::SpriteId::Rocket2
                                              : data::SpriteId::Rocket1);
                break;
            case 3:
                id = data::SpriteId::Tower1;
                break;
            case 5:
                id = data::SpriteId::Star;
                break;
            case 6:
                id = data::SpriteId::ExplosionWhite;
                break;
            case 7:  // the oil pumpjack, two animation frames
                id = ((tick_ / 16) % 2) ? data::SpriteId::Pumpjack2
                                        : data::SpriteId::Pumpjack1;
                break;
            default:
                id = data::SpriteId::Tower1;
                break;
        }
        const gfx::Sprite& art = data_->sprites.get(id);
        const int top = object.ceiling ? object.y + 1
                                       : object.y - art.height + 1;
        gfx::draw_sprite(frame, art, sx, top);
    }
}

void Game::render(gfx::Frame& frame) const {
    if (state_ == State::Title) {
        draw_title_screen(frame, *data_);
        if ((frame_ / 25) % 2 == 0) {
            centred_text(frame, 176, pulsar::i18n::tr("Appuyez sur FEU", "Press FIRE"), 7);
        }
        return;
    }
    if (state_ == State::NameEntry) {
        frame.clear(0);
        char line[32];
        centred_text(frame, 40, pulsar::i18n::tr("NOUVEAU RECORD", "NEW RECORD"), 6);
        std::snprintf(line, sizeof(line), "Score %05d", score_);
        centred_text(frame, 60, line, 7);
        centred_text(frame, 96, pulsar::i18n::tr("Ton nom :", "Your name:"), 7);
        gfx::draw_text(frame, assets::font8x8, 128, 120, name_entry_, 3);
        if ((frame_ / 20) % 2 == 0) {
            const int cx = 128 + name_length_ * 8;
            for (int y = 120; y < 128; ++y) frame.at(cx, y) = 3;
        }
        if (name_length_ < 3) {
            centred_text(frame, 148, pulsar::i18n::tr("3 lettres au moins", "3 letters minimum"), 2);
        }
        centred_text(frame, 168, pulsar::i18n::tr("Entree pour valider", "Enter to confirm"), 6);
        return;
    }
    if (state_ == State::HighScores) {
        frame.clear(0);
        centred_text(frame, 28, pulsar::i18n::tr("MEILLEURS SCORES", "HIGH SCORES"), 3);
        char line[40];
        for (int i = 0; i < kHighScoreCount; ++i) {
            if (highscores_[i].name[0] == '\0') continue;
            std::snprintf(line, sizeof(line), "%d. %-8s %05d", i + 1,
                          highscores_[i].name, highscores_[i].score);
            gfx::draw_text(frame, assets::font8x8, 48, 56 + i * 18, line,
                           i == 0 ? 3 : 7);
        }
        centred_text(frame, 168, pulsar::i18n::tr("Feu pour continuer", "Fire to continue"), 6);
        return;
    }
    if (state_ == State::Menu) {
        draw_menu_screen(frame, *data_, players_, difficulty_, best_score(),
                         (frame_ / 25) % 2 == 0);
        return;
    }

    frame.clear(0);

    // A capture shows the terrain alone: no stars, no objects, no HUD.
    if (terrain_only_) {
        draw_terrain(frame);
        return;
    }
    // A validation strip shows the terrain and the objects, nothing else.
    if (objects_only_) {
        draw_terrain(frame);
        draw_objects(frame);
        return;
    }

    // starfield on the last section: the stars live in the open air only,
    // never behind the ground (below its line) or behind the ceiling.
    if (starfield_) {
        const int first = static_cast<int>(scroll_);
        for (const auto& star : stars_) {
            const int x = star[0];
            const int y = star[1];
            if (y >= ground_at(first + x)) continue;
            if (has_ceiling_ && y <= ceiling_at(first + x)) continue;
            frame.at(x, y) = 7;
        }
    }

    draw_terrain(frame);

    draw_objects(frame);

    // --- rockets are drawn after the ship so an incoming rocket is never
    // hidden under the player's sprite at the moment of impact ---

    // --- shots and bombs ---
    for (const auto& shot : shots_) {
        if (!shot.active) continue;
        const gfx::Sprite& art = data_->sprites.get(
            shot.bomb ? data::SpriteId::Bomb : data::SpriteId::Shot);
        // The dash starts at the ship's nose; the bomb is centred on the drop.
        const int sx = shot.bomb ? static_cast<int>(shot.x) - art.width / 2
                                 : static_cast<int>(shot.x);
        const int sy = shot.bomb ? static_cast<int>(shot.y) - art.height / 2
                                 : static_cast<int>(shot.y);
        gfx::draw_sprite(frame, art, sx, sy);
    }

    // --- explosions ---
    for (const auto& boom : booms_) {
        if (boom.ttl > 0) {
            const gfx::Sprite& art =
                data_->sprites.get(data::SpriteId::ExplosionRed);
            gfx::draw_sprite(frame, art,
                             static_cast<int>(boom.x) - art.width / 2,
                             static_cast<int>(boom.y) - art.height / 2);
        }
    }

    // --- ship ---
    // Blink while respawning and while invulnerable after the respawn, so the
    // player can see where the ship comes back.
    bool show_ship = false;
    if (ship_.alive) {
        show_ship = invuln_ticks_ == 0 || ((invuln_ticks_ / 4) & 1) == 0;
    } else if (respawn_ > 0) {
        show_ship = ((respawn_ / 4) & 1) == 0;
    }
    if (show_ship && state_ == State::Playing) {
        const gfx::Sprite& art = data_->sprites.get(data::SpriteId::Ship);
        gfx::draw_sprite(frame, art, static_cast<int>(ship_.x),
                         static_cast<int>(ship_.y) - art.height / 2);
    }

    // Rockets after the ship: they must stay visible when they reach it.
    for (const auto& rocket : rockets_) {
        if (!rocket.active) continue;
        // Nose down when it dives, nose up when it climbs.
        const gfx::Sprite& art = data_->sprites.get(
            rocket.vy > 0.0f ? data::SpriteId::Rocket3
                             : data::SpriteId::Rocket1);
        gfx::draw_sprite(frame, art,
                         static_cast<int>(rocket.x) - art.width / 2,
                         static_cast<int>(rocket.y) - art.height / 2);
    }

    // The cause of a death is a development aid: it only appears with
    // --debug, never in a normal run.
    if (debug_messages && death_notice_ > 0 && death_cause_) {
        gfx::draw_text(frame, assets::font8x8, 136, 80, death_cause_, 7);
    }

    // --- ship explosion: concentric dotted circles ---
    if (ship_boom_ > 0) {
        const int age = 28 - ship_boom_;
        const int max_radius = 4 + age;
        const int cx = static_cast<int>(ship_boom_x_);
        const int cy = static_cast<int>(ship_boom_y_);
        for (int radius = 4; radius <= max_radius; radius += 6) {
            for (int angle = 0; angle < 360; angle += 7) {
                if (((angle / 7) + (radius / 6) + age) & 1) continue;
                const double rad = angle * 3.14159265 / 180.0;
                const int x = cx + static_cast<int>(std::cos(rad) * radius);
                const int y = cy + static_cast<int>(std::sin(rad) * radius);
                if (x >= 0 && x < Frame::kWidth && y >= 0 &&
                    y < Frame::kHeight) {
                    frame.at(x, y) = ((radius / 6) & 1) ? 1 : 7;
                }
            }
        }
    }

    // --- HUD ---
    char line[32];
    std::snprintf(line, sizeof(line), pulsar::i18n::tr("Joueur %d: %05d", "Player %d: %05d"), player_ + 1, score_);
    gfx::draw_text(frame, assets::font8x8, 0, 0, line, 2);
    std::snprintf(line, sizeof(line), pulsar::i18n::tr("Etape : %d", "Stage: %d"), level_ + 1);
    gfx::draw_text(frame, assets::font8x8, 0, 8, line, 3);

    // The original's HUD is icons, not text: one yellow rocket per remaining
    // life, and a red/blue gauge under the score.  Measured from a screenshot;
    // see assets/hud.cpp.  (The white shapes next to the label are the score
    // digits, not life icons.)
    for (int i = 0; i < lives_ && i < 5; ++i) {
        draw_life_mark(frame, 134 + i * 8, 1);
    }
    // The gauge under the score is the level indicator: one blue block framed
    // in red per level reached, 24 pixels apart.  The block carries the
    // level number, so level 2 shows "1 2", not "1 1".
    // The gauge is local to the group: a generated run shows the nine levels
    // of its group, and a star on the right for every group already passed.
    const int group_level = data_->generated ? (level_ % kLevels) : level_;
    for (int i = 0; i <= group_level && i < kLevels; ++i) {
        const int x = 88 + i * 24;
        draw_gauge_frame(frame, x, 8);
        char digit[2] = {static_cast<char>('1' + i), '\0'};
        gfx::draw_text(frame, assets::font8x8, x + 8, 8, digit, 2);
    }
    if (data_->generated) {
        const int groups = level_ / kLevels;   // complete groups passed
        for (int i = 0; i < groups && i < 16; ++i) {
            draw_star_mark(frame, 312 - i * 8, 1);
        }
    }

    if (training_) {
        // Bottom-left, on its own black strip: the top belongs to the score
        // and the level gauge, and text on text is unreadable.
        for (int y = 190; y < 199; ++y) {
            for (int x = 6; x < 110; ++x) frame.at(x, y) = 0;
        }
        gfx::draw_text(frame, assets::font8x8, 8, 190, pulsar::i18n::tr("ENTRAINEMENT", "TRAINING"), 6);
    }
    if (banner_ > 0 && state_ == State::Playing) {
        std::snprintf(line, sizeof(line), pulsar::i18n::tr("ETAPE %d", "STAGE %d"), level_ + 1);
        gfx::draw_text(frame, assets::font8x8, 128, 60, line, 3);
    }
    if (demo_ && state_ == State::Playing && (frame_ / 25) % 2 == 0) {
        centred_text(frame, 60, pulsar::i18n::tr("DEMONSTRATION", "DEMO"), 6);
    }
    if (state_ == State::Paused) {
        centred_text(frame, 96, "PAUSE", 7);
    } else if (state_ == State::GameOver) {
        centred_text(frame, 88, pulsar::i18n::tr("Partie terminee", "Game over"), 7);
        std::snprintf(line, sizeof(line), "Score %05d", score_);
        centred_text(frame, 104, line, 3);
        centred_text(frame, 124, pulsar::i18n::tr("Feu pour continuer", "Fire to continue"), 6);
    } else if (state_ == State::Victory) {
        centred_text(frame, 88, pulsar::i18n::tr("BRAVO !", "WELL DONE!"), 3);
        std::snprintf(line, sizeof(line), "Score %05d", score_);
        centred_text(frame, 104, line, 7);
        centred_text(frame, 124, pulsar::i18n::tr("Feu pour continuer", "Fire to continue"), 6);
    }
}

Input Game::autopilot_input() const {
    Input input;
    const int center = static_cast<int>(scroll_ + ship_.x + kShipHalfWidth);
    int floor_y = ground_at(center);
    int roof_y = has_ceiling_ ? ceiling_at(center) : -1;
    // Look ahead far enough to climb a city wall or a terrace before it
    // arrives: the highest floor and the lowest roof over the next 180 px
    // define the band the autopilot aims for now.
    for (int ahead = 20; ahead <= 180; ahead += 10) {
        floor_y = std::min(floor_y, ground_at(center + ahead));
        if (has_ceiling_) {
            const int roof = ceiling_at(center + ahead);
            if (roof >= 0) roof_y = (roof_y < 0) ? roof : std::max(roof_y, roof);
        }
    }
    float top = (roof_y >= 0) ? static_cast<float>(roof_y) + 10.0f
                              : static_cast<float>(kTopMargin);
    float bottom = static_cast<float>(floor_y) - 8.0f;
    if (bottom - top < 16.0f) {
        const float middle = (top + bottom) * 0.5f;
        top = middle - 8.0f;
        bottom = middle + 8.0f;
    }
    float target = (top + bottom) * 0.5f;
    // Rockets rise with a fixed x, so the escape is sideways: pick a column
    // that no rising rocket is about to cross, preferring the middle.
    const auto blocked = [&](float candidate) {
        for (const auto& rocket : rockets_) {
            if (!rocket.active) continue;
            if (std::fabs(rocket.y - ship_.y) > 150.0f) continue;
            if (std::fabs(rocket.x - (candidate + kShipHalfWidth)) < 34.0f) {
                return true;
            }
        }
        return false;
    };
    float x_target = 100.0f;
    for (const float candidate : {100.0f, 60.0f, 130.0f, 30.0f, 20.0f, 140.0f}) {
        if (!blocked(candidate)) {
            x_target = candidate;
            break;
        }
    }
    x_target = std::clamp(x_target, 20.0f, 130.0f);
    // Line up with the flower at the end of level 5: it must be shot.
    for (const auto& object : radars_) {
        if (!object.alive || object.kind != 5) continue;
        const float sx = object.world_x - scroll_;
        if (sx < 0.0f || sx > Frame::kWidth) continue;
        target = std::clamp(static_cast<float>(object.y) - 12.0f,
                            top + 6.0f, bottom - 6.0f);
        break;
    }
    if (ship_.x > x_target + 2.0f) input.left = true;
    else if (ship_.x < x_target - 2.0f) input.right = true;
    if (ship_.y > target + 1.0f) input.up = true;
    else if (ship_.y < target - 1.0f) input.down = true;
    // The bomb is edge-triggered: pulse the fire input so the attract demo
    // still drops bombs instead of holding the button forever.
    input.fire = (tick_ % 8) < 4;
    return input;
}

int Game::take_sound() {
    const int value = sound_pending_;
    sound_pending_ = 0;
    return value;
}

}  // namespace pulsar::game
