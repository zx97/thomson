// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// Pulsar II — native game logic (Scramble-style side-scrolling shooter).
//
// No dependency on SDL: the game takes an Input, advances one 50 Hz tick and
// draws into an indexed Frame.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "data/game_data.h"
#include "game/input.h"
#include "gfx/frame.h"

namespace pulsar::game {

// Diagnostics on stderr ("death: ...", "launch: ...") are off by default so a
// normal run behaves like the machine; the headless test modes turn them on.
void set_debug_messages(bool on);

enum class State { Title, Menu, Playing, Paused, GameOver, Victory, NameEntry, HighScores };

inline constexpr int kLevels = 9;
inline constexpr int kHighScoreCount = 5;
inline constexpr int kNameLength = 8;

// One line of the score table.  The name is ASCII: the machine's font has no
// accents and the entry screen only accepts what it can draw.
struct HighScore {
    char name[kNameLength + 1] = {};
    int score = 0;
};

struct Ship {
    float x = 48.0f;
    float y = 100.0f;
    bool alive = true;
};

// An object placed by the level's own table: an oil pumpjack, a derrick, a
// radar dish or an oil drum.  `kind` is the record's type byte.
struct Radar {
    float world_x = 0.0f;      // position in pixels
    int y = 180;               // screen row of its base
    bool alive = true;
    bool ceiling = false;      // mounted on the ceiling instead of the ground
    int visible_ticks = 0;     // ticks it has been drawn on screen
    std::uint8_t kind = 1;
};

struct Rocket {
    float x = 0.0f;
    float y = 0.0f;
    float vx = 0.0f;
    float vy = 0.0f;
    bool active = false;
    int arming = 0;     // ticks before it can collide; visible warning
};

struct Shot {
    float x = 0.0f;
    float y = 0.0f;
    float vx = 0.0f;
    float vy = 0.0f;
    bool active = false;
    bool bomb = false;
};

class Game {
public:
    explicit Game(const data::GameData& data);

    void update(const Input& input);
    void render(gfx::Frame& frame) const;

    // Switch the level source and start a new run on its first level.  The
    // in-game help key uses this to go from the original game to the generated
    // levels with the player's own graphics, and back.
    void use_data(const data::GameData& data);
    void draw_terrain(gfx::Frame& frame) const;

    // Headless capture hooks: place the game on a level at a given scroll so a
    // frame can be compared with a screenshot of the original.
    void debug_enter_level(int zero_based);
    void debug_set_scroll(float pixels) {
        scroll_ = pixels;
        // A capture screen must show the ship where the player would be.
        ship_.x = 48.0f;
        ship_.y = safe_ship_y(static_cast<int>(pixels + ship_.x +
                                               12.0f));   // the ship is 24 px wide
        ship_.alive = true;
        invuln_ticks_ = 0;   // no respawn blink in a capture
    }
    // Capture mode: draw the terrain and nothing else, so a strip shows the
    // trace on its own.
    void debug_terrain_only(bool on) { terrain_only_ = on; }
    // Validation mode: the terrain and the level's objects, without the ship,
    // the HUD or the effects, so a strip can be checked enemy by enemy.
    void debug_objects_only(bool on) { objects_only_ = on; }

    State state() const { return state_; }
    int score() const { return score_; }
    int level() const { return level_; }
    int lives() const { return lives_; }
    int level_length() const { return level_length_; }
    int scroll_pos() const { return static_cast<int>(scroll_); }
    float ship_x() const { return ship_.x; }
    float ship_y() const { return ship_.y; }
    int ground_at_pixel(int x) const { return ground_at(x); }
    int ceiling_at_pixel(int x) const { return ceiling_at(x); }
    Input autopilot_input() const;
    int take_sound();

    // Score table: loaded and saved by the platform layer.
    const std::array<HighScore, kHighScoreCount>& highscores() const {
        return highscores_;
    }
    void set_highscores(const std::array<HighScore, kHighScoreCount>& table) {
        highscores_ = table;
    }
    bool take_scores_dirty() {
        const bool dirty = scores_dirty_;
        scores_dirty_ = false;
        return dirty;
    }
    int best_score() const { return highscores_[0].score; }
    const char* name_entry() const { return name_entry_; }
    int players() const { return players_; }
    bool training() const { return training_; }
    bool demo() const { return demo_; }
    bool score_eligible() const { return score_eligible_; }
    int invulnerable_ticks() const { return invuln_ticks_; }

