// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// Pulsar II — native port.  Title, menu, HUD and palette come from the original
// game; the playfield is rebuilt from the description of the original rules.
#include <SDL3/SDL.h>
#if defined(__ANDROID__)
#include <SDL3/SDL_main.h>
#endif

#if defined(__ANDROID__)
#include <jni.h>
#endif
#include <cstdio>
#include <cmath>
#include <cstring>
#include <set>
#include <cstdlib>
#include <ctime>
#include <algorithm>
#include <iterator>
#include <filesystem>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <fstream>
#include <string>
#include <vector>

#include "assets/assets.h"
#include "data/game_data.h"
#include "data/generated_levels.h"
#include "data/terrain_stream.h"
#include "gfx/frame.h"
#include "gfx/palette.h"
#include "gfx/screen.h"
#include "game/game.h"
#include "i18n.h"
#include "platform/sdl3_audio.h"
#include "platform/sdl3_dialog.h"
#include "platform/sdl3_renderer.h"

namespace {

constexpr int kTickMs = 20;   // 50 Hz, like the machine

// --lateral-rockets: experimental rock-track that aims at the ship.  The
// original rockets only climb straight up, so this stays off by default.
bool g_lateral_rockets = false;
// --infinite-lives: debug aid.  The ship still explodes on contact, but the
// counter never drops and the game never ends.
bool g_infinite_lives = false;
// --autopilot-play: the ship flies itself in the window so a level can be
// watched from end to end; --fast <n> runs n machine ticks per drawn frame.
bool g_autopilot_play = false;
int g_fast = 1;
// --fps: report the real rate of the loop (frames drawn per second).
bool g_report_fps = false;
// --debug: stderr diagnostics in a normal run.  The headless modes imply it.
bool g_debug = false;
// --mute: start silent (the machine starts with sound on).
bool g_start_muted = false;
// --fullscreen: start in fullscreen instead of the 3x window.
bool g_start_fullscreen = false;
// --generated / --seed: force the port's generated levels (the no-data mode).
bool g_force_generated = false;
std::uint32_t g_seed = 0;

struct Controls {
    bool up = false;
    bool down = false;
    bool left = false;
    bool right = false;
    bool fire = false;
    bool bomb = false;
    bool pause = false;
    bool start = false;
    bool one = false;        // menu: one player
    bool two = false;        // menu: two players
    bool training = false;   // menu: practice mode
    bool erase = false;      // name entry: backspace
    bool scores = false;     // menu: score table
};

void read_keyboard(const pulsar::platform::Sdl3Renderer& renderer,
                   Controls& controls) {
    // Keycodes, not scancodes: on an AZERTY keyboard the key labelled M sits
    // where a US keyboard has the semicolon, so SDL_SCANCODE_M never matched.
    // SDL3 spells the letter keycodes in upper case.
    const auto down = [&renderer](SDL_Keycode key) {
        return renderer.is_down(static_cast<std::uint32_t>(key));
    };
    controls.up = controls.up || down(SDLK_UP) || down(SDLK_W);
    controls.down = controls.down || down(SDLK_DOWN) || down(SDLK_S);
    controls.left = controls.left || down(SDLK_LEFT) || down(SDLK_A);
    controls.right = controls.right || down(SDLK_RIGHT) || down(SDLK_D);
    controls.fire = controls.fire || down(SDLK_SPACE) || down(SDLK_Z);
    controls.pause = controls.pause || down(SDLK_P);
    controls.start = controls.start || down(SDLK_RETURN);
    controls.one = controls.one || down(SDLK_1) || down(SDLK_KP_1);
    controls.two = controls.two || down(SDLK_2) || down(SDLK_KP_2);
    controls.training = controls.training || down(SDLK_E);
    controls.erase = controls.erase || down(SDLK_BACKSPACE);
    controls.scores = controls.scores || down(SDLK_S);
}

void read_gamepad(Controls& controls) {
    // Opened once and kept open; opening it on every frame cost more than the
    // polling itself.
    static SDL_Gamepad* pad = nullptr;
    if (pad != nullptr && !SDL_GamepadConnected(pad)) {
        SDL_CloseGamepad(pad);
        pad = nullptr;
    }
    if (pad == nullptr) {
        int count = 0;
        SDL_JoystickID* ids = SDL_GetGamepads(&count);
        if (ids != nullptr) {
            if (count > 0) pad = SDL_OpenGamepad(ids[0]);
            SDL_free(ids);
        }
    }
    if (pad == nullptr) return;

    const Sint16 x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX);
    const Sint16 y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
    controls.left = controls.left || x < -8000;
    controls.right = controls.right || x > 8000;
    controls.up = controls.up || y < -8000;
    controls.down = controls.down || y > 8000;
    controls.fire = controls.fire ||
                    SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH);
    controls.bomb = controls.bomb ||
                    SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_WEST);
    controls.pause = controls.pause ||
                     SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START);
    controls.start = controls.start ||
                     SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_START);
}

// ---- touch setup ---------------------------------------------------------
std::string g_settings_path;
bool g_touch_controls = false;
bool g_muted = false;
bool g_left_handed = false;
bool g_no_touch = false;
bool g_force_touch = false;
int g_hand_override = -1;   // -1 load, 0 right-handed, 1 left-handed

bool has_touch_device() {
    int count = 0;
    SDL_TouchID* ids = SDL_GetTouchDevices(&count);
    if (ids) SDL_free(ids);
    return count > 0;
}

void load_settings() {
    std::ifstream file(g_settings_path);
    std::string key;
    std::string value;
    while (file >> key >> value) {
        if (key == "hand") g_left_handed = (value == "left");
        if (key == "lang") {
            pulsar::i18n::set_language(value == "fr"
                                           ? pulsar::i18n::Language::French
                                           : pulsar::i18n::Language::English);
        }
    }
}

void save_settings() {
    if (g_settings_path.empty()) return;
    std::ofstream file(g_settings_path);
    if (file) {
        file << "hand " << (g_left_handed ? "left" : "right") << "\n";
        file << "lang " << (pulsar::i18n::english() ? "en" : "fr") << "\n";
    }
}

// ---- high scores -------------------------------------------------------
// The original game and the generated mode keep separate tables: a generated
// run must never overwrite the original's records, and vice versa.
std::string g_scores_path;
std::string g_scores_path_original;
std::string g_scores_path_generated;
std::array<pulsar::game::HighScore, pulsar::game::kHighScoreCount> g_highscores{};

void load_highscores() {
    if (g_scores_path.empty()) return;
    std::ifstream file(g_scores_path);
    std::string line;
    int slot = 0;
    while (slot < pulsar::game::kHighScoreCount && std::getline(file, line)) {
        if (line.empty()) continue;
        const std::size_t space = line.find(' ');
        if (space == std::string::npos) continue;
        const int score = std::atoi(line.substr(0, space).c_str());
        const std::string name = line.substr(space + 1);
        std::snprintf(g_highscores[slot].name, sizeof(g_highscores[slot].name),
                      "%s", name.c_str());
        g_highscores[slot].score = score;
        ++slot;
    }
}

// Pick the table that belongs to the data mode the player is in.
void select_highscores(bool generated) {
    g_scores_path = generated ? g_scores_path_generated : g_scores_path_original;
    g_highscores = {};
    load_highscores();
}

void dump_highscores() {
    std::printf("hiscores %s\n", g_scores_path.c_str());
    for (const auto& entry : g_highscores) {
        if (entry.name[0]) std::printf("  %05d %s\n", entry.score, entry.name);
    }
}

void save_highscores(
    const std::array<pulsar::game::HighScore, pulsar::game::kHighScoreCount>&
        table) {
    if (g_scores_path.empty()) return;
    std::ofstream file(g_scores_path);
    for (const auto& entry : table) {
        if (!entry.name[0]) continue;
        file << entry.score << ' ' << entry.name << '\n';
    }
}

bool settings_exist() {
    std::ifstream file(g_settings_path);
    return file.good();
}

void setup_settings() {
    char* dir = SDL_GetPrefPath("pulsar2", "pulsar2");
    if (dir) {
        g_settings_path = std::string(dir) + "settings.txt";
        g_scores_path_original = std::string(dir) + "hiscores.txt";
        g_scores_path_generated = std::string(dir) + "hiscores-generated.txt";
        SDL_free(dir);
    }
    load_settings();
    if (g_hand_override >= 0) g_left_handed = (g_hand_override == 1);
    if (g_force_touch) g_touch_controls = true;
    else if (g_no_touch) g_touch_controls = false;
    else g_touch_controls = has_touch_device();
}

// First-run choice: two large halves, selected with a finger (or L/R).
bool choose_hand(pulsar::platform::Sdl3Renderer& renderer) {
    while (true) {
        pulsar::gfx::Frame frame;
        frame.clear(0);
        for (int y = 42; y < 168; ++y) {
            for (int x = 8; x < 156; ++x) frame.at(x, y) = 4;
            for (int x = 164; x < 312; ++x) frame.at(x, y) = 4;
        }
        pulsar::gfx::draw_text(frame, pulsar::assets::font8x8, 56, 20,
                               pulsar::i18n::tr("CHOISIS TA MAIN", "CHOOSE YOUR HAND"), 7);
        pulsar::gfx::draw_text(frame, pulsar::assets::font8x8, 40, 76,
                               pulsar::i18n::tr("GAUCHER", "LEFT"), 7);
        pulsar::gfx::draw_text(frame, pulsar::assets::font8x8, 196, 76,
                               pulsar::i18n::tr("DROITIER", "RIGHT"), 7);
        pulsar::gfx::draw_text(frame, pulsar::assets::font8x8, 20, 96,
                               "croix a droite", 6);
        pulsar::gfx::draw_text(frame, pulsar::assets::font8x8, 176, 96,
                               "croix a gauche", 6);
        pulsar::gfx::draw_text(frame, pulsar::assets::font8x8, 96, 178,
                               "touche ton choix", 3);
        renderer.submit(frame);
        renderer.present();
        if (!renderer.pump_events()) return false;

        bool chosen = false;
        for (const auto key : renderer.key_presses()) {
            if (key == SDLK_L || key == SDLK_LEFT) {
                g_left_handed = true;
                chosen = true;
            }
            if (key == SDLK_R || key == SDLK_RIGHT) {
                g_left_handed = false;
                chosen = true;
            }
            if (key == SDLK_RETURN || key == SDLK_KP_ENTER) chosen = true;
        }
        int devices = 0;
        SDL_TouchID* ids = SDL_GetTouchDevices(&devices);
        if (ids) {
            for (int d = 0; d < devices && !chosen; ++d) {
                int count = 0;
                SDL_Finger** fingers = SDL_GetTouchFingers(ids[d], &count);
                if (!fingers) continue;
                for (int i = 0; i < count; ++i) {
                    g_left_handed = fingers[i]->x < 0.5f;
                    chosen = true;
                }
                SDL_free(fingers);
            }
            SDL_free(ids);
        }
        if (chosen) {
            save_settings();
            return true;
        }
        SDL_Delay(16);
    }
}

