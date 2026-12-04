// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "platform/sdl3_renderer.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#ifdef PULSAR_WAYLAND_SHM
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>

#include <cstring>
#endif

#include "gfx/palette.h"

namespace pulsar::platform {

#ifdef PULSAR_WAYLAND_SHM
// One wl_shm buffer: the pixels are written by the software renderer's
// surface copy, then attached to SDL's own wl_surface.
struct WaylandBuffer {
    struct wl_buffer* buffer = nullptr;
    unsigned char* data = nullptr;
    int size = 0;
    bool busy = false;
};

struct WaylandShmState {
    struct wl_display* display = nullptr;
    struct wl_surface* surface = nullptr;
    struct wl_shm* shm = nullptr;
    struct wl_proxy* surface_extension = nullptr;
    struct wl_proxy* extended_surface = nullptr;
    bool orientation_sent = false;
    WaylandBuffer buffers[2];
    int width = 0;
    int height = 0;
};

// QtWayland's private qt_surface_extension, which lipstick uses to tell an
// application which orientations it accepts.  The interface is small enough
// to declare here instead of linking QtWaylandClient just for two requests.
extern const struct wl_interface qt_extended_surface_interface;

static const struct wl_interface* qt_extended_surface_sa_types[] = {nullptr,
                                                                    nullptr};
static const struct wl_interface* qt_extended_surface_i_types[] = {nullptr};
static const struct wl_message qt_extended_surface_requests[] = {
    {"update_generic_property", "sa", qt_extended_surface_sa_types},
    {"set_content_orientation_mask", "i", qt_extended_surface_i_types},
    {"set_window_flags", "i", qt_extended_surface_i_types},
    {"raise", "", nullptr},
    {"lower", "", nullptr}};
static const struct wl_message qt_extended_surface_events[] = {
    {"onscreen_visibility", "i", qt_extended_surface_i_types},
    {"set_generic_property", "sa", qt_extended_surface_sa_types},
    {"close", "", nullptr}};
const struct wl_interface qt_extended_surface_interface = {
    "qt_extended_surface", 1, 5, qt_extended_surface_requests, 3,
    qt_extended_surface_events};

static const struct wl_interface* qt_surface_extension_get_types[] = {
    &qt_extended_surface_interface, nullptr};
static const struct wl_message qt_surface_extension_requests[] = {
    {"get_extended_surface", "no", qt_surface_extension_get_types}};
const struct wl_interface qt_surface_extension_interface = {
    "qt_surface_extension", 1, 1, qt_surface_extension_requests, 0, nullptr};

// Landscape + inverted landscape.  Do not set BypassWindowManager here: on
// lipstick it made the window disappear entirely.
void request_sailfish_flags(struct wl_proxy* extended_surface) {
    if (extended_surface == nullptr) return;
    const std::uint32_t version = wl_proxy_get_version(extended_surface);
    wl_proxy_marshal_flags(extended_surface, 1, nullptr, version, 0,
                           static_cast<std::int32_t>(2 | 8));
}

namespace {

struct ShmRegistry {
    struct wl_shm* shm = nullptr;
    struct wl_proxy* surface_extension = nullptr;
};

void shm_global(void* data, struct wl_registry* registry, std::uint32_t name,
                const char* interface, std::uint32_t) {
    auto* state = static_cast<ShmRegistry*>(data);
    if (std::strcmp(interface, wl_shm_interface.name) == 0) {
        state->shm = static_cast<struct wl_shm*>(
            wl_registry_bind(registry, name, &wl_shm_interface, 1));
    } else if (std::strcmp(interface, "qt_surface_extension") == 0) {
        state->surface_extension = static_cast<struct wl_proxy*>(
            wl_registry_bind(registry, name, &qt_surface_extension_interface, 1));
    }
}

void shm_global_remove(void*, struct wl_registry*, std::uint32_t) {}

const struct wl_registry_listener kShmRegistryListener = {
    shm_global, shm_global_remove};

void buffer_release(void* data, struct wl_buffer*) {
    static_cast<WaylandBuffer*>(data)->busy = false;
}

const struct wl_buffer_listener kBufferListener = {buffer_release};

}  // namespace
#endif

Sdl3Renderer::~Sdl3Renderer() {
#ifdef PULSAR_WAYLAND_SHM
    shutdown_wayland();
#endif
    if (texture_) SDL_DestroyTexture(texture_);
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    SDL_Quit();
}

bool Sdl3Renderer::init(const char* title, int scale, bool fullscreen) {
    // Gamepads need their own subsystem, otherwise SDL_GetGamepads()
    // returns nothing and the pad mapping is dead code.
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return false;
    }
    SDL_WindowFlags window_flags = 0;
    if (fullscreen) window_flags = SDL_WINDOW_FULLSCREEN;
#ifdef PULSAR_WAYLAND_SHM
    // A 3x window (960x600) is wider than a portrait phone display, and
    // lipstick then refuses the fullscreen request.  Start at 2x so the
    // fullscreen configure is accepted; the picture is scaled either way.
    const int window_scale = 2;
#else
    const int window_scale = scale;
#endif
    window_ = SDL_CreateWindow(title, gfx::Frame::kWidth * window_scale,
                               gfx::Frame::kHeight * window_scale, window_flags);
    if (!window_) {
        std::fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        return false;
    }
    renderer_ = SDL_CreateRenderer(window_, nullptr);
#ifdef PULSAR_WAYLAND_SHM
    if (renderer_ && std::getenv("PULSAR_WAYLAND_SHM") != nullptr) {
        // Test hook: exercise the wl_shm fallback on a desktop Wayland.
        SDL_DestroyRenderer(renderer_);
        renderer_ = nullptr;
    }
    if (!renderer_) {
        // Sailfish: libhybris EGL refuses SDL's Wayland window (it expects an
        // ANativeWindow) and SDL's Wayland driver has no window framebuffer,
        // so the software renderer has nowhere to draw.  Render into our own
        // surface and present it through wl_shm; SDL keeps the window, input
        // and audio.
        if (!init_wayland_shm()) {
            std::fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError());
            return false;
        }
    }
