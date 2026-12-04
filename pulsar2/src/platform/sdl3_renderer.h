// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// SDL3 backend: one streaming texture, nearest-neighbour scaling, vsync.
//
// The whole surface of this file is what a future SDL_GPU (or other) backend
// will have to provide as well, so that nothing above it depends on SDL.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include <SDL3/SDL_rect.h>

#include "gfx/frame.h"
#include "gfx/renderer.h"

struct SDL_Window;
struct SDL_Renderer;
struct SDL_Texture;
struct SDL_Surface;

namespace pulsar::platform {

#ifdef PULSAR_WAYLAND_SHM
// Wayland SHM presentation state, defined in the .cpp when the fallback is
// compiled in (Sailfish OS, where libhybris EGL cannot take an SDL window).
struct WaylandShmState;
#endif

// On-screen controls for touch devices.  The rectangles are in normalized
// window coordinates (0..1) so they do not depend on the output size.
enum class TouchAction { Stick, Fire, Menu };

struct TouchButton {
    SDL_FRect rect{};
    TouchAction action = TouchAction::Fire;
};

class Sdl3Renderer final : public gfx::Renderer {
public:
    Sdl3Renderer() = default;
    ~Sdl3Renderer() override;

    Sdl3Renderer(const Sdl3Renderer&) = delete;
    Sdl3Renderer& operator=(const Sdl3Renderer&) = delete;

    // Creates the window at `scale` times the native resolution, optionally
    // starting fullscreen (the picture keeps its aspect ratio either way).
    bool init(const char* title, int scale, bool fullscreen = false);

    // Polls SDL.  Escape and the window close button only *request* a quit
    // (see take_escape()); the caller is free to ask for confirmation first
    // and never has to close the window on a single key press.
    bool pump_events();

    // Is the key with this *keycode* held?  Keycodes follow the layout, so
    // the key labelled M is M on an AZERTY keyboard too; scancodes are tied
    // to the US positions and made every letter shortcut fail there.
    bool is_down(std::uint32_t keycode) const {
        for (const std::uint32_t held : pressed_) {
            if (held == keycode) return true;
        }
        return false;
    }

    // Characters typed since the last call (UTF-8), for the name entry.
    std::string take_text() {
        std::string text = std::move(text_);
        text_.clear();
        return text;
    }
    // The soft keyboard of a phone only appears while this is on.
    void set_text_input(bool on);
    // Re-open the on-screen keyboard: the player may have dismissed it while
    // typing a high-score name and has no other way back.
    void show_keyboard();

    // True once if Escape (or a close request) was seen since the last call.
    bool take_escape();
    // Closing the window is a deliberate quit: no question box.
    bool take_close();

    // On-screen controls drawn in the left/right bands (touch devices).
    // `left_handed` puts the movement pad on the right and fire on the left.
    void set_touch_controls(bool enabled, bool left_handed);
    // Colour of the stick marker: the current level's, so it stays discreet
    // and belongs to the picture.
    void set_stick_colour(int r, int g, int b);
    // While the player holds the stick or the fire disc, the other buttons
    // step aside: no clutter, and no accidental hit.
    void set_secondary_visible(bool visible);
    // True while the player is actually flying: the title, the menu and the
    // attract demo only show the two markers, like the Sailfish build.
    void set_playing(bool playing);
    // The stick's reference circle (normalized): the capture area is wider,
    // but the direction is measured against this disc so the dead zone and
    // the full-deflection radius stay the same as the drawn marker's frame.
    SDL_FRect stick_reference() const { return stick_ref_; }
    // Convert a normalized window point to the game's 320x200 space, so a
    // touch can be tested against the boxes the game draws.
    void map_to_game(float nx, float ny, int& gx, int& gy) const;

    // The mute state drives the speaker icon.
    void set_muted(bool muted);

    // The buttons currently drawn, in normalized window coordinates.
    const std::vector<TouchButton>& touch_buttons() const {
        return touch_buttons_;
    }

    // The game picture inside the window, in normalized coordinates.
    const SDL_FRect& game_rect() const { return game_rect_; }

    // The OS window, for platform code that needs it (the file dialog).
    SDL_Window* window() const { return window_; }

    // Key codes pressed since the last pump_events(), in arrival order.
    // Polling the keyboard state misses short taps, which matters for a
    // yes/no box: one press must be seen even if it lasts one frame.
    const std::vector<std::uint32_t>& key_presses() const {
        return key_presses_;
    }

    void submit(const gfx::Frame& frame) override;
    void present() override;

private:
#ifdef PULSAR_WAYLAND_SHM
    bool init_wayland_shm();
    bool resize_software(int width, int height);
    bool create_wayland_buffers(int width, int height);
    void destroy_wayland_buffers();
    void present_wayland();
    void shutdown_wayland();
#endif

    void draw_touch_controls(float out_w, float out_h, float scale);
    void fill_rect(const SDL_FRect& rect, int r, int g, int b, int a);
    void frame_rect(const SDL_FRect& rect, int r, int g, int b, float width);
    void draw_circle(const SDL_FRect& rect, int r, int g, int b);
    void draw_ring(const SDL_FRect& rect, float thickness, int r, int g, int b,
                   int alpha = 255);
    void draw_swap(const SDL_FRect& rect);
    void draw_speaker(const SDL_FRect& rect, bool muted);

    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* texture_ = nullptr;
#ifdef PULSAR_WAYLAND_SHM
    WaylandShmState* wayland_ = nullptr;
    SDL_Surface* software_surface_ = nullptr;
    int software_width_ = 0;
    int software_height_ = 0;
#endif
    std::array<uint32_t, gfx::Frame::kPixels> rgba_{};
    bool escape_requested_ = false;
    bool close_requested_ = false;
    std::vector<std::uint32_t> key_presses_;
    std::vector<std::uint32_t> pressed_;
    std::string text_;
    bool text_input_on_ = false;
    bool touch_controls_ = false;
    int stick_r_ = 0, stick_g_ = 255, stick_b_ = 255;
    bool secondary_visible_ = true;
    bool playing_ = true;
    SDL_FRect stick_ref_{};
    float out_w_ = 0.0f, out_h_ = 0.0f, game_scale_ = 1.0f;
    float game_x_ = 0.0f, game_y_ = 0.0f;
    bool left_handed_ = false;
    bool muted_ = false;
    bool want_fullscreen_ = false;
    bool fullscreen_requested_ = false;
    std::vector<TouchButton> touch_buttons_;
    SDL_FRect game_rect_{};
};

}  // namespace pulsar::platform