// Edges of the one-shot touch buttons.
struct TouchEvents {
    bool menu = false;
    // A finger is on the stick or the fire disc: the menu button hides while
    // it stays down, so nothing blinks.
    bool busy = false;
};

// Maps the drawn touch buttons to the game controls.
TouchEvents read_touch(Controls& controls,
                       const pulsar::platform::Sdl3Renderer& renderer) {
    if (!g_touch_controls) return TouchEvents{};
    static bool menu_previous = false;
    // Fingers that grabbed the stick and keep steering until they lift.
    static std::set<SDL_FingerID> stick_fingers;
    std::set<SDL_FingerID> seen;
    bool menu_now = false;
    bool fire_now = false;

    int devices = 0;
    SDL_TouchID* ids = SDL_GetTouchDevices(&devices);
    if (!ids) return TouchEvents{};
    for (int d = 0; d < devices; ++d) {
        int count = 0;
        SDL_Finger** fingers = SDL_GetTouchFingers(ids[d], &count);
        if (!fingers) continue;
        for (int i = 0; i < count; ++i) {
            const float x = fingers[i]->x;
            const float y = fingers[i]->y;
            seen.insert(fingers[i]->id);
            controls.start = true;
            for (const auto& button : renderer.touch_buttons()) {
                const bool inside =
                    x >= button.rect.x && x <= button.rect.x + button.rect.w &&
                    y >= button.rect.y && y <= button.rect.y + button.rect.h;
                // The stick is tested before the rectangle: a latched finger
                // keeps steering even when it slides outside.
                if (button.action == pulsar::platform::TouchAction::Stick) {
                    if (!inside && !stick_fingers.count(fingers[i]->id)) continue;
                } else if (!inside) {
                    continue;
                }
                switch (button.action) {
                    case pulsar::platform::TouchAction::Stick: {
                        // The capture area is the whole band; the maths use
                        // the disc that is drawn, so 30% of its radius is the
                        // dead zone and its rim is full deflection.
                        const SDL_FRect ref = renderer.stick_reference();
                        const float half_w = ref.w * 0.5f;
                        const float half_h = ref.h * 0.5f;
                        float nx = (x - (ref.x + half_w)) / half_w;
                        float ny = (y - (ref.y + half_h)) / half_h;
                        float length = std::sqrt(nx * nx + ny * ny);
                        stick_fingers.insert(fingers[i]->id);
                        if (length > 1.0f) {
                            nx /= length;
                            ny /= length;
                        }
                        constexpr float kDead = 0.30f;
                        if (ny < -kDead) controls.up = true;
                        if (ny > kDead) controls.down = true;
                        if (nx < -kDead) controls.left = true;
                        if (nx > kDead) controls.right = true;
                        break;
                    }
                    case pulsar::platform::TouchAction::Fire:
                        controls.fire = true;
                        fire_now = true;
                        break;
                    case pulsar::platform::TouchAction::Menu:
                        menu_now = true;
                        break;
                }
            }
        }
        SDL_free(fingers);
    }
    SDL_free(ids);
    for (auto it = stick_fingers.begin(); it != stick_fingers.end();) {
        it = seen.count(*it) ? std::next(it) : stick_fingers.erase(it);
    }
    TouchEvents events;
    events.menu = menu_now && !menu_previous;
    menu_previous = menu_now;
    events.busy = !stick_fingers.empty() || fire_now;
    return events;
}


pulsar::game::Input to_input(const Controls& controls) {
    pulsar::game::Input input;
    input.up = controls.up;
    input.down = controls.down;
    input.left = controls.left;
    input.right = controls.right;
    input.fire = controls.fire;
    input.bomb = controls.bomb;
    input.pause = controls.pause;
    input.start = controls.start;
    input.one = controls.one;
    input.two = controls.two;
    input.training = controls.training;
    input.erase = controls.erase;
    input.scores = controls.scores;
    return input;
}

bool write_ppm(const char* path, const pulsar::gfx::Frame& frame) {
    FILE* file = std::fopen(path, "wb");
    if (!file) return false;
    std::fprintf(file, "P6\n%d %d\n255\n", pulsar::gfx::Frame::kWidth,
                 pulsar::gfx::Frame::kHeight);
    const auto& palette = pulsar::gfx::rgba_palette();
    for (std::uint8_t index : frame.pixels) {
        const std::uint32_t rgba = palette[index & 7];
        const std::uint8_t rgb[3] = {static_cast<std::uint8_t>(rgba >> 16),
                                     static_cast<std::uint8_t>(rgba >> 8),
                                     static_cast<std::uint8_t>(rgba)};
        std::fwrite(rgb, 1, 3, file);
    }
    std::fclose(file);
    return true;
}

// The command reminder, over the frozen frame.  H, F1 or ? toggles it.
void draw_help_panel(pulsar::gfx::Frame& frame, bool touch,
                     const std::vector<std::string>& extra) {
    constexpr int kLeft = 16;
    constexpr int kRight = 304;
    constexpr int kTop = 18;
    constexpr int kBottom = 192;
    for (int y = kTop; y < kBottom; ++y) {
        for (int x = kLeft; x < kRight; ++x) {
            const bool border = (x == kLeft || x == kRight - 1 ||
                                 y == kTop || y == kBottom - 1);
            frame.at(x, y) = border ? 6 : 0;
        }
    }
    std::vector<std::string> lines = {
        pulsar::i18n::tr("COMMANDES", "CONTROLS"),
        pulsar::i18n::tr("Fleches / WASD   piloter", "Arrows / WASD   fly"),
        pulsar::i18n::tr("Espace / Z       tirer + bombe", "Space / Z        fire + bomb"),
        "P                pause",
        pulsar::i18n::tr("M                Muet", "M                mute"),
        pulsar::i18n::tr("Entree           demarrer", "Enter            start"),
        pulsar::i18n::tr("H / F1 / ?       cette aide", "H / F1 / ?       this help"),
        pulsar::i18n::tr("Echap            quitter", "Esc              quit"),
        pulsar::i18n::tr("Manette  stick, A ou X, Start", "Pad      stick, A or X, Start"),
        pulsar::i18n::tr("Tactile  disque, disque rouge,", "Touch    stick, fire disc,"),
        pulsar::i18n::tr("         MENU : code, version,", "         MENU: code, version,"),
        pulsar::i18n::tr("         main, son, aide, quitter", "         hand, sound, help, quit"),
    };
    std::size_t at = 8;
    for (const std::string& line : extra) {
        lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(at++), line);
    }
    int y = kTop + 8;
    for (std::size_t i = 0; i < lines.size(); ++i, y += 10) {
        const bool is_extra = i >= 8 && i < 8 + extra.size();
        const std::uint8_t colour = (i == 0) ? 3 : (is_extra ? 6 : 7);
        pulsar::gfx::draw_text(frame, pulsar::assets::font8x8, kLeft + 8, y,
                               lines[i].c_str(), colour);
    }
    (void)touch;
}

constexpr int kMenuLeft = 36;
constexpr int kMenuRight = 284;
constexpr int kMenuTop = 8;
constexpr int kMenuRow = 18;

// The phone's menu: big rows, one finger, drawn over the frozen game.
void draw_touch_menu(pulsar::gfx::Frame& frame,
                     const std::vector<std::string>& rows) {
    const int bottom = kMenuTop + 18 + static_cast<int>(rows.size()) * kMenuRow;
    for (int y = kMenuTop; y < bottom; ++y) {
        for (int x = kMenuLeft; x < kMenuRight; ++x) {
            const bool border = (x == kMenuLeft || x == kMenuRight - 1 ||
                                 y == kMenuTop || y == bottom - 1);
            frame.at(x, y) = border ? 6 : 0;
        }
    }
    pulsar::gfx::draw_text(frame, pulsar::assets::font8x8, kMenuLeft + 96,
                           kMenuTop + 5, "MENU", 3);
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const int y = kMenuTop + 18 + static_cast<int>(i) * kMenuRow;
        // A thin frame per row: each entry reads as a button.
        const int x0 = kMenuLeft + 6;
        const int x1 = kMenuRight - 7;
        const int y0 = y;
        const int y1 = y + kMenuRow - 4;
        for (int x = x0; x <= x1; ++x) {
            frame.at(x, y0) = 6;
            frame.at(x, y1) = 6;
        }
        for (int yy = y0; yy <= y1; ++yy) {
            frame.at(x0, yy) = 6;
            frame.at(x1, yy) = 6;
        }
        pulsar::gfx::draw_text(frame, pulsar::assets::font8x8, x0 + 6, y + 6,
                               rows[i].c_str(), 7);
    }
}

// The share-code prompt, over the frozen frame.  C opens it, Enter accepts,
// Escape cancels; the seven characters are typed with the OS keyboard.
void draw_code_entry(pulsar::gfx::Frame& frame, const std::string& buffer,
                     const std::string& error) {
    constexpr int kLeft = 32;
    constexpr int kRight = 288;
    constexpr int kTop = 62;
    constexpr int kBottom = 156;
    for (int y = kTop; y < kBottom; ++y) {
        for (int x = kLeft; x < kRight; ++x) {
            const bool border = (x == kLeft || x == kRight - 1 ||
                                 y == kTop || y == kBottom - 1);
            frame.at(x, y) = border ? 6 : 0;
        }
    }
    const auto centred = [&frame](int y, const std::string& text,
                                  std::uint8_t colour) {
        const int x = (pulsar::gfx::Frame::kWidth -
                       static_cast<int>(text.size()) * 8) / 2;
        pulsar::gfx::draw_text(frame, pulsar::assets::font8x8, x, y,
                               text.c_str(), colour);
    };
    centred(kTop + 12, pulsar::i18n::tr("CODE DE LA SERIE", "SERIES CODE"), 3);
    std::string shown;
    for (const char c : buffer) {
        shown.push_back(c);
        shown.push_back(' ');
    }
    shown.push_back('_');
    centred(kTop + 34, shown, 7);
    centred(kTop + 56,
            error.empty() ? pulsar::i18n::tr("ENTREE valider  ECHAP annuler", "ENTER confirm  ESC cancel") : error,
            error.empty() ? 6 : 1);
}
void draw_quit_prompt(pulsar::gfx::Frame& frame, bool touch) {
    constexpr int kLeft = 40;
    constexpr int kRight = 280;
    constexpr int kTop = 72;
    constexpr int kBottom = 132;
    const char* const kQuestion = pulsar::i18n::tr("Quitter le jeu ?", "Quit the game?");

    for (int y = kTop; y < kBottom; ++y) {
        for (int x = kLeft; x < kRight; ++x) {
            const bool border = (x == kLeft || x == kRight - 1 ||
                                 y == kTop || y == kBottom - 1);
            frame.at(x, y) = border ? 7 : 0;
        }
    }
    const int question_x = (pulsar::gfx::Frame::kWidth - 16 * 8) / 2;
    pulsar::gfx::draw_text(frame, pulsar::assets::font8x8, question_x, 82,
                           kQuestion, 7);
    if (touch) {
        // Two big finger targets instead of the O/N keys.
        const char* kLabels[2] = {pulsar::i18n::tr("OUI", "YES"), pulsar::i18n::tr("NON", "NO")};
        for (int side = 0; side < 2; ++side) {
            const int x0 = side == 0 ? 56 : 168;
            const int x1 = x0 + 96;
            const int y0 = 104;
            const int y1 = 124;
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    const bool border = (x == x0 || x == x1 - 1 ||
                                         y == y0 || y == y1 - 1);
                    frame.at(x, y) = border ? 7 : 4;
                }
            }
            pulsar::gfx::draw_text(frame, pulsar::assets::font8x8, x0 + 36,
                                   y0 + 5, kLabels[side], 7);
        }
    } else {
        const char* const kAnswer = pulsar::i18n::tr("O = Oui   N = Non", "O = Yes   N = No");
        const int answer_x = (pulsar::gfx::Frame::kWidth - 17 * 8) / 2;
        pulsar::gfx::draw_text(frame, pulsar::assets::font8x8, answer_x, 108,
                               kAnswer, 3);
    }
}