#endif
    if (!renderer_) {
        std::fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError());
        return false;
    }
#ifdef PULSAR_WAYLAND_SHM
    if (!wayland_)
#endif
    {
        SDL_SetRenderVSync(renderer_, 1);
    }

    // Centre the window on the primary display.  On a multi-monitor desk the
    // compositor may otherwise put it where nobody is looking.
    if (!fullscreen && std::getenv("PULSAR_NO_CENTER") == nullptr) {
        SDL_Rect bounds{};
        int width = 0;
        int height = 0;
        if (SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &bounds) &&
            SDL_GetWindowSize(window_, &width, &height)) {
            SDL_SetWindowPosition(window_,
                                  bounds.x + (bounds.w - width) / 2,
                                  bounds.y + (bounds.h - height) / 2);
        }
    }

#ifdef PULSAR_WAYLAND_SHM
    if (!wayland_)
#endif
    {
        texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888,
                                     SDL_TEXTUREACCESS_STREAMING,
                                     gfx::Frame::kWidth, gfx::Frame::kHeight);
        if (!texture_) {
            std::fprintf(stderr, "SDL_CreateTexture: %s\n", SDL_GetError());
            return false;
        }
        SDL_SetTextureScaleMode(texture_, SDL_SCALEMODE_NEAREST);
    }
    want_fullscreen_ = fullscreen;
    if (fullscreen) {
        const bool ok = SDL_SetWindowFullscreen(window_, true);
        std::fprintf(stderr, "fullscreen: %s (%s)\n", ok ? "requested" : "failed",
                     SDL_GetError());
    }
    return true;
}

