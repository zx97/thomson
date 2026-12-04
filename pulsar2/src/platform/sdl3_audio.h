// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// One-bit buzzer, the way the TO7 makes noise: a square wave whose pitch and
// duration come from the game's sound ids.
#pragma once

#include <atomic>
#include <cstdint>

struct SDL_AudioStream;

namespace pulsar::platform {

class Buzzer {
public:
    ~Buzzer();

    bool init();
    void play(int id);      // game sound id, 0 = nothing
    void stop();            // silence immediately
    void set_volume(float volume);   // 0..1, multiplies the tone

private:
    static void callback(void* userdata, SDL_AudioStream* stream, int additional,
                         int total);
    void synthesize(std::int16_t* out, int frames);

    SDL_AudioStream* stream_ = nullptr;
    std::atomic<int> freq_{0};
    std::atomic<int> remaining_{0};
    std::atomic<float> phase_{0.0f};
    std::atomic<float> volume_{1.0f};
    int sample_rate_ = 44100;
};

}  // namespace pulsar::platform