// Directory holding the running executable, or empty when it cannot be
// determined.  Linux exposes it through /proc; Windows has no such file, so
// GetModuleFileName is used instead of relying on the working directory.
std::string executable_dir() {
#ifdef _WIN32
    char module[MAX_PATH];
    const DWORD length = GetModuleFileNameA(nullptr, module, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) return {};
    return std::filesystem::path(std::string(module, length))
        .parent_path()
        .string();
#else
    std::error_code error;
    const auto executable = std::filesystem::read_symlink("/proc/self/exe",
                                                          error);
    if (error) return {};
    return executable.parent_path().string();
#endif
}

// Where a pack and the user's own binary are looked for.  The binary is the
// target source (docs/11); the pack remains the fixture and still supplies
// the object lists until they are read from the binary.
std::vector<std::string> pack_candidates() {
    std::vector<std::string> candidates;
    // Next to the executable first: launching the binary from another
    // directory used to fail with a message nobody sees from the desktop.
    // This runs before SDL_Init, so the path cannot come from SDL_GetBasePath.
    const std::string dir = executable_dir();
    if (!dir.empty()) {
        candidates.push_back(
            (std::filesystem::path(dir) / "game.dat").string());
    }
    for (const char* path : {"game.dat",
                             "/usr/share/pulsar2/game.dat",
                             "../share/pulsar2/game.dat"}) {
        candidates.push_back(path);
    }
#ifndef PULSAR_RELEASE
    // The v5 pack is a development fixture (placeholder shapes).  A release
    // build must not silently play it: it needs the player's pulsar.bin.
    candidates.push_back("work/game.dat");
#endif
    return candidates;
}

std::vector<std::string> binary_candidates() {
    std::vector<std::string> candidates;
    const std::string dir = executable_dir();
    if (!dir.empty()) {
        const std::filesystem::path base(dir);
        for (const char* name : {"pulsar.bin", "PULSAR.bin", "pulsar.k7",
                                 "PULSAR.k7", "pulsar2.k7", "PULSAR2.k7"}) {
            candidates.push_back((base / name).string());
        }
        // A cassette image downloaded from DCMOTO may keep its own name;
        // try any .k7 next to the executable, the loader picks the Pulsar
        // program out of the tape.
        std::error_code scan_error;
        for (const auto& entry :
             std::filesystem::directory_iterator(base, scan_error)) {
            const std::string ext = entry.path().extension().string();
            if (ext == ".k7" || ext == ".K7") {
                candidates.push_back(entry.path().string());
            }
        }
    }
    if (const char* home = std::getenv("HOME")) {
        const std::string base =
            std::string(home) + "/.local/share/pulsar2/";
        candidates.push_back(base + "pulsar.bin");
        candidates.push_back(base + "pulsar.k7");
        candidates.push_back(base + "PULSAR.k7");
    }
    candidates.push_back("pulsar.bin");
    candidates.push_back("PULSAR.bin");
    candidates.push_back("pulsar.k7");
    candidates.push_back("PULSAR.k7");
#ifndef PULSAR_RELEASE
    // A development build run from the repository finds the analysed image
    // without copying it around.  Never looked for in a release build.
    candidates.push_back("work/extract/PULSAR.bin");
    candidates.push_back("work/extract/pulsar.bin");
#endif
    return candidates;
}

bool load_pack(pulsar::data::GameData& data, const std::string& path) {
    std::string error;
    if (pulsar::data::load_game_data(path, data, error)) return true;
    std::fprintf(stderr, "%s\n", error.c_str());
    return false;
}

// First pack found in the usual places; an empty string when there is none.
std::string find_pack(pulsar::data::GameData& data) {
    std::string error;
    for (const std::string& path : pack_candidates()) {
        if (pulsar::data::load_game_data(path, data, error)) return path;
        if (g_debug) std::fprintf(stderr, "%s\n", error.c_str());
    }
    return {};
}

void report_machine(const std::string& path,
                    const pulsar::data::MachineImageInfo& info) {
    if (!g_debug) return;
    std::fprintf(stderr, "levels decoded from %s (load $%04X%s, %s)\n",
                 path.c_str(), info.load_address,
                 info.container ? ", container header stripped" : "",
                 info.to7 ? "TO7 image, unvalidated" : "TO7/70");
}

bool load_data(pulsar::data::GameData& data, const std::string& binary_option,
               const std::string& pack_option,
               const std::string& preferred = std::string(),
               bool allow_generated = true) {
    std::string error;

    if (!pack_option.empty() && !binary_option.empty()) {
        std::fprintf(stderr, "choose either --binary or --pack\n");
        return false;
    }
    if (g_force_generated) {
        pulsar::data::generate_game_data(data, g_seed);
        std::fprintf(stderr, "generated levels (seed %u, code %s)\n",
                     static_cast<unsigned>(data.generation.seed),
                     pulsar::data::seed_code(data.generation.seed).c_str());
        return true;
    }

    // --pack keeps the old path: the committed v5 pack is the regression
    // fixture, byte for byte.
    if (!pack_option.empty()) return load_pack(data, pack_option);

    // The user's own binary: the one asked for, or the first of the usual
    // places that really decodes (a probe, so an Android asset path works
    // too).  A missing file is only reported when it was named.
    std::vector<std::string> tried;
    if (!binary_option.empty()) {
        tried.push_back(binary_option);
    } else {
        // Android passes the copy the player picked earlier; it comes first.
        if (!preferred.empty()) tried.push_back(preferred);
        for (const std::string& path : binary_candidates()) {
            tried.push_back(path);
        }
    }
    // The same file can be named twice (next to the executable and in the
    // working directory); keep one entry so a failure is not repeated.
    std::vector<std::string> keys;
    std::vector<std::string> unique;
    for (const std::string& path : tried) {
        std::error_code ec;
        std::string key =
            std::filesystem::absolute(path, ec).lexically_normal().string();
        if (ec) key = path;
        if (std::find(keys.begin(), keys.end(), key) != keys.end()) continue;
        keys.push_back(key);
        unique.push_back(path);
    }
    tried.swap(unique);

    for (const std::string& path : tried) {
        pulsar::data::MachineImageInfo info;
        if (!pulsar::data::load_from_machine(path, data, &info, error)) {
            std::error_code ec;
            const bool exists = std::filesystem::is_regular_file(path, ec);
            // A file that is there but does not decode is worth reporting:
            // otherwise "no game file found" hides a protected, foreign or
            // damaged image.  A file that is simply absent stays quiet.
            if (!binary_option.empty() || exists) {
                // Most loader errors already name the file; the MO5 and
                // no-tape messages do not, so add the path only then.
                if (error.find(path) != std::string::npos) {
                    std::fprintf(stderr, "%s\n", error.c_str());
                } else {
                    std::fprintf(stderr, "%s: %s\n", path.c_str(),
                                 error.c_str());
                }
            }
            if (!binary_option.empty()) return false;
            continue;
        }
        report_machine(path, info);
        return true;
    }

    if (find_pack(data).empty()) {
        // No binary and no pack: the port's own nine levels keep the game
        // playable (docs/11 step 5).
        if (!allow_generated) return false;
        pulsar::data::generate_game_data(data, g_seed);
        std::fprintf(stderr,
                     "no usable game file: generated levels %s (seed %u); put "
                     "pulsar.bin or a readable .k7 next to the executable for "
                     "the original game\n",
                     pulsar::data::seed_code(data.generation.seed).c_str(),
                     static_cast<unsigned>(data.generation.seed));
        return true;
    }
    // The pack is the development fixture: say so, because its sprites are
    // port-original placeholders, not the game's shapes.
    std::fprintf(stderr,
                 "no pulsar.bin found: using the game.dat fixture with "
                 "placeholder shapes\n");
    return true;
}

// Render a whole level, one screen at a time, side by side, into a PPM.
// `objects` adds the enemies placed by the level's own table, which is how a
// level is validated without playing it.
bool write_strip(const pulsar::data::GameData& data, int level, const char* path,
                 bool objects) {
    pulsar::game::Game game(data);
    pulsar::gfx::Frame frame;
    game.debug_enter_level(level - 1);
    if (objects) {
        game.debug_objects_only(true);
    } else {
        game.debug_terrain_only(true);
    }
    const int length = game.level_length();
    const int width = length;
    std::vector<std::uint8_t> strip(static_cast<std::size_t>(width) * 200 * 3, 0);
    for (int x0 = 0; x0 < length; x0 += pulsar::gfx::Frame::kWidth) {
        game.debug_set_scroll(static_cast<float>(x0));
        game.render(frame);
        const int copy = std::min(pulsar::gfx::Frame::kWidth, length - x0);
        for (int y = 0; y < 200; ++y) {
            for (int x = 0; x < copy; ++x) {
                const std::uint32_t rgba = pulsar::gfx::rgba_palette()[frame.at(x, y)];
                const std::size_t o =
                    (static_cast<std::size_t>(y) * width + x0 + x) * 3;
                strip[o] = static_cast<std::uint8_t>(rgba >> 16);
                strip[o + 1] = static_cast<std::uint8_t>(rgba >> 8);
                strip[o + 2] = static_cast<std::uint8_t>(rgba);
            }
        }
    }
    std::FILE* file = std::fopen(path, "wb");
    if (!file) return false;
    std::fprintf(file, "P6\n%d %d\n255\n", width, 200);
    std::fwrite(strip.data(), 1, strip.size(), file);
    std::fclose(file);
    std::printf("%s (%dx200)%s\n", path, width, objects ? " with objects" : "");
    return true;
}