#ifdef PULSAR_WAYLAND_SHM
bool Sdl3Renderer::init_wayland_shm() {
    SDL_PropertiesID props = SDL_GetWindowProperties(window_);
    auto* display = static_cast<struct wl_display*>(SDL_GetPointerProperty(
        props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr));
    auto* surface = static_cast<struct wl_surface*>(SDL_GetPointerProperty(
        props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr));
    if (display == nullptr || surface == nullptr) return false;

    struct wl_registry* registry = wl_display_get_registry(display);
    if (registry == nullptr) return false;
    ShmRegistry found;
    wl_registry_add_listener(registry, &kShmRegistryListener, &found);
    wl_display_roundtrip(display);
    wl_registry_destroy(registry);
    if (found.shm == nullptr) return false;

    auto* state = new WaylandShmState;
    state->display = display;
    state->surface = surface;
    state->shm = found.shm;
    state->surface_extension = found.surface_extension;
    wayland_ = state;

    // Ask lipstick for a landscape window.  Without this the compositor
    // keeps a plain Wayland client in the device's portrait orientation.
    if (state->surface_extension != nullptr) {
        state->extended_surface = static_cast<struct wl_proxy*>(
            wl_proxy_marshal_flags(
                state->surface_extension, 0, &qt_extended_surface_interface,
                wl_proxy_get_version(state->surface_extension), 0, nullptr,
                surface));
        request_sailfish_flags(state->extended_surface);
        wl_display_flush(display);
    }

    int width = 0;
    int height = 0;
    SDL_GetWindowSize(window_, &width, &height);
    if (!resize_software(width, height)) {
        shutdown_wayland();
        return false;
    }
    std::fprintf(stderr, "wayland: %dx%d, orientation %s\n", width, height,
                 state->extended_surface ? "landscape" : "compositor");
    return true;
}

bool Sdl3Renderer::resize_software(int width, int height) {
    if (wayland_ == nullptr || width <= 0 || height <= 0) return false;
    if (texture_) {
        SDL_DestroyTexture(texture_);
        texture_ = nullptr;
    }
    if (renderer_) {
        SDL_DestroyRenderer(renderer_);
        renderer_ = nullptr;
    }
    if (software_surface_) {
        SDL_DestroySurface(software_surface_);
        software_surface_ = nullptr;
    }
    destroy_wayland_buffers();

    software_surface_ = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_ARGB8888);
    if (software_surface_ == nullptr) return false;
    renderer_ = SDL_CreateSoftwareRenderer(software_surface_);
    if (renderer_ == nullptr) return false;
    if (!create_wayland_buffers(width, height)) return false;

    texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888,
                                 SDL_TEXTUREACCESS_STREAMING,
                                 gfx::Frame::kWidth, gfx::Frame::kHeight);
    if (texture_ == nullptr) return false;
    SDL_SetTextureScaleMode(texture_, SDL_SCALEMODE_NEAREST);
    software_width_ = width;
    software_height_ = height;
    return true;
}

bool Sdl3Renderer::create_wayland_buffers(int width, int height) {
    if (wayland_ == nullptr || wayland_->shm == nullptr) return false;
    const int stride = width * 4;
    const int size = stride * height;
    char name[64];
    for (int index = 0; index < 2; ++index) {
        std::snprintf(name, sizeof(name), "/pulsar2-%d-%d",
                      static_cast<int>(getpid()), index);
        const int fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd < 0) {
            destroy_wayland_buffers();
            return false;
        }
        shm_unlink(name);
        if (ftruncate(fd, size) != 0) {
            close(fd);
            destroy_wayland_buffers();
            return false;
        }
        void* data = mmap(nullptr, static_cast<std::size_t>(size),
                          PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (data == MAP_FAILED) {
            close(fd);
            destroy_wayland_buffers();
            return false;
        }
        struct wl_shm_pool* pool = wl_shm_create_pool(wayland_->shm, fd, size);
        close(fd);
        if (pool == nullptr) {
            munmap(data, static_cast<std::size_t>(size));
            destroy_wayland_buffers();
            return false;
        }
        struct wl_buffer* buffer = wl_shm_pool_create_buffer(
            pool, 0, width, height, stride, WL_SHM_FORMAT_ARGB8888);
        wl_shm_pool_destroy(pool);
        if (buffer == nullptr) {
            munmap(data, static_cast<std::size_t>(size));
            destroy_wayland_buffers();
            return false;
        }
        WaylandBuffer& target = wayland_->buffers[index];
        target.buffer = buffer;
        target.data = static_cast<unsigned char*>(data);
        target.size = size;
        target.busy = false;
        wl_buffer_add_listener(buffer, &kBufferListener, &target);
    }
    wayland_->width = width;
    wayland_->height = height;
    return true;
}

