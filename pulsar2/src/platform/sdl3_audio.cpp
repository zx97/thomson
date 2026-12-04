// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "platform/sdl3_audio.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#ifdef PULSAR_PULSE_ROUTE
#include <pulse/pulseaudio.h>
#endif

namespace pulsar::platform {
namespace {

// id -> (frequency Hz, duration ms)
struct Tone {
    int freq;
    int ms;
};

constexpr Tone kTones[6] = {
    {0, 0},        // 0: silence
    {880, 40},     // 1: shot / menu move
    {220, 90},     // 2: explosion
    {440, 60},     // 3: bomb
    {1320, 180},   // 4: level cleared
    {120, 400},    // 5: player hit
};

#ifdef PULSAR_PULSE_ROUTE
// Sailfish routes a plain "game" stream to sink.deep_buffer, whose volume the
// hardware keys do not drive.  Once SDL has created its PulseAudio stream,
// move that stream to the server's default sink (sink.primary_output), the
// one the volume keys control.
struct RouteState {
    pa_mainloop* loop = nullptr;
    pa_context* context = nullptr;
    char default_sink[256] = {};
    std::uint32_t target = PA_INVALID_INDEX;
    bool done = false;
};

void route_server_info(pa_context* context, const pa_server_info* info,
                       void* data);

void route_context_state(pa_context* context, void* data) {
    auto* state = static_cast<RouteState*>(data);
    const pa_context_state_t value = pa_context_get_state(context);
    if (value == PA_CONTEXT_READY) {
        pa_operation* op =
            pa_context_get_server_info(context, route_server_info, state);
        if (op) pa_operation_unref(op);
    } else if (!PA_CONTEXT_IS_GOOD(value)) {
        state->done = true;
    }
}

void route_sink_input(pa_context* context, const pa_sink_input_info* info,
                      int eol, void* data) {
    auto* state = static_cast<RouteState*>(data);
    if (eol > 0) {
        if (state->target != PA_INVALID_INDEX) {
            pa_operation* op = pa_context_move_sink_input_by_name(
                context, state->target, state->default_sink, nullptr, nullptr);
            if (op) pa_operation_unref(op);
        }
        state->done = true;
        return;
    }
    const char* app =
        pa_proplist_gets(info->proplist, PA_PROP_APPLICATION_NAME);
    if (app != nullptr && std::strstr(app, "Pulsar") != nullptr) {
        state->target = info->index;
    }
}

void route_server_info(pa_context* context, const pa_server_info* info,
                       void* data) {
    auto* state = static_cast<RouteState*>(data);
    if (info == nullptr || info->default_sink_name == nullptr) {
        state->done = true;
        return;
    }
    std::snprintf(state->default_sink, sizeof(state->default_sink), "%s",
                  info->default_sink_name);
    pa_operation* op = pa_context_get_sink_input_info_list(
        context, route_sink_input, state);
    if (op) pa_operation_unref(op);
}

void route_to_default_sink() {
    RouteState state;
    state.loop = pa_mainloop_new();
    if (state.loop == nullptr) return;
    state.context = pa_context_new(pa_mainloop_get_api(state.loop),
                                   "pulsar2-route");
    if (state.context == nullptr) {
        pa_mainloop_free(state.loop);
        return;
    }
    pa_context_set_state_callback(state.context, route_context_state, &state);
    if (pa_context_connect(state.context, nullptr, PA_CONTEXT_NOFLAGS,
                           nullptr) < 0) {
        pa_context_unref(state.context);
        pa_mainloop_free(state.loop);
        return;
    }
    // Changing the server-info callback at runtime is not possible; the
    // state callback above asks for the server info through a small helper
    // below once the context is ready.
    const std::uint64_t deadline = SDL_GetTicks() + 1500;
    while (!state.done && SDL_GetTicks() < deadline) {
        int retval = 0;
        if (pa_mainloop_iterate(state.loop, 0, &retval) < 0) break;
        SDL_Delay(10);
    }
    pa_context_disconnect(state.context);
    pa_context_unref(state.context);
    pa_mainloop_free(state.loop);
}
#endif

}  // namespace

Buzzer::~Buzzer() {
    if (stream_) SDL_DestroyAudioStream(stream_);
}

bool Buzzer::init() {
    // Give PulseAudio the game's name, so the Sailfish route can move the
    // stream to the sink the hardware volume keys drive.
    SDL_SetAppMetadata("Pulsar II", "1.1.0", "harbour-pulsar2");
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        std::fprintf(stderr, "SDL audio: %s\n", SDL_GetError());
        return false;
    }
    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_S16;
    spec.channels = 1;
    spec.freq = sample_rate_;