// Headless run used to check the rendering without a display: plays a scripted
// scenario and writes one PPM per requested tick.
//
// `--demo dir` runs 720 ticks and writes six frames.
int run_demo(const pulsar::data::GameData& data, const std::string& dir) {
    pulsar::game::Game game(data);
    game.set_invulnerable(true);      // so the capture is a live frame, not a game over
    pulsar::gfx::Frame frame;
    const int shots[] = {1, 50, 130, 260, 300, 320, 500, 620, 650, 680, 700, 730};
    int next = 0;
    for (int tick = 0; tick <= 760; ++tick) {
        pulsar::game::Input input;
        if (tick == 32) input.start = true;                // leave the title
        if (tick == 60) input.fire = true;                 // start the game
        if (tick > 120) {
            input.up = ((tick / 55) % 3) == 1;
            input.down = ((tick / 55) % 3) == 0;
        }
        if (tick > 120 && (tick % 7) == 0) input.fire = true;
        if (tick > 200 && (tick % 60) == 0) input.bomb = true;
        game.update(input);
        game.take_sound();
        if (next < static_cast<int>(sizeof(shots) / sizeof(shots[0])) && tick == shots[next]) {
            game.render(frame);
            char path[512];
            std::snprintf(path, sizeof(path), "%s/frame_%03d.ppm", dir.c_str(),
                          tick);
            if (!write_ppm(path, frame)) return 1;
            std::printf("%s\n", path);
            ++next;
        }
    }
    return 0;
}

}  // namespace

int run_idle(const pulsar::data::GameData& data, int ticks) {
    pulsar::game::Game game(data);
    pulsar::game::Input input;
    for (int t = 0; t <= ticks; ++t) {
        if (t == 10) input.start = true;
        if (t == 20) { input.start = false; input.fire = true; }
        if (t == 21) input.fire = false;
        game.update(input);
        game.take_sound();
        if (t % 500 == 0) {
            std::printf("tick %5d level %d scroll %5d/%5d lives %d\n",
                        t, game.level() + 1, game.scroll_pos(),
                        game.level_length(), game.lives());
        }
    }
    return 0;
}

int run_autopilot(pulsar::data::GameData& data, int level, int ticks) {
    pulsar::game::Game game(data);
    if (data.generated) {
        game.set_level_grower([&data] {
            pulsar::data::append_generated_group(data);
        });
    }
    game.set_rockets_lateral(g_lateral_rockets);
    game.set_infinite_lives(g_infinite_lives);
    game.debug_enter_level(level - 1);
    int lives = game.lives();
    int shown_level = game.level();
    for (int t = 0; t <= ticks; ++t) {
        const pulsar::game::Input input = game.autopilot_input();
        game.update(input);
        game.take_sound();
        if (game.level() != shown_level) {
            // A level boundary is visible in the headless run so a fresh
            // start (level 5 to 6) can be checked: scroll 0, ship at the left.
            std::printf("LEVEL %d -> %d at tick %d scroll %d ship %.0f,%.0f\n",
                        shown_level + 1, game.level() + 1, t,
                        game.scroll_pos(), game.ship_x(), game.ship_y());
            shown_level = game.level();
        }
        if (game.lives() < lives) {
            const int center = game.scroll_pos() + static_cast<int>(game.ship_x());
            std::printf("DEATH tick %d level %d scroll %d ship %.0f,%.0f "
                        "floor %d roof %d lives %d\n",
                        t, game.level() + 1, game.scroll_pos(), game.ship_x(),
                        game.ship_y(), game.ground_at_pixel(center),
                        game.ceiling_at_pixel(center), game.lives());
            lives = game.lives();
        }
        if (t % 500 == 0) {
            std::printf("tick %5d level %d scroll %5d/%5d ship %.0f,%.0f lives %d\n",
                        t, game.level() + 1, game.scroll_pos(),
                        game.level_length(), game.ship_x(), game.ship_y(),
                        game.lives());
        }
    }
    return 0;
}

// Headless check of the game flow: prints the state every `step` ticks.
int run_state(const pulsar::data::GameData& data, int ticks, int step) {
    pulsar::game::Game game(data);
    game.set_invulnerable(true);
    pulsar::game::Input input;
    for (int t = 0; t <= ticks; ++t) {
        if (t == 10) input.start = true;
        if (t == 20) { input.start = false; input.fire = true; }
        if (t == 21) input.fire = false;
        // keep the ship away from the ground so the flow can be observed
        if (t > 21) {
            input.up = true;                 // hug the ceiling: safest spot
            input.down = false;
            input.fire = (t % 4) == 0;
        }
        game.update(input);
        game.take_sound();
        if (t % step == 0) {
            std::printf("tick %5d  state %d  level %d  scroll %5d/%5d  "
                        "score %d  lives %d\n",
                        t, static_cast<int>(game.state()), game.level() + 1,
                        game.scroll_pos(), game.level_length(), game.score(),
                        game.lives());
        }
    }
    return 0;
}

// One page of usage: the game itself, then every debug and test switch.
void print_help() {
    std::printf(
        "Pulsar II - native port of the 1984 Loriciels game for the Thomson\n"
        "TO7/TO7-70.  It plays the game from data extracted from the original\n"
        "cassette; there is no emulation, BIOS or ROM image.\n"
        "\n"
        "usage: pulsar2 [option]\n"
        "\n"
        "Playing:\n"
        "  (no option)              the game, as on the machine (windowed 3x)\n"
        "\n"
        "Keys:\n"
        "  arrows / WASD            fly\n"
        "  space / Z                fire (the shot and the bomb)\n"
        "  P                        pause\n"
        "  M                        toggle the sound\n"
        "  C                        type a generated-levels share code\n"
        "  F11                      fullscreen on/off\n"
        "  Esc                      quit (asks O/N; --no-confirm skips it)\n"
        "\n"
        "Start-up options (off by default):\n"
        "  --fullscreen, --full-screen   start in fullscreen\n"
        "  --mute                        start silent (M toggles at run time)\n"
        "  --lang fr|en                  interface language (default: locale)\n"
        "\n"
        "Game data:\n"
        "  the levels, objects and sprites are decoded from your own\n"
        "  pulsar.bin or cassette image .k7 (next to the executable,\n"
        "  ./pulsar.bin, ./pulsar.k7 or ~/.local/share/pulsar2/); no game\n"
        "  data ships with it\n"
        "  --code CODE              generated levels of a shared code\n"
        "  --seed N                 numeric seed for the generated levels\n"
        "  --generated              force the generated levels\n"
        "  (in game, C types the code too; the same code replays the same\n"
        "   levels on every platform, including Android and Sailfish)\n"
        "\n"
#ifndef PULSAR_RELEASE
        "Debug and test (never needed to play):\n"
        "  --binary <file>          decode pulsar.bin or a .k7 cassette\n"
        "  --pack <game.dat>        use the pack instead (regression fixture)\n"
        "  --dump-objects           print the decoded level object tables\n"
        "  --dump-sprites           print the decoded sprites as char art\n"
        "  --profile <level> <out>  dump ground/ceiling rows per column\n"
        "  --attract-shot <out.ppm> demo, key, the screen that comes back\n"
        "  --debug                  stderr: deaths and rocket launches\n"
        "  --fps                    report the real frame rate\n"
        "  --no-confirm             Escape quits at once\n"
        "  --infinite-lives         collisions still explode, no life is lost\n"
        "  --start-level N          start a run on level N (1..9), for testing\n"
        "  --lateral-rockets        rockets aim at the ship (not the original)\n"
        "  --autopilot-play         the ship flies itself in the window\n"
        "  --fast N                 N machine ticks per drawn frame (default 1)\n"
        "\n"
        "Captures:\n"
        "  --strips <dir>           every level as one strip, enemies placed\n"
        "  --strip <level> <out.ppm>  one level; --objects adds the enemies\n"
        "  --terrain <level> <pixel> <out.ppm> [--terrain-only]\n"
        "                                       one screen\n"
        "  --quit-prompt <out.ppm>\n"
        "\n"
        "Headless runs (regressions):\n"
        "  --state <ticks>          state every 500 ticks\n"
        "  --idle <ticks>           let the game run\n"
        "  --autopilot <level> <ticks>\n"
        "  --demo <dir>             scripted frames, one PPM per tick listed\n"
        "\n"
#endif
        "  -h, --help               this message\n"
        "  --license                GPL and the original game notice\n");
}

// Short version of NOTICE: the port's licence and the original game's rights.
void print_license() {
    std::printf(
        "Pulsar II - native port\n"
        "Copyright (C) 2026 the Pulsar II port authors\n"
        "\n"
        "This port is free software: you can redistribute it and/or modify it\n"
        "under the terms of the GNU General Public License as published by the\n"
        "Free Software Foundation, either version 3 of the License, or (at your\n"
        "option) any later version.  See LICENSE.\n"
        "\n"
        "Pulsar II is (C) 1984 Loriciels, author Pascal Pellier.\n"
        "All rights reserved.  This port ships no part of the original program:\n"
        "no binary, cassette image, level data or artwork.  It reads the\n"
        "player's own pulsar.bin or .k7 and decodes the game from it at\n"
        "run time.\n");
}