void Sdl3Renderer::destroy_wayland_buffers() {
    if (wayland_ == nullptr) return;
    for (WaylandBuffer& target : wayland_->buffers) {
        if (target.buffer) {
            wl_buffer_destroy(target.buffer);
            target.buffer = nullptr;
        }
        if (target.data) {
            munmap(target.data, static_cast<std::size_t>(target.size));
            target.data = nullptr;
        }
        target.size = 0;
        target.busy = false;
    }
}

void Sdl3Renderer::present_wayland() {
    if (wayland_ == nullptr || software_surface_ == nullptr ||
        renderer_ == nullptr) {
        return;
    }
    int width = 0;
    int height = 0;
    SDL_GetWindowSize(window_, &width, &height);
    static int present_log = 0;
    if (present_log < 3) {
        std::fprintf(stderr, "present: %dx%d fullscreen=%d\n", width, height,
                     (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0);
        ++present_log;
    }
    if (width != software_width_ || height != software_height_) {
        // The compositor resized, rotated or fullscreened the window: rebuild
        // the software surface and the SHM buffers, and draw next frame.
        std::fprintf(stderr, "wayland: resize %dx%d -> %dx%d\n",
                     software_width_, software_height_, width, height);
        resize_software(width, height);
        return;
    }

    WaylandBuffer* target = nullptr;
    for (WaylandBuffer& candidate : wayland_->buffers) {
        if (!candidate.busy) {
            target = &candidate;
            break;
        }
    }
    if (target == nullptr) {
        // Both buffers are with the compositor: process the release events,
        // then try again.  A frame can be dropped, never block the game.
        wl_display_dispatch_pending(wayland_->display);
        for (WaylandBuffer& candidate : wayland_->buffers) {
            if (!candidate.busy) {
                target = &candidate;
                break;
            }
        }
    }
    if (target == nullptr) return;

    const int source_pitch = software_surface_->pitch;
    const int target_pitch = width * 4;
    const int copy = std::min(source_pitch, target_pitch);
    const auto* source =
        static_cast<const unsigned char*>(software_surface_->pixels);
    for (int y = 0; y < height; ++y) {
        std::memcpy(target->data + static_cast<std::size_t>(y) * target_pitch,
                    source + static_cast<std::size_t>(y) * source_pitch,
                    static_cast<std::size_t>(copy));
    }
    wl_surface_attach(wayland_->surface, target->buffer, 0, 0);
    wl_surface_damage(wayland_->surface, 0, 0, width, height);
    wl_surface_commit(wayland_->surface);
    // The orientation request is more reliable once the surface is mapped:
    // send it again after the first buffer commit.
    if (wayland_->extended_surface && !wayland_->orientation_sent) {
        request_sailfish_flags(wayland_->extended_surface);
        wayland_->orientation_sent = true;
    }
    if (want_fullscreen_ && !fullscreen_requested_) {
        // A Wayland surface only becomes fullscreen once it is mapped: the
        // request made before the first commit is ignored by lipstick.
        fullscreen_requested_ = true;
        const bool ok = SDL_SetWindowFullscreen(window_, true);
        std::fprintf(stderr, "fullscreen after map: %s (%s)\n",
                     ok ? "requested" : "failed", SDL_GetError());
    }
    wl_display_flush(wayland_->display);
    target->busy = true;
}

void Sdl3Renderer::shutdown_wayland() {
    if (wayland_ == nullptr) return;
    if (wayland_->extended_surface) {
        wl_proxy_destroy(wayland_->extended_surface);
        wayland_->extended_surface = nullptr;
    }
    if (wayland_->surface_extension) {
        wl_proxy_destroy(wayland_->surface_extension);
        wayland_->surface_extension = nullptr;
    }
    if (texture_) {
        SDL_DestroyTexture(texture_);
        texture_ = nullptr;
    }
    if (renderer_) {
        SDL_DestroyRenderer(renderer_);
        renderer_ = nullptr;
    }
    if (software_surface_) {
        SDL_DestroySurface(software_surface_);
        software_surface_ = nullptr;
    }
    destroy_wayland_buffers();
    delete wayland_;
    wayland_ = nullptr;
}
#endif

bool Sdl3Renderer::pump_events() {
    key_presses_.clear();
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        switch (event.type) {
            case SDL_EVENT_QUIT:
                std::fprintf(stderr, "close event after %u ms\n",
                             (unsigned)SDL_GetTicks());
                close_requested_ = true;
                break;
            case SDL_EVENT_TEXT_INPUT:
                text_ += event.text.text;
                break;
            case SDL_EVENT_WINDOW_FOCUS_LOST:
                // No key-up arrives once the window loses focus: release
                // everything, or the ship would keep flying on its own.
                pressed_.clear();
                break;
            case SDL_EVENT_KEY_UP: {
                const auto at = std::find(pressed_.begin(), pressed_.end(),
                                          event.key.key);
                if (at != pressed_.end()) pressed_.erase(at);
                break;
            }
            case SDL_EVENT_KEY_DOWN: {
                if (std::find(pressed_.begin(), pressed_.end(),
                              event.key.key) == pressed_.end()) {
                    pressed_.push_back(event.key.key);
                }
                if (!event.key.repeat) key_presses_.push_back(event.key.key);
                if (event.key.key == SDLK_ESCAPE ||
                    event.key.key == SDLK_AC_BACK) {
                        escape_requested_ = true;
                    break;
                }
                if (event.key.key == SDLK_F11) {
                    const bool fullscreen =
                        (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) != 0;
                    SDL_SetWindowFullscreen(window_, fullscreen ? 0 : true);
                }
                break;
            }
            default:
                break;
        }
    }
    return true;
}