    // Test hooks.
    void force_state(State s) { state_ = s; }
    void set_invulnerable(bool on) { invulnerable_ = on; }
    // The original rockets leave the ground straight up.  With this on they
    // also aim at the ship and track it (kept as an option for experiments).
    void set_rockets_lateral(bool on) { rockets_lateral_ = on; }
    // Debug aid: collisions still explode the ship, but a life is never lost
    // and the game never ends.
    void set_infinite_lives(bool on) { infinite_lives_ = on; }
    // Testing aid: a run starts on this level (1 to 9) instead of level 1.
    void set_start_level(int level);
    // Generated mode: called when a run reaches the last level the data has,
    // so nine more can be appended.  Left unset, the run ends after the last.
    void set_level_grower(std::function<void()> grower) {
        level_grower_ = grower;
    }
    void debug_set_training(bool on) { training_ = on; }
    // Test hook: destroy the level-5 flower as a shot would.
    void debug_kill_boss() {
        if (boss_index_ >= 0 && boss_index_ < static_cast<int>(radars_.size())) {
            radars_[boss_index_].alive = false;
        }
    }

private:
    void start_game();
    void start_demo();
    void end_run(bool victory);
    void switch_player();
    void begin_name_entry();
    void confirm_name();
    void insert_score(const char* name, int score);
    bool score_qualifies(int score) const;
    void load_level();
    void reset_play();
    void update_playing(const Input& input);
    void draw_objects(gfx::Frame& frame) const;
    void launch_rocket(Radar& object);
    void add_score(int points);
    void sound(int id) { sound_pending_ = id; }

    int ground_at(int column) const;
    int ceiling_at(int column) const;
    float safe_ship_y(int column) const;

    State state_ = State::Title;
    const data::GameData* data_ = nullptr;
    std::function<void()> level_grower_;   // generated mode: append nine levels
    Input previous_{};
    int frame_ = 0;
    int ticks_ = 0;
    int score_ = 0;
    int best_ = 0;
    int level_ = 0;            // 0-based index into data_->levels
    // The menu slider goes from Facile (1) to Difficile (9): the original
    // does not pick a starting level, it picks how hard the run is.
    int difficulty_ = 5;   // the middle of the Facile-Difficile line
    int start_level_ = 1;  // testing: skip to a level
    int lives_ = 3;
    int respawn_ = 0;
    int death_timer_ = 0;
    int pause_guard_ = 0;      // ignore held inputs right after pausing
    int invuln_ticks_ = 0;     // short grace after respawning
    const char* death_cause_ = nullptr;
    int death_notice_ = 0;
    int ship_boom_ = 0;        // concentric dotted explosion
    float ship_boom_x_ = 0.0f;
    float ship_boom_y_ = 0.0f;

    // Decoded terrain: one height per level column.
    std::vector<std::int16_t> ground_;
    std::vector<std::int16_t> ceiling_;
    bool has_ceiling_ = false;
    std::uint8_t edge_colour_ = 5;

    float scroll_ = 0.0f;      // leftmost visible column
    float scroll_speed_ = 0.20f;
    int level_length_ = 0;
    std::uint32_t tick_ = 0;
    int bomb_cooldown_ = 0;
    int carry_ground_ = -1;   // row the previous level ended on, for continuity
    bool terrain_only_ = false;
    bool objects_only_ = false;
    int level_done_at_ = 0;
    int boss_index_ = -1;      // object that closes the level (level 5 flower)
    // The flower's explosion is played in slow motion: the world holds still
    // for two seconds, then the level ends.
    int boss_boom_ = 0;
    float boss_x_ = 0.0f;      // screen position of the flower at its death
    float boss_y_ = 0.0f;
    int intro_hold_ = 0;       // one-second pause before the next level scrolls
    int banner_ = 0;
    bool invulnerable_ = false;
    bool rockets_lateral_ = false;   // option: rockets aim and track
    bool infinite_lives_ = false;    // debug: never lose a life
    // Menu choices: one or two players, and the practice mode (infinite
    // lives, still from level 1 to 9, no level skipped).
    int players_ = 1;
    int player_ = 0;                 // 0 or 1
    int lives_of_[2] = {5, 5};
    int score_of_[2] = {0, 0};
    bool training_ = false;
    bool score_eligible_ = false;    // a practice run is not recorded
    bool victory_ = false;           // which end screen to return to
    State scores_return_ = State::Title;   // where the score table goes back to
    // Attract mode: after a while with no input the game plays itself, as the
    // original does ("Demonstration" is one of its strings).
    bool demo_ = false;
    int idle_ticks_ = 0;
    std::array<HighScore, kHighScoreCount> highscores_{};
    bool scores_dirty_ = false;
    char name_entry_[kNameLength + 1] = {};
    int name_length_ = 0;

    Ship ship_{};

    std::vector<Radar> radars_;
    static constexpr int kMaxRockets = 10;
    Rocket rockets_[kMaxRockets]{};

    // The original shot ($C84D) and bomb ($C6D8) routines each have their own
    // four-frame cooldown.  They also get their own slots here: a shared pool
    // let the long-lived forward shots fill every slot, so the bombs only
    // dropped when a shot expired.
    static constexpr int kShotSlots = 6;
    static constexpr int kBombSlots = 3;
    static constexpr int kMaxShots = kShotSlots + kBombSlots;
    Shot shots_[kMaxShots]{};
    int shot_cooldown_ = 0;

    struct Boom {
        float x = 0.0f;
        float y = 0.0f;
        int ttl = 0;
    };
    static constexpr int kMaxBooms = 8;
    Boom booms_[kMaxBooms]{};

    int stars_[40][2]{};
    bool starfield_ = false;

    int sound_pending_ = 0;
};

}  // namespace pulsar::game