int main(int argc, char** argv) {
    bool confirm_quit_on_escape = true;
    bool lateral_rockets = false;
    bool infinite_lives = false;
    int start_level = 1;
#ifndef PULSAR_RELEASE
    bool with_objects = false;
#endif
    bool autopilot_play = false;
    int fast = 1;
    bool report_fps = false;
    bool debug = false;
    bool start_muted = false;
    bool start_fullscreen = false;
#ifdef PULSAR_WAYLAND_SHM
    // Sailfish has no desktop decorations worth keeping: start fullscreen,
    // with the integer-scaled picture and its black touch bands.
    start_fullscreen = true;
    // The phone's speaker is unforgiving: start silent, so the first launch
    // never blasts before the player has found the speaker button.
    start_muted = true;
#endif
    std::string binary_option;
    std::string pack_option;
    pulsar::data::GameData game_data;
    for (int i = 1; i < argc; ++i) {
#ifndef PULSAR_RELEASE
        if (std::string(argv[i]) == "--no-confirm") {
            confirm_quit_on_escape = false;
        } else if (std::string(argv[i]) == "--binary" && i + 1 < argc) {
            binary_option = argv[++i];
        } else if (std::string(argv[i]) == "--pack" && i + 1 < argc) {
            pack_option = argv[++i];
        } else if (std::string(argv[i]) == "--lateral-rockets") {
            lateral_rockets = true;
        } else if (std::string(argv[i]) == "--infinite-lives") {
            infinite_lives = true;
        } else if (std::string(argv[i]) == "--objects") {
            with_objects = true;
        } else if (std::string(argv[i]) == "--fps") {
            report_fps = true;
        } else if (std::string(argv[i]) == "--debug") {
            debug = true;
        } else if (std::string(argv[i]) == "--autopilot-play") {
            autopilot_play = true;
        } else if (std::string(argv[i]) == "--start-level" && i + 1 < argc) {
            start_level = std::atoi(argv[i + 1]);
            if (start_level < 1) start_level = 1;
            if (start_level > 9) start_level = 9;
            ++i;
        } else if (std::string(argv[i]) == "--fast" && i + 1 < argc) {
            fast = std::atoi(argv[i + 1]);
            if (fast < 1) fast = 1;
            ++i;
        } else
#endif
        if (std::string(argv[i]) == "-h" ||
            std::string(argv[i]) == "--help") {
            print_help();
            return 0;
        } else if (std::string(argv[i]) == "--license") {
            print_license();
            return 0;
        } else if (std::string(argv[i]) == "--lang" && i + 1 < argc) {
            const std::string value = argv[i + 1];
            pulsar::i18n::set_language(
                value.rfind("fr", 0) == 0 ? pulsar::i18n::Language::French
                                          : pulsar::i18n::Language::English);
            ++i;
        } else if (std::string(argv[i]) == "--mute") {
            start_muted = true;
        } else if (std::string(argv[i]) == "--fullscreen" ||
                   std::string(argv[i]) == "--full-screen") {
            start_fullscreen = true;
        } else if (std::string(argv[i]) == "--left-handed") {
            g_hand_override = 1;
        } else if (std::string(argv[i]) == "--right-handed") {
            g_hand_override = 0;
        } else if (std::string(argv[i]) == "--touch-controls") {
            g_force_touch = true;
        } else if (std::string(argv[i]) == "--no-touch-controls") {
            g_no_touch = true;
        } else if (std::string(argv[i]) == "--generated") {
            g_force_generated = true;
        } else if (std::string(argv[i]) == "--seed" && i + 1 < argc) {
            g_seed = static_cast<std::uint32_t>(
                std::strtoul(argv[++i], nullptr, 0));
        } else if (std::string(argv[i]) == "--code" && i + 1 < argc) {
            std::uint32_t code_seed = 0;
            if (!pulsar::data::parse_seed_code(argv[++i], code_seed)) {
                std::fprintf(stderr,
                             "invalid code: %s (seven letters/digits)\n",
                             argv[i]);
                return 1;
            }
            g_seed = code_seed;
#ifdef PULSAR_RELEASE
        } else {
            std::fprintf(stderr, "unknown option: %s (try --help)\n", argv[i]);
            return 1;
        }
#else
        }
#endif
    }

    g_lateral_rockets = lateral_rockets;
    g_infinite_lives = infinite_lives;
    g_autopilot_play = autopilot_play;
    g_fast = fast;
    g_report_fps = report_fps;
    g_debug = debug;
    g_start_muted = start_muted;
    g_muted = g_start_muted;
    g_start_fullscreen = start_fullscreen;

    // The headless and capture modes are test tools: keep their diagnostics
    // on.  They are found by name, not by position, because --binary and
    // --pack may come first (or last).
    int mode = 0;
    for (int i = 1; i < argc && mode == 0; ++i) {
        for (const char* name : {"--state", "--idle", "--autopilot", "--demo",
                                 "--strip", "--strips", "--profile",
                                 "--terrain",
                                 "--quit-prompt", "--stream-vram",
                                 "--dump-objects", "--dump-sprites",
                                 "--attract-shot",
                                 "--menu-test",
                                 "--screens"}) {
            if (std::string(argv[i]) == name) {
                mode = i;
                break;
            }
        }
    }
    const bool headless = mode != 0;
    pulsar::game::set_debug_messages(g_debug || headless);

    // The renderer is needed before loading on Android: both the preference
    // directory and the system file dialog come from the running app.
    pulsar::platform::Sdl3Renderer renderer;

#if defined(__ANDROID__)
    if (!renderer.init("Pulsar II", 3, g_start_fullscreen)) return 1;
    setup_settings();
    std::string data_file;
    {
        char* dir = SDL_GetPrefPath("pulsar2", "pulsar2");
        if (dir) {
            data_file = std::string(dir) + "pulsar.bin";
            SDL_free(dir);
        }
    }
    // No data yet: ask for the player's own pulsar.bin or cassette image, or
    // play the port's generated levels.  A picked file that does not decode
    // brings the picker back instead of closing the app.
    while (!load_data(game_data, binary_option, pack_option, data_file,
                      false)) {
        const auto choice =
            pulsar::platform::ask_for_data_file(renderer, data_file);
        if (choice == pulsar::platform::DataChoice::Quit) return 1;
        if (choice == pulsar::platform::DataChoice::Generated) {
            pulsar::data::generate_game_data(game_data, g_seed);
            std::fprintf(stderr, "generated levels (seed %u, code %s)\n",
                         static_cast<unsigned>(game_data.generation.seed),
                         pulsar::data::seed_code(
                             game_data.generation.seed).c_str());
            break;
        }
        // The picked file is copied to data_file; the loop tries it again.
    }
    select_highscores(game_data.generated);
#else
    // Loaded after the options: --binary and --pack choose the source, and
    // --debug decides whether the search failures are printed.
    if (!load_data(game_data, binary_option, pack_option)) return 1;
#endif