void Sdl3Renderer::show_keyboard() {
    if (!window_) return;
    // SDL ignores StartTextInput when it already believes the input is on,
    // and an IME dismissed with the back key leaves it believing exactly
    // that: stop and start again to make Android show the keyboard anew.
    SDL_StopTextInput(window_);
    SDL_StartTextInput(window_);
    text_input_on_ = true;
}

void Sdl3Renderer::set_text_input(bool on) {
    if (on == text_input_on_) return;
    text_input_on_ = on;
    if (on) {
        SDL_StartTextInput(window_);
    } else {
        SDL_StopTextInput(window_);
    }
}

bool Sdl3Renderer::take_close() {
    const bool requested = close_requested_;
    close_requested_ = false;
    return requested;
}

bool Sdl3Renderer::take_escape() {
    const bool requested = escape_requested_;
    escape_requested_ = false;
    return requested;
}

void Sdl3Renderer::set_muted(bool muted) { muted_ = muted; }

void Sdl3Renderer::set_touch_controls(bool enabled, bool left_handed) {
    touch_controls_ = enabled;
    left_handed_ = left_handed;
    if (!enabled) touch_buttons_.clear();
}

void Sdl3Renderer::fill_rect(const SDL_FRect& rect, int r, int g, int b, int a) {
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(renderer_, static_cast<Uint8>(r),
                           static_cast<Uint8>(g), static_cast<Uint8>(b),
                           static_cast<Uint8>(a));
    SDL_RenderFillRect(renderer_, &rect);
}

void Sdl3Renderer::frame_rect(const SDL_FRect& rect, int r, int g, int b,
                              float width) {
    fill_rect({rect.x, rect.y, rect.w, width}, r, g, b, 255);
    fill_rect({rect.x, rect.y + rect.h - width, rect.w, width}, r, g, b, 255);
    fill_rect({rect.x, rect.y, width, rect.h}, r, g, b, 255);
    fill_rect({rect.x + rect.w - width, rect.y, width, rect.h}, r, g, b, 255);
}

void Sdl3Renderer::draw_circle(const SDL_FRect& rect, int r, int g, int b) {
    const float cx = rect.x + rect.w / 2.0f;
    const float cy = rect.y + rect.h / 2.0f;
    const float radius = rect.w / 2.0f;
    const float step = std::max(1.0f, radius / 7.0f);
    for (float y = -radius; y < radius; y += step) {
        const float half = std::sqrt(std::max(
            0.0f, radius * radius - y * y));
        fill_rect({cx - half, cy + y, 2.0f * half, step}, r, g, b, 255);
    }
}