    SDL_AudioDeviceID device = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
#ifdef PULSAR_WAYLAND_SHM
    // Sailfish routes the default "game" stream to sink.deep_buffer, which the
    // hardware volume keys do not drive.  Open the primary output explicitly
    // so the side keys and the silent position work.
    int count = 0;
    SDL_AudioDeviceID* devices = SDL_GetAudioPlaybackDevices(&count);
    if (devices != nullptr) {
        for (int i = 0; i < count; ++i) {
            const char* name = SDL_GetAudioDeviceName(devices[i]);
            if (name != nullptr && std::strstr(name, "primary") != nullptr) {
                device = devices[i];
                break;
            }
        }
        SDL_free(devices);
    }
#endif

    stream_ = SDL_OpenAudioDeviceStream(device, &spec, &Buzzer::callback, this);
    if (!stream_) {
        std::fprintf(stderr, "SDL_OpenAudioDeviceStream: %s\n", SDL_GetError());
        return false;
    }
    SDL_ResumeAudioStreamDevice(stream_);
#ifdef PULSAR_PULSE_ROUTE
    // Let PulseAudio publish the sink input, then move it to the sink the
    // hardware volume keys drive.
    SDL_Delay(150);
    route_to_default_sink();
#endif
    return true;
}

void Buzzer::play(int id) {
    if (id <= 0 || id > 5) return;
    freq_.store(kTones[id].freq);
    remaining_.store(sample_rate_ * kTones[id].ms / 1000);
    phase_.store(0.0f);
}

void Buzzer::stop() {
    freq_.store(0);
    remaining_.store(0);
}

void Buzzer::set_volume(float volume) {
    volume_.store(std::max(0.0f, std::min(1.0f, volume)));
}

void Buzzer::callback(void* userdata, SDL_AudioStream* stream, int additional,
                      int total) {
    (void)total;
    auto* self = static_cast<Buzzer*>(userdata);
    const int frames = additional / static_cast<int>(sizeof(std::int16_t));
    if (frames <= 0) return;
    std::vector<std::int16_t> buffer(static_cast<std::size_t>(frames));
    self->synthesize(buffer.data(), frames);
    SDL_PutAudioStreamData(stream, buffer.data(), additional);
}

void Buzzer::synthesize(std::int16_t* out, int frames) {
    const int freq = freq_.load();
    int remaining = remaining_.load();
    float phase = phase_.load();
#ifdef PULSAR_WAYLAND_SHM
    // The phone speaker is much louder than a desktop output: keep the
    // buzzer audible but well below full scale.
    const float base_amplitude = 1200.0f;
#else
    const float base_amplitude = 7000.0f;
#endif
    const float kAmplitude = base_amplitude * volume_.load();

    for (int i = 0; i < frames; ++i) {
        if (remaining <= 0 || freq <= 0) {
            out[i] = 0;
            continue;
        }
        phase += static_cast<float>(freq) / static_cast<float>(sample_rate_);
        if (phase >= 1.0f) phase -= 1.0f;
        out[i] = phase < 0.5f ? static_cast<std::int16_t>(kAmplitude)
                              : static_cast<std::int16_t>(-kAmplitude);
        --remaining;
    }
    remaining_.store(remaining > 0 ? remaining : 0);
    phase_.store(phase);
}

}  // namespace pulsar::platform