#ifndef PULSAR_RELEASE
    if (mode > 0 && argc > mode + 1 && std::string(argv[mode]) == "--state") {
        return run_state(game_data, std::atoi(argv[mode + 1]), 500);
    }
    if (mode > 0 && argc > mode + 1 && std::string(argv[mode]) == "--idle") {
        return run_idle(game_data, std::atoi(argv[mode + 1]));
    }
    if (mode > 0 && argc > mode + 2 &&
        std::string(argv[mode]) == "--autopilot") {
        return run_autopilot(game_data, std::atoi(argv[mode + 1]),
                             std::atoi(argv[mode + 2]));
    }
    if (mode > 0 && argc > mode + 1 && std::string(argv[mode]) == "--demo") {
        return run_demo(game_data, argv[mode + 1]);
    }
    if (mode > 0 && argc > mode + 1 &&
        std::string(argv[mode]) == "--quit-prompt") {
        // Headless render of the quit confirmation, for visual checks.
        pulsar::game::Game game(game_data);
        pulsar::gfx::Frame frame;
        game.render(frame);
        draw_quit_prompt(frame, g_force_touch || g_touch_controls);
        if (!write_ppm(argv[mode + 1], frame)) return 1;
        std::printf("%s\n", argv[mode + 1]);
        return 0;
    }
    if (mode > 0 && argc > mode + 2 && std::string(argv[mode]) == "--strip") {
        // --strip <level> <out.ppm> [--objects]: the whole level, as one
        // image, rendered by the game itself, one screen at a time.
        return write_strip(game_data, std::atoi(argv[mode + 1]),
                           argv[mode + 2], with_objects)
                   ? 0
                   : 1;
    }
    if (mode > 0 && argc > mode + 2 &&
        std::string(argv[mode]) == "--profile") {
        // --profile <level> <out.txt>: one "ground ceiling" pair per column,
        // for the generated-level checks (no PPM edge ambiguity).
        const int index = std::atoi(argv[mode + 1]) - 1;
        if (index < 0 ||
            index >= static_cast<int>(game_data.levels.size())) {
            std::fprintf(stderr, "no level %s\n", argv[mode + 1]);
            return 1;
        }
        const pulsar::data::LevelData& level = game_data.levels[index];
        std::FILE* file = std::fopen(argv[mode + 2], "w");
        if (!file) {
            std::fprintf(stderr, "cannot write %s\n", argv[mode + 2]);
            return 1;
        }
        for (std::size_t x = 0; x < level.ground.size(); ++x) {
            const int ceiling =
                x < level.ceiling.size() ? level.ceiling[x] : -1;
            std::fprintf(file, "%d %d\n", level.ground[x], ceiling);
        }
        std::fclose(file);
        std::printf("%s (%zu columns)\n", argv[mode + 2],
                    level.ground.size());
        return 0;
    }
    if (mode > 0 && argc > mode + 1 &&
        std::string(argv[mode]) == "--strips") {
        // --strips <dir>: every level with its enemies, for validation.
        const std::string dir = argv[mode + 1];
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        for (int level = 1; level <= pulsar::game::kLevels; ++level) {
            char path[1024];
            std::snprintf(path, sizeof(path), "%s/level_%02d.ppm", dir.c_str(),
                          level);
            if (!write_strip(game_data, level, path, true)) return 1;
        }
        return 0;
    }
    if (mode > 0 && argc > mode + 1 &&
        std::string(argv[mode]) == "--attract-shot") {
        // Attract mode -> key -> the screen the player gets back.  Regression
        // for "the title logo must come back".
        pulsar::game::Game game(game_data);
        pulsar::gfx::Frame frame;
        pulsar::game::Input quiet;
        for (int tick = 0; tick < 700; ++tick) {
            game.update(quiet);
            game.take_sound();
        }
        std::printf("before key: demo=%d state=%d\n", (int)game.demo(),
                    (int)game.state());
        pulsar::game::Input key;
        key.fire = true;
        game.update(key);
        std::printf("after key:  demo=%d state=%d\n", (int)game.demo(),
                    (int)game.state());
        game.render(frame);
        if (!write_ppm(argv[mode + 1], frame)) return 1;
        std::printf("%s\n", argv[mode + 1]);
        return 0;
    }
    if (mode > 0 && std::string(argv[mode]) == "--dump-objects") {
        // The level data as the loader built it, for
        // tools/check_object_tables.py: one header per level, then its
        // records.
        for (int level = 0; level < pulsar::game::kLevels; ++level) {
            const pulsar::data::LevelData& data = game_data.levels[level];
            std::printf("L%d start=%u colour=%u width=%u objects=%zu\n",
                        level + 1, data.start_column, data.colour, data.width,
                        data.objects.size());
            for (const pulsar::data::ObjectRecord& object : data.objects) {
                std::printf("%u %u %u\n", object.type, object.variant,
                            object.column);
            }
        }
        return 0;
    }
    if (mode > 0 && std::string(argv[mode]) == "--dump-sprites") {
        // Every decoded shape as the char art tools/sprites.py used to bake
        // into src/assets: the checker compares the two.
        for (std::size_t index = 0; index < pulsar::data::kSpriteCount;
             ++index) {
            const auto id = static_cast<pulsar::data::SpriteId>(index);
            const pulsar::gfx::Sprite& sprite = game_data.sprites.sprites[index];
            std::printf("# %s %d %d\n", pulsar::data::sprite_name(id),
                        sprite.width, sprite.height);
            for (int row = 0; row < sprite.height; ++row) {
                for (int col = 0; col < sprite.width; ++col) {
                    const std::uint8_t pixel =
                        sprite.pixels[static_cast<std::size_t>(row) *
                                          sprite.width +
                                      col];
                    std::printf("%c", pixel == pulsar::gfx::kSpriteTransparent
                                          ? '.'
                                          : static_cast<char>('0' + pixel));
                }
                std::printf("\n");
            }
        }
        return 0;
    }
    if (mode > 0 && argc > mode + 3 &&
        std::string(argv[mode]) == "--stream-vram") {
        // --stream-vram <level> <out>: dump the shape plane after every call,
        // so the C++ painter can be compared with the ROM harness frame by
        // frame, byte by byte.
        std::ifstream file(argv[mode + 3], std::ios::binary);
        std::vector<std::uint8_t> raw((std::istreambuf_iterator<char>(file)),
                                      std::istreambuf_iterator<char>());
        if (raw.size() < 5) {
            std::fprintf(stderr, "%s: cannot read\n", argv[mode + 3]);
            return 1;
        }
        const std::size_t length = (raw[1] << 8) | raw[2];
        const std::uint16_t address = (raw[3] << 8) | raw[4];
        std::vector<std::uint8_t> bytes(raw.begin() + 5, raw.end());
        bytes.resize(length);
        pulsar::data::MachineImage image;
        image.load(bytes, address);
        pulsar::data::build_mirrored_banks(image);
        if (std::string(argv[mode + 2]) == std::string(argv[mode + 3])) {
            std::fprintf(stderr, "%s: refusing to overwrite the input\n",
                         argv[mode + 2]);
            return 1;
        }
        const int level = std::atoi(argv[mode + 1]) - 1;
        pulsar::data::write_vram_frames(image, level, argv[mode + 2]);
        return 0;
    }
    if (mode > 0 && std::string(argv[mode]) == "--menu-test") {
        // Checks that one press of fire opens the menu without starting a
        // game on the same key, which used to flash the menu.
        pulsar::game::Game game(game_data);
        pulsar::game::Input fire;
        fire.fire = true;
        game.force_state(pulsar::game::State::Title);
        game.update(fire);
        std::printf("after press: state %d\n", (int)game.state());
        game.update(fire);                      // still held
        std::printf("still held:  state %d\n", (int)game.state());
        pulsar::game::Input nothing;
        game.update(nothing);                   // released
        std::printf("released:    state %d\n", (int)game.state());
        game.update(fire);                      // a new press: starts
        std::printf("new press:   state %d (playing=%d)\n", (int)game.state(),
                    (int)pulsar::game::State::Playing);

        // Menu choices go through to_input, the layer that used to drop them.
        pulsar::game::Game menu_game(game_data);
        menu_game.force_state(pulsar::game::State::Menu);
        Controls two_players;
        two_players.two = true;
        menu_game.update(to_input(two_players));
        std::printf("menu <2>:    players=%d\n", menu_game.players());
        Controls practice;
        practice.training = true;
        menu_game.update(to_input(practice));
        std::printf("menu <E>:    training=%d state=%d score_eligible=%d\n",
                    (int)menu_game.training(), (int)menu_game.state(),
                    (int)menu_game.score_eligible());

        // A normal run stays eligible.
        pulsar::game::Game normal(game_data);
        normal.force_state(pulsar::game::State::Menu);
        Controls start_fire;
        start_fire.fire = true;
        normal.update(to_input(start_fire));
        std::printf("normal run:  score_eligible=%d\n",
                    (int)normal.score_eligible());

        // --start-level reaches level 5 directly.
        pulsar::game::Game skipped(game_data);
        skipped.set_start_level(5);
        skipped.force_state(pulsar::game::State::Menu);
        skipped.update(to_input(start_fire));
        std::printf("start-level 5: level=%d\n", skipped.level() + 1);

        // Shooting the level-5 flower ends the level instead of letting the
        // ship fly into the closed chamber.
        pulsar::game::Game flower(game_data);
        flower.debug_enter_level(4);
        flower.debug_kill_boss();
        pulsar::game::Input quiet;
        for (int i = 0; i < 60; ++i) flower.update(quiet);
        std::printf("flower shot: level=%d scroll=%d (explosion en cours)\n",
                    flower.level() + 1, flower.scroll_pos());
        for (int i = 0; i < 80; ++i) flower.update(quiet);
        std::printf("after boom:  level=%d scroll=%d invuln=%d\n",
                    flower.level() + 1, flower.scroll_pos(),
                    (int)flower.invulnerable_ticks());

        // Attract mode: no input for ten seconds starts the demo.
        pulsar::game::Game idle_game(game_data);
        pulsar::game::Input silence;
        for (int i = 0; i < 700; ++i) idle_game.update(silence);
        std::printf("after idle:  demo=%d state=%d\n",
                    (int)idle_game.demo(), (int)idle_game.state());
        pulsar::game::Input stop;
        stop.fire = true;
        idle_game.update(stop);
        std::printf("after key:   demo=%d state=%d\n",
                    (int)idle_game.demo(), (int)idle_game.state());

        // Name entry: type four letters, erase one.
        pulsar::game::Game typing_game(game_data);
        typing_game.force_state(pulsar::game::State::NameEntry);
        pulsar::game::Input typing;
        typing.text = "MANU";
        typing_game.update(typing);
        std::printf("name typed:  %s\n", typing_game.name_entry());
        pulsar::game::Input erase;
        erase.erase = true;
        typing_game.update(erase);
        std::printf("after erase: %s\n", typing_game.name_entry());
        return 0;
    }
    if (mode > 0 && argc > mode + 1 &&
        std::string(argv[mode]) == "--screens") {
        // --screens <dir>: the menu and the two score screens, for a look.
        const std::string dir = argv[mode + 1];
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        std::array<pulsar::game::HighScore, pulsar::game::kHighScoreCount>
            sample{};
        const char* names[5] = {"MANU", "PASCAL", "JEAN", "ZOE", "ALEX"};
        const int scores[5] = {48210, 39120, 25400, 12750, 8300};
        for (int i = 0; i < 5; ++i) {
            std::snprintf(sample[i].name, sizeof(sample[i].name), "%s",
                          names[i]);
            sample[i].score = scores[i];
        }
        pulsar::game::Game game(game_data);
        game.set_highscores(sample);
        pulsar::gfx::Frame frame;
        // Render the title first: the menu then has to erase it completely.
        game.force_state(pulsar::game::State::Title);
        game.render(frame);
        write_ppm((dir + "/title.ppm").c_str(), frame);
        game.force_state(pulsar::game::State::Menu);
        game.render(frame);
        write_ppm((dir + "/menu.ppm").c_str(), frame);
        game.force_state(pulsar::game::State::NameEntry);
        pulsar::game::Input typing;
        typing.text = "MANU";
        game.update(typing);
        game.render(frame);
        write_ppm((dir + "/name.ppm").c_str(), frame);
        game.force_state(pulsar::game::State::HighScores);
        game.render(frame);
        write_ppm((dir + "/scores.ppm").c_str(), frame);
        // One frame with the command reminder.
        pulsar::gfx::Frame help_frame;
        game.render(help_frame);
        draw_help_panel(help_frame, false, {
            pulsar::i18n::tr("C  entrer un code", "C  enter a code"),
            pulsar::i18n::tr("G  revenir a l'original", "G  back to the original"),
            "CODE 3BNAAAA",
            pulsar::i18n::tr("N  nouveaux niveaux", "N  new levels")});
        write_ppm((dir + "/help.ppm").c_str(), help_frame);
        // One frame with the share-code prompt.
        pulsar::gfx::Frame code_frame;
        game.render(code_frame);
        draw_code_entry(code_frame, "3BNAAAA", "");
        write_ppm((dir + "/code.ppm").c_str(), code_frame);

        // One frame of the attract mode, to check the label.
        pulsar::game::Game demo(game_data);
        pulsar::game::Input silence;
        for (int i = 0; i < 700; ++i) demo.update(silence);
        demo.render(frame);
        write_ppm((dir + "/demo.ppm").c_str(), frame);

        // One frame in practice mode, to check the HUD.
        pulsar::game::Game practice(game_data);
        practice.set_highscores(sample);
        practice.debug_set_training(true);
        practice.debug_enter_level(0);
        practice.render(frame);
        write_ppm((dir + "/practice.ppm").c_str(), frame);
        std::printf("%s/menu.ppm, name.ppm, scores.ppm\n", dir.c_str());
        return 0;
    }
    if (mode > 0 && argc > mode + 3 &&
        std::string(argv[mode]) == "--terrain") {
        // --terrain <level> <pixel column> <out.ppm>
        const int wanted = std::atoi(argv[mode + 1]);
        while (game_data.generated &&
               static_cast<int>(game_data.levels.size()) < wanted) {
            pulsar::data::append_generated_group(game_data);
        }
        pulsar::game::Game game(game_data);
        pulsar::gfx::Frame frame;
        game.debug_enter_level(std::atoi(argv[mode + 1]) - 1);
        game.debug_set_scroll(static_cast<float>(std::atof(argv[mode + 2])));
        // `--terrain-only` keeps the HUD, the objects and the ship out of the
        // capture, so two frames can be compared pixel by pixel.
        if (argc > mode + 4 &&
            std::string(argv[mode + 4]) == "--terrain-only") {
            game.debug_terrain_only(true);
        }
        game.render(frame);
        if (!write_ppm(argv[mode + 3], frame)) return 1;
        std::printf("%s\n", argv[mode + 3]);
        return 0;
    }

#endif

#if !defined(__ANDROID__)
    if (!renderer.init("Pulsar II", 3, g_start_fullscreen)) return 1;
    setup_settings();
    select_highscores(game_data.generated);