// A hollow circle: the outer and inner chords give the ring, so the inside
// stays untouched.
void Sdl3Renderer::map_to_game(float nx, float ny, int& gx, int& gy) const {
    if (out_w_ <= 0.0f || out_h_ <= 0.0f || game_scale_ <= 0.0f) {
        gx = -1;
        gy = -1;
        return;
    }
    gx = static_cast<int>((nx * out_w_ - game_x_) / game_scale_);
    gy = static_cast<int>((ny * out_h_ - game_y_) / game_scale_);
}

void Sdl3Renderer::set_playing(bool playing) {
    playing_ = playing;
}

void Sdl3Renderer::set_secondary_visible(bool visible) {
    secondary_visible_ = visible;
}

void Sdl3Renderer::set_stick_colour(int r, int g, int b) {
    stick_r_ = r;
    stick_g_ = g;
    stick_b_ = b;
}

void Sdl3Renderer::draw_ring(const SDL_FRect& rect, float thickness,
                             int r, int g, int b, int alpha) {
    const float cx = rect.x + rect.w / 2.0f;
    const float cy = rect.y + rect.h / 2.0f;
    const float radius = rect.w / 2.0f;
    if (radius <= thickness) return;
    const float inner_radius = radius - thickness;
    const float step = std::max(1.0f, radius / 14.0f);
    for (float y = -radius; y < radius; y += step) {
        const float outer = std::sqrt(std::max(0.0f, radius * radius - y * y));
        const float inner = (std::fabs(y) < inner_radius)
                                ? std::sqrt(std::max(
                                      0.0f, inner_radius * inner_radius - y * y))
                                : 0.0f;
        if (outer - inner < 0.5f) {
            fill_rect({cx - outer, cy + y, 2.0f * outer, step}, r, g, b, alpha);
        } else {
            fill_rect({cx - outer, cy + y, outer - inner, step}, r, g, b, alpha);
            fill_rect({cx + inner, cy + y, outer - inner, step}, r, g, b, alpha);
        }
    }
}

void Sdl3Renderer::draw_speaker(const SDL_FRect& rect, bool muted) {
    const float u = rect.w / 16.0f;
    const float x = rect.x;
    const float y = rect.y;
    // Body and cone, thin strokes.
    fill_rect({x + 4 * u, y + 6 * u, 2 * u, 4 * u}, 255, 255, 255, 230);
    for (int i = 0; i < 3; ++i) {
        fill_rect({x + (6 + i) * u, y + (5 - i) * u, u, (6 + 2 * i) * u},
                  255, 255, 255, 230);
    }
    if (muted) {
        for (int i = 0; i < 4; ++i) {
            fill_rect({x + (10 + i) * u, y + (6 + i) * u, u, u}, 255, 40, 40, 255);
            fill_rect({x + (10 + i) * u, y + (9 - i) * u, u, u}, 255, 40, 40, 255);
        }
    } else {
        fill_rect({x + 10 * u, y + 7 * u, u, 2 * u}, 255, 255, 255, 230);
        fill_rect({x + 12 * u, y + 6 * u, u, 4 * u}, 255, 255, 255, 230);
    }
}

void Sdl3Renderer::draw_swap(const SDL_FRect& rect) {
    const float step = std::max(2.0f, rect.h / 18.0f);
    const float bar = step;
    const float head = step * 1.6f;
    // top bar, arrow to the right
    fill_rect({rect.x + rect.w * 0.22f, rect.y + rect.h * 0.38f,
               rect.w * 0.44f, bar}, 255, 255, 255, 230);
    for (int i = 0; i < 3; ++i) {
        fill_rect({rect.x + rect.w * 0.64f + i * bar,
                   rect.y + rect.h * 0.38f - (2 - i) * head / 2.0f, bar,
                   head}, 255, 255, 255, 230);
    }
    // bottom bar, arrow to the left
    fill_rect({rect.x + rect.w * 0.34f, rect.y + rect.h * 0.60f,
               rect.w * 0.44f, bar}, 255, 255, 255, 230);
    for (int i = 0; i < 3; ++i) {
        fill_rect({rect.x + rect.w * 0.20f - i * bar,
                   rect.y + rect.h * 0.60f - (2 - i) * head / 2.0f, bar,
                   head}, 255, 255, 255, 230);
    }
}