#endif
    if (g_touch_controls && !settings_exist() && g_hand_override < 0) {
        if (!choose_hand(renderer)) return 1;
    }
    renderer.set_touch_controls(g_touch_controls, g_left_handed);
    renderer.set_muted(g_muted);
    pulsar::platform::Buzzer buzzer;
    buzzer.init();

    pulsar::game::Game game(game_data);
    game.set_highscores(g_highscores);
    if (game_data.generated) {
        game.set_level_grower([&game_data] {
            pulsar::data::append_generated_group(game_data);
        });
    }
    // The G key (shown in the H help when the original data is loaded)
    // switches to the generated levels while keeping the loaded sprites and
    // screen words.  generated_data is built on the first use.
    pulsar::data::GameData generated_data;
    bool generated_ready = false;
    bool showing_generated = false;
    // The port's own version: generated levels and the placeholder sprites.
    // V switches the whole game between the user's binary and this set, so
    // the GPL build can be seen without moving pulsar.bin away.
    pulsar::data::GameData port_data;
    bool port_ready = false;
    bool showing_port = false;
    // One action for the V key and the touch button: switch the whole game
    // between the user's binary and the port's own set (generated levels and
    // the placeholder sprites).
    const auto toggle_version = [&]() {
        if (game_data.generated) return;      // nothing to switch to
        if (game.take_scores_dirty()) save_highscores(game.highscores());
        if (!showing_port) {
            if (!port_ready) {
                pulsar::data::generate_game_data(port_data, g_seed, false);
                port_ready = true;
            }
            game.use_data(port_data);
            game.set_level_grower([&port_data] {
                pulsar::data::append_generated_group(port_data);
            });
            showing_port = true;
            showing_generated = false;
        } else {
            game.use_data(game_data);
            game.set_level_grower(nullptr);
            showing_port = false;
        }
        select_highscores(showing_port);
        game.set_highscores(g_highscores);
    };
    // G key and the phone menu: switch between the user's levels and the
    // generated ones, keeping the loaded graphics.
    const auto toggle_levels = [&]() {
        if (game_data.generated) return;
        if (game.take_scores_dirty()) save_highscores(game.highscores());
        if (showing_port) {
            game.use_data(game_data);
            game.set_level_grower(nullptr);
            showing_port = false;
            showing_generated = false;
        } else if (!showing_generated) {
            if (!generated_ready) {
                generated_data.sprites = game_data.sprites;
                generated_data.text = game_data.text;
                pulsar::data::generate_game_data(generated_data, g_seed, true);
                generated_ready = true;
            }
            game.use_data(generated_data);
            game.set_level_grower([&generated_data] {
                pulsar::data::append_generated_group(generated_data);
            });
            showing_generated = true;
        } else {
            game.use_data(game_data);
            game.set_level_grower(nullptr);
            showing_generated = false;
        }
        select_highscores(showing_generated);
        game.set_highscores(g_highscores);
    };
    game.set_rockets_lateral(g_lateral_rockets);
    game.set_infinite_lives(g_infinite_lives || g_autopilot_play);
    game.set_start_level(start_level);
    pulsar::gfx::Frame frame;
    Uint64 previous = SDL_GetTicks();
    if (g_autopilot_play) game.debug_enter_level(0);
    Uint64 fps_start = SDL_GetTicks();
    int fps_frames = 0;

    bool running = true;
    bool confirm_quit = false;
    bool help_visible = false;
    bool touch_menu = false;
    Uint64 menu_opened_ms = 0;
    bool code_entry = false;
    std::string code_buffer;
    std::string code_error;
    // C (or the on-screen C button) opens the share-code prompt; the OS
    // keyboard is shown so a code can be typed on a phone too.
    Uint64 code_opened_ms = 0;
    const auto open_code_entry = [&]() {
        code_entry = true;
        code_opened_ms = SDL_GetTicks();
        code_buffer.clear();
        code_error.clear();
        help_visible = false;
        renderer.set_text_input(true);
        renderer.take_text();   // drop the 'c' that opened the prompt
    };

    while (running && renderer.pump_events()) {
        const Uint64 now = SDL_GetTicks();
        if (now - previous < static_cast<Uint64>(kTickMs)) {
            SDL_Delay(static_cast<Uint32>(kTickMs - (now - previous)));
        }
        previous = SDL_GetTicks();

        if (code_entry) {
            if (renderer.take_close()) {
                running = false;
                break;
            }
            // The prompt owns the keyboard: Escape (or the Android back key)
            // closes it instead of reaching the quit box.
            if (renderer.take_escape()) {
                code_entry = false;
                renderer.set_text_input(false);
                continue;
            }
            // Touch: a tap in the box brings the keyboard back, a tap outside
            // cancels.  The tap that opened the prompt is ignored.
            if (g_touch_controls &&
                SDL_GetTicks() - code_opened_ms > 350) {
                static Uint64 last_code_tap_ms = 0;
                const Uint64 now_ms = SDL_GetTicks();
                if (now_ms - last_code_tap_ms > 350) {
                    int devices = 0;
                    SDL_TouchID* ids = SDL_GetTouchDevices(&devices);
                    bool tapped = false;
                    bool inside = false;
                    for (int d = 0; ids && d < devices; ++d) {
                        int count = 0;
                        SDL_Finger** fingers =
                            SDL_GetTouchFingers(ids[d], &count);
                        for (int i = 0; fingers && i < count; ++i) {
                            int gx = 0;
                            int gy = 0;
                            renderer.map_to_game(fingers[i]->x, fingers[i]->y,
                                                 gx, gy);
                            tapped = true;
                            if (gx >= 32 && gx <= 288 && gy >= 62 && gy <= 156) {
                                inside = true;
                            }
                        }
                        SDL_free(fingers);
                    }
                    SDL_free(ids);
                    if (tapped) {
                        last_code_tap_ms = now_ms;
                        if (inside) {
                            renderer.show_keyboard();
                        } else {
                            code_entry = false;
                            renderer.set_text_input(false);
                            continue;
                        }
                    }
                }
            }
            for (const char raw : renderer.take_text()) {
                char c = raw;
                if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
                if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) continue;
                if (code_buffer.size() < 7) code_buffer.push_back(c);
            }
            bool submit = false;
            bool cancel = false;
            for (const std::uint32_t key : renderer.key_presses()) {
                if (key == SDLK_RETURN || key == SDLK_KP_ENTER) {
                    submit = true;
                } else if (key == SDLK_BACKSPACE) {
                    if (!code_buffer.empty()) code_buffer.pop_back();
                    code_error.clear();
                } else if (key == SDLK_ESCAPE || key == SDLK_AC_BACK) {
                    cancel = true;
                }
            }
            if (cancel) {
                code_entry = false;
                renderer.set_text_input(false);
                continue;
            }
            if (submit) {
                std::uint32_t seed = 0;
                if (!pulsar::data::parse_seed_code(code_buffer, seed)) {
                    code_error = pulsar::i18n::tr("CODE INVALIDE", "INVALID CODE");
                } else {
                    if (game.take_scores_dirty()) {
                        save_highscores(game.highscores());
                    }
                    if (showing_port) {
                        pulsar::data::generate_game_data(port_data, seed,
                                                         false);
                        game.use_data(port_data);
                        game.set_level_grower([&port_data] {
                            pulsar::data::append_generated_group(port_data);
                        });
                        showing_generated = false;
                    } else if (game_data.generated) {
                        pulsar::data::generate_game_data(game_data, seed);
                        game.use_data(game_data);
                        game.set_level_grower([&game_data] {
                            pulsar::data::append_generated_group(game_data);
                        });
                        showing_generated = false;
                    } else {
                        if (!generated_ready) {
                            generated_data.sprites = game_data.sprites;
                            generated_data.text = game_data.text;
                            generated_ready = true;
                        }
                        pulsar::data::generate_game_data(generated_data, seed,
                                                         true);
                        game.use_data(generated_data);
                        game.set_level_grower([&generated_data] {
                            pulsar::data::append_generated_group(generated_data);
                        });
                        showing_generated = true;
                    }
                    g_seed = seed;
                    select_highscores(true);
                    game.set_highscores(g_highscores);
                    code_entry = false;
                    renderer.set_text_input(false);
                    continue;
                }
            }
            game.render(frame);
            draw_code_entry(frame, code_buffer, code_error);
            renderer.submit(frame);
            renderer.present();
            continue;
        }

        // H, F1 or ? freezes the game and shows the command reminder; any key
        // closes it.  G switches between the original game and the generated
        // levels with the same graphics (only when the binary was loaded).
        bool switch_mode = false;
        bool switch_port = false;
        bool new_levels = false;
        bool open_code = false;
        for (const std::uint32_t key : renderer.key_presses()) {
            if (key == SDLK_H || key == SDLK_F1 || key == SDLK_QUESTION) {
                help_visible = !help_visible;
                break;
            }
            if (key == SDLK_C && !confirm_quit && !code_entry &&
                game.state() != pulsar::game::State::NameEntry) {
                open_code = true;
                break;
            }
            if (key == SDLK_G && !confirm_quit && !game_data.generated) {
                switch_mode = true;
                break;
            }
            if (key == SDLK_V && !confirm_quit && !game_data.generated) {
                switch_port = true;
                break;
            }
            if (key == SDLK_N && !confirm_quit &&
                (game_data.generated || showing_generated)) {
                new_levels = true;
                break;
            }
            if (help_visible) {
                help_visible = false;
                break;
            }
        }
        if (open_code) {
            open_code_entry();
            continue;
        }
        if (switch_mode) {
            toggle_levels();
            help_visible = false;
            continue;
        }
        if (switch_port) {
            toggle_version();
            help_visible = false;
            continue;
        }
        if (new_levels) {
            if (game.take_scores_dirty()) save_highscores(game.highscores());
            const pulsar::data::GameData& active =
                showing_port ? port_data
                             : (showing_generated ? generated_data : game_data);
            std::uint32_t seed =
                static_cast<std::uint32_t>(std::time(nullptr));
            if (seed == 0 || seed == active.generation.seed) {
                seed = active.generation.seed + 1;
            }
            if (showing_port) {
                pulsar::data::generate_game_data(port_data, seed, false);
                game.use_data(port_data);
                game.set_level_grower([&port_data] {
                    pulsar::data::append_generated_group(port_data);
                });
            } else if (showing_generated) {
                pulsar::data::generate_game_data(generated_data, seed, true);
                game.use_data(generated_data);
                game.set_level_grower([&generated_data] {
                    pulsar::data::append_generated_group(generated_data);
                });
            } else {
                pulsar::data::generate_game_data(game_data, seed);
                game.use_data(game_data);
                game.set_level_grower([&game_data] {
                    pulsar::data::append_generated_group(game_data);
                });
            }
            g_seed = seed;
            select_highscores(true);
            game.set_highscores(g_highscores);
            help_visible = false;
            continue;
        }
        std::vector<std::string> help_extra;
        help_extra.push_back(pulsar::i18n::tr("C  entrer un code", "C  enter a code"));
        if (!game_data.generated) {
            help_extra.push_back(showing_port
                                     ? pulsar::i18n::tr("G  revenir a l'original", "G  back to the original")
                                     : (showing_generated
                                            ? pulsar::i18n::tr("G  revenir a l'original", "G  back to the original")
                                            : pulsar::i18n::tr("G  niveaux generes", "G  generated levels")));
            help_extra.push_back(showing_port
                                     ? pulsar::i18n::tr("V  graphismes d'origine", "V  original graphics")
                                     : pulsar::i18n::tr("V  graphismes du port", "V  port graphics"));
        }
        {
            const pulsar::data::GameData& active =
                showing_port ? port_data
                             : (showing_generated ? generated_data : game_data);
            if (active.generation.active) {
                help_extra.push_back(
                    "CODE " + pulsar::data::seed_code(active.generation.seed));
                help_extra.push_back(pulsar::i18n::tr("N  nouveaux niveaux", "N  new levels"));
            }
        }
        if (help_visible) {
            game.render(frame);
            draw_help_panel(frame, g_touch_controls, help_extra);
            renderer.submit(frame);
            renderer.present();
            // The loop stops here while the panel is up, so read the touch
            // buttons now: otherwise the ? button that opened it could never
            // close it.
            Controls ignored;
            read_touch(ignored, renderer);
            if (ignored.start) help_visible = false;   // any tap closes it
            continue;
        }

        if (renderer.take_close()) {
            running = false;
            break;
        }
        // Escape asks before leaving; Escape again answers "no".
        if (renderer.take_escape()) {
            if (!confirm_quit_on_escape) {
                running = false;
                break;
            }
            confirm_quit = !confirm_quit;
            if (confirm_quit) buzzer.stop();   // freeze the sound with the game
        }

        if (confirm_quit) {
            // Answer from the key *events*: a tap shorter than one 50 Hz tick
            // would be invisible to the keyboard state polling below.
            for (const std::uint32_t key : renderer.key_presses()) {
                if (key == SDLK_O || key == SDLK_Y || key == SDLK_RETURN ||
                    key == SDLK_KP_ENTER) {
                    running = false;
                    break;
                }
                if (key == SDLK_N) {
                    confirm_quit = false;
                    break;
                }
            }
            // Touch: OUI is drawn on the left of the box, NON on the right.
            if (confirm_quit) {
                int devices = 0;
                SDL_TouchID* ids = SDL_GetTouchDevices(&devices);
                for (int d = 0; ids && d < devices; ++d) {
                    int count = 0;
                    SDL_Finger** fingers = SDL_GetTouchFingers(ids[d], &count);
                    for (int i = 0; fingers && i < count; ++i) {
                        if (fingers[i]->x < 0.5f) {
                            running = false;
                        } else {
                            confirm_quit = false;
                        }
                    }
                    SDL_free(fingers);
                }
                SDL_free(ids);
            }
        }

        if (confirm_quit && g_touch_controls) {
            // Touch devices answer the box with the two drawn targets.
            int devices = 0;
            SDL_TouchID* ids = SDL_GetTouchDevices(&devices);
            if (ids) {
                const SDL_FRect game = renderer.game_rect();
                for (int d = 0; d < devices; ++d) {
                    int count = 0;
                    SDL_Finger** fingers = SDL_GetTouchFingers(ids[d], &count);
                    if (!fingers) continue;
                    for (int i = 0; i < count; ++i) {
                        const float fx = (fingers[i]->x - game.x) / game.w;
                        const float fy = (fingers[i]->y - game.y) / game.h;
                        if (fx < 0.10f || fx > 0.90f ||
                            fy < 0.32f || fy > 0.68f) {
                            continue;
                        }
                        if (fx < 0.5f) running = false;
                        confirm_quit = false;
                    }
                    SDL_free(fingers);
                }
                SDL_free(ids);
            }
        }

        if (confirm_quit) {
            // The game is frozen while the box is up: no update, no sound.
            game.render(frame);
            draw_quit_prompt(frame, g_touch_controls);
            renderer.submit(frame);
            renderer.present();
            continue;
        }

        Controls controls;
        read_keyboard(renderer, controls);

        static bool mute_previous = false;
        const bool mute_key = renderer.is_down(SDLK_M);
        if (mute_key && !mute_previous) {
            g_muted = !g_muted;
            if (g_muted) buzzer.stop();
            renderer.set_muted(g_muted);
            std::printf("sound %s\n", g_muted ? "off" : "on");
        }
        mute_previous = mute_key;

        read_gamepad(controls);
        const TouchEvents touch = read_touch(controls, renderer);
        if (touch.menu) {
            touch_menu = !touch_menu;
            menu_opened_ms = SDL_GetTicks();
            if (touch_menu) buzzer.stop();
        }
        if (touch_menu) {
            if (renderer.take_escape()) {
                touch_menu = false;
                continue;
            }
            std::vector<std::string> rows;
            std::vector<int> actions;
            rows.push_back(game.state() == pulsar::game::State::Title
                               ? pulsar::i18n::tr("JOUER", "PLAY")
                               : pulsar::i18n::tr("REPRENDRE", "RESUME"));
            actions.push_back(0);
            rows.push_back(pulsar::i18n::tr("ENTRER UN CODE", "ENTER A CODE"));
            actions.push_back(1);
            if (!game_data.generated) {
                rows.push_back(showing_generated || showing_port
                                   ? pulsar::i18n::tr("REVENIR A L'ORIGINAL", "BACK TO ORIGINAL")
                                   : pulsar::i18n::tr("NIVEAUX GENERES", "GENERATED LEVELS"));
                actions.push_back(2);
                rows.push_back(showing_port
                               ? pulsar::i18n::tr("VERSION : PORT", "VERSION: PORT")
                               : pulsar::i18n::tr("VERSION : ORIGINE", "VERSION: ORIGINAL"));
                actions.push_back(3);
            }
            rows.push_back(g_left_handed
                               ? pulsar::i18n::tr("MAIN : GAUCHE", "HAND: LEFT")
                               : pulsar::i18n::tr("MAIN : DROITE", "HAND: RIGHT"));
            actions.push_back(4);
            rows.push_back(g_muted ? pulsar::i18n::tr("SON : COUPE", "SOUND: OFF")
                           : pulsar::i18n::tr("SON : ACTIF", "SOUND: ON"));
            actions.push_back(5);
            rows.push_back(pulsar::i18n::english()
                               ? "LANGUAGE: EN"
                               : pulsar::i18n::tr("LANGUE : FR", "LANGUAGE: EN"));
            actions.push_back(6);
            rows.push_back(pulsar::i18n::tr("AIDE / COMMANDES", "HELP / CONTROLS"));
            actions.push_back(7);
            rows.push_back(pulsar::i18n::tr("QUITTER", "QUIT"));
            actions.push_back(8);

            game.render(frame);
            draw_touch_menu(frame, rows);
            renderer.submit(frame);
            renderer.present();

            // A tap on a row runs it; a tap outside the panel closes the menu.
            if (g_touch_controls && SDL_GetTicks() - menu_opened_ms > 350) {
                static Uint64 last_menu_tap_ms = 0;
                const Uint64 now_ms = SDL_GetTicks();
                if (now_ms - last_menu_tap_ms > 300) {
                    int devices = 0;
                    SDL_TouchID* ids = SDL_GetTouchDevices(&devices);
                    bool tapped = false;
                    int row = -1;
                    const int first = kMenuTop + 18;
                    for (int d = 0; ids && d < devices; ++d) {
                        int count = 0;
                        SDL_Finger** fingers =
                            SDL_GetTouchFingers(ids[d], &count);
                        for (int i = 0; fingers && i < count; ++i) {
                            int gx = 0;
                            int gy = 0;
                            renderer.map_to_game(fingers[i]->x,
                                                 fingers[i]->y, gx, gy);
                            tapped = true;
                            if (gx >= kMenuLeft && gx < kMenuRight &&
                                gy >= first &&
                                gy < first + static_cast<int>(rows.size()) *
                                                 kMenuRow) {
                                row = (gy - first) / kMenuRow;
                            }
                        }
                        SDL_free(fingers);
                    }
                    SDL_free(ids);
                    if (tapped) {
                        last_menu_tap_ms = now_ms;
                        if (row < 0 || row >= static_cast<int>(actions.size())) {
                            touch_menu = false;
                        } else {
                            switch (actions[row]) {
                                case 0:
                                    if (game.state() ==
                                        pulsar::game::State::Title) {
                                        pulsar::game::Input start;
                                        start.start = true;
                                        game.update(start);
                                    }
                                    touch_menu = false;
                                    break;
                                case 1:
                                    touch_menu = false;
                                    open_code_entry();
                                    break;
                                case 2:
                                    touch_menu = false;
                                    toggle_levels();
                                    break;
                                case 3:
                                    touch_menu = false;
                                    toggle_version();
                                    break;
                                case 4:
                                    g_left_handed = !g_left_handed;
                                    renderer.set_touch_controls(g_touch_controls,
                                                                g_left_handed);
                                    save_settings();
                                    break;
                                case 5:
                                    g_muted = !g_muted;
                                    if (g_muted) buzzer.stop();
                                    renderer.set_muted(g_muted);
                                    save_settings();
                                    break;
                                case 6:
                                    pulsar::i18n::set_language(
                                        pulsar::i18n::english()
                                            ? pulsar::i18n::Language::French
                                            : pulsar::i18n::Language::English);
                                    save_settings();
                                    break;
                                case 7:
                                    touch_menu = false;
                                    help_visible = true;
                                    break;
                                case 8:
                                    touch_menu = false;
                                    confirm_quit = true;
                                    break;
                            }
                        }
                        continue;
                    }
                }
            }
            continue;
        }

        pulsar::game::Input human = to_input(controls);
        human.text = renderer.take_text();
        // The phone keyboard only shows while a name is being typed.
        static bool text_input_on = false;
        const bool want_text =
            game.state() == pulsar::game::State::NameEntry;
        if (want_text != text_input_on) {
            renderer.set_text_input(want_text);
            text_input_on = want_text;
        }
        for (int step = 0; step < g_fast; ++step) {
            game.update(g_autopilot_play ? game.autopilot_input() : human);
            if (!g_muted) {
                if (const int id = game.take_sound()) buzzer.play(id);
            } else {
                game.take_sound();
            }
        }
        if (game.take_scores_dirty()) {
            save_highscores(game.highscores());
        }
        // A review run must not stop on the victory or game-over screen.
        if (g_autopilot_play && game.state() != pulsar::game::State::Playing) {
            game.debug_enter_level(0);
            game.set_infinite_lives(true);
        }

        // Typing a high-score name: a tap brings the keyboard back if the
        // player dismissed it, which would otherwise leave the game stuck.
        // Edge only: calling stop/start every frame would make it flicker.
        static bool name_tap_previous = false;
        const bool name_tap = controls.start || controls.fire;
        if (game.state() == pulsar::game::State::NameEntry && name_tap &&
            !name_tap_previous) {
            renderer.show_keyboard();
        }
        name_tap_previous = name_tap;
        // Only the title and the menu hide the secondary buttons; the demo
        // is an attract mode, not a game.
        // Paused keeps the buttons: the pause button is the only way back to
        // the game on a phone.
        const bool in_game =
            game.state() == pulsar::game::State::Playing ||
            game.state() == pulsar::game::State::Paused;
        renderer.set_playing(in_game && !game.demo());
        // The buttons stay hidden while a finger is on the stick or fire,
        // even in the dead zone, and come back only after a short pause so
        // they do not blink between two touches.
        static Uint64 last_busy_ms = 0;
        if (touch.busy) last_busy_ms = SDL_GetTicks();
        const Uint64 idle_ms = SDL_GetTicks() - last_busy_ms;
        renderer.set_secondary_visible(!touch.busy && idle_ms > 450);
        game.render(frame);
        {
            // The stick marker wears the current level's colour, so it sits in
            // the picture instead of shouting over it.
            const pulsar::data::GameData& active =
                showing_port ? port_data
                             : (showing_generated ? generated_data : game_data);
            std::uint8_t index = 6;
            const int level = game.level();
            if (level >= 0 &&
                static_cast<std::size_t>(level) < active.levels.size()) {
                index = active.levels[static_cast<std::size_t>(level)].colour;
            }
            const std::uint32_t rgba =
                pulsar::gfx::rgba_palette()[index %
                    static_cast<std::uint8_t>(pulsar::gfx::kPaletteSize)];
            renderer.set_stick_colour(static_cast<int>((rgba >> 16) & 0xFF),
                                      static_cast<int>((rgba >> 8) & 0xFF),
                                      static_cast<int>(rgba & 0xFF));
        }
        renderer.submit(frame);
        renderer.present();

        if (!running) std::fprintf(stderr, "loop: running set to false\n");
        if (g_report_fps && ++fps_frames >= 50) {
            const Uint64 now_ms = SDL_GetTicks();
            const Uint64 span = now_ms - fps_start;
            if (span >= 1000) {
                std::printf("fps %.1f  (%d frames / %llu ms)\n",
                            fps_frames * 1000.0 / static_cast<double>(span),
                            fps_frames,
                            static_cast<unsigned long long>(span));
                fps_start = now_ms;
                fps_frames = 0;
            }
        }
    }
#if defined(__ANDROID__)
    // Returning from SDL_main only stops the native thread: the activity
    // stays in the background, so "QUITTER" looked like a minimise.  Finish
    // and remove the task instead.
    {
        JNIEnv* env = static_cast<JNIEnv*>(SDL_GetAndroidJNIEnv());
        jobject activity = static_cast<jobject>(SDL_GetAndroidActivity());
        if (env != nullptr && activity != nullptr) {
            jclass cls = env->GetObjectClass(activity);
            jmethodID finish =
                env->GetMethodID(cls, "finishAndRemoveTask", "()V");
            if (finish != nullptr) env->CallVoidMethod(activity, finish);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
    }
#endif
    return 0;
}