void Sdl3Renderer::draw_touch_controls(float out_w, float out_h, float scale) {
    touch_buttons_.clear();
    // Keep the transform even when the controls are hidden: the code prompt
    // uses it to tell a tap inside the box from a tap outside.
    out_w_ = out_w;
    out_h_ = out_h;
    game_scale_ = scale;
    game_x_ = (out_w - gfx::Frame::kWidth * scale) * 0.5f;
    game_y_ = (out_h - gfx::Frame::kHeight * scale) * 0.5f;
    if (!touch_controls_ || out_w <= 0.0f || out_h <= 0.0f) return;

    const float game_w = gfx::Frame::kWidth * scale;
    const float game_x = (out_w - game_w) * 0.5f;
    const float left_w = game_x;
    const float right_w = out_w - game_w - game_x;
    // The controls live in the black bands only: never over the game.  If the
    // output leaves no band (a 4:3 screen), there is nowhere to put them.
    if (left_w < scale * 10.0f || right_w < scale * 10.0f) return;
    SDL_FRect left{0.0f, 0.0f, left_w, out_h};
    SDL_FRect right{game_x + game_w, 0.0f, right_w, out_h};
    const SDL_FRect& move_band = left_handed_ ? right : left;
    const SDL_FRect& fire_band = left_handed_ ? left : right;
    const auto snap = [scale](float v) {
        return std::round(v / scale) * scale;
    };
    const float s = std::max(
        scale * 8.0f,
        std::min({move_band.w * 0.28f, out_h * 0.14f, scale * 22.0f}));
    const float gap = s * 0.12f;
    const float cx = move_band.x + move_band.w / 2.0f;
    const float cy = out_h * 0.54f;
    const auto add = [&](SDL_FRect rect, TouchAction action) {
        touch_buttons_.push_back(
            {{rect.x / out_w, rect.y / out_h, rect.w / out_w, rect.h / out_h},
             action});
    };
    // The finger is much wider than the icon: the capture rectangle is
    // stretched sideways and a little vertically, without reaching the
    // neighbours (the buttons sit in one column).
    const auto add_padded = [&](const SDL_FRect& r, TouchAction action) {
        const float pad_x = r.w * 0.45f;
        const float pad_y = r.h * 0.06f;
        add({r.x - pad_x, r.y - pad_y, r.w + 2 * pad_x, r.h + 2 * pad_y},
            action);
    };

    // Stick: one thin circle as big as the old four squares.  The direction
    // is read from where the finger is inside it, so diagonals work and the
    // finger can slide without lifting.
    const float pad_size = 3.0f * s + 2.0f * gap;
    SDL_FRect pad{snap(cx - pad_size / 2.0f), snap(cy - pad_size / 2.0f),
                  snap(pad_size), snap(pad_size)};
    // The capture area is the whole disc; only a small marker is drawn, in the
    // level's colour, so the picture stays readable.
    const float marker_size = pad_size * 0.30f;
    SDL_FRect marker{snap(cx - marker_size / 2.0f),
                     snap(cy - marker_size / 2.0f), snap(marker_size),
                     snap(marker_size)};
    draw_ring(marker, std::max(2.0f, scale * 0.4f), stick_r_, stick_g_,
              stick_b_, 150);
    // The capture area is the whole band strip around the marker, not just
    // the small ring: the thumb never has to find the circle.
    SDL_FRect pad_hit{move_band.x, snap(cy - pad_size / 2.0f), move_band.w,
                      snap(pad_size)};
    add(pad_hit, TouchAction::Stick);
    stick_ref_ = {pad.x / out_w, pad.y / out_h, pad.w / out_w, pad.h / out_h};

    // Every button is an outline, never a filled square: the bands stay
    // black and only the thin strokes mark the controls.
    const float stroke = std::max(2.0f, scale * 0.35f);
    const auto box = [&](const SDL_FRect& r) {
        draw_ring(r, stroke, 255, 255, 255, 190);
    };

    // Fire: the red disc while playing, a thin ring on the title and the menu
    // so the player still knows where to tap to start.
    const float fire_size = s * 1.45f;
    SDL_FRect fire{snap(fire_band.x + fire_band.w / 2.0f - fire_size / 2.0f),
                   snap(out_h * 0.54f - fire_size / 2.0f), snap(fire_size),
                   snap(fire_size)};
    if (playing_) {
        draw_circle(fire, 220, 0, 0);
        draw_ring({fire.x - stroke, fire.y - stroke, fire.w + 2 * stroke,
                   fire.h + 2 * stroke}, stroke, 255, 255, 255, 235);
    } else {
        draw_ring(fire, stroke, 220, 60, 60, 200);
    }
    SDL_FRect fire_hit{fire.x - fire.w * 0.175f, fire.y - fire.h * 0.175f,
                       fire.w * 1.35f, fire.h * 1.35f};
    add(fire_hit, TouchAction::Fire);

    if (secondary_visible_) {
        // One menu button, like the Sailfish build: always drawn (the title
        // needs it for the code, the version and the help), hidden only while
        // a finger holds the stick or the fire.: every other action lives
        // behind it, so the playfield keeps only three controls.
        SDL_FRect menu{snap(fire_band.x + fire_band.w / 2.0f - s / 2.0f),
                       snap(out_h * 0.16f), snap(s), snap(s)};
        box(menu);
        const float bar_w = s * 0.46f;
        const float bar_h = std::max(2.0f, s * 0.10f);
        for (int i = 0; i < 3; ++i) {
            fill_rect({menu.x + (s - bar_w) / 2.0f,
                       menu.y + s * 0.28f + i * (bar_h * 2.2f), bar_w, bar_h},
                      255, 255, 255, 235);
        }
        add_padded(menu, TouchAction::Menu);
    }
}

void Sdl3Renderer::submit(const gfx::Frame& frame) {
    frame.to_rgba(gfx::rgba_palette(), rgba_.data());
    SDL_UpdateTexture(texture_, nullptr, rgba_.data(),
                      gfx::Frame::kWidth * sizeof(uint32_t));
}

void Sdl3Renderer::present() {
    // Blank the whole output first: when the window changes size (fullscreen
    // on and off) the previous frame must not leave stray pixels behind.
    SDL_SetRenderDrawColor(renderer_, 0, 0, 0, 255);
    SDL_RenderClear(renderer_);

    int out_w = 0;
    int out_h = 0;
    if (!SDL_GetRenderOutputSize(renderer_, &out_w, &out_h) ||
        out_w <= 0 || out_h <= 0) {
        out_w = gfx::Frame::kWidth;
        out_h = gfx::Frame::kHeight;
    }
    // Keep the native 320x200 aspect ratio: an integer scale keeps the pixels
    // square and sharp, and the rest of the output stays black (bars).  On a
    // 4:3 screen (foldables, tablets) the integer scale leaves wide bars: in
    // that case take a fractional scale so the picture fills the width, as a
    // picture, not as a stretched one.
    int scale = out_w / gfx::Frame::kWidth;
    const int fit_h = out_h / gfx::Frame::kHeight;
    if (fit_h < scale) scale = fit_h;
    if (scale < 1) scale = 1;
    float draw_scale = static_cast<float>(scale);
    if (static_cast<float>(scale * gfx::Frame::kWidth) <
        static_cast<float>(out_w) * 0.94f) {
        draw_scale = std::min(static_cast<float>(out_w) / gfx::Frame::kWidth,
                              static_cast<float>(out_h) / gfx::Frame::kHeight);
    }

    SDL_FRect dst{};
    dst.w = static_cast<float>(gfx::Frame::kWidth) * draw_scale;
    dst.h = static_cast<float>(gfx::Frame::kHeight) * draw_scale;
    dst.x = (static_cast<float>(out_w) - dst.w) * 0.5f;
    dst.y = (static_cast<float>(out_h) - dst.h) * 0.5f;
    game_rect_ = {dst.x / static_cast<float>(out_w),
                  dst.y / static_cast<float>(out_h),
                  dst.w / static_cast<float>(out_w),
                  dst.h / static_cast<float>(out_h)};
    SDL_RenderTexture(renderer_, texture_, nullptr, &dst);
    draw_touch_controls(static_cast<float>(out_w), static_cast<float>(out_h),
                        draw_scale);
    SDL_RenderPresent(renderer_);
#ifdef PULSAR_WAYLAND_SHM
    if (wayland_) present_wayland();
#endif
}

}  // namespace pulsar::platform
