// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "platform/sdl3_dialog.h"

#include <cstdio>
#include <cstring>
#include <vector>

#include <SDL3/SDL.h>

#include "assets/assets.h"
#include "gfx/frame.h"
#include "gfx/screen.h"
#include "platform/sdl3_renderer.h"

namespace pulsar::platform {
namespace {

struct Picked {
    bool done = false;
    bool failed = false;      // the dialog itself failed (not a cancel)
    std::string uri;
};

void on_file(void* userdata, const char* const* filelist, int) {
    auto* picked = static_cast<Picked*>(userdata);
    if (filelist == nullptr) {
        picked->failed = true;
    } else if (filelist[0] != nullptr) {
        picked->uri = filelist[0];
    }
    picked->done = true;
}

void centred(gfx::Frame& frame, int y, const char* text, std::uint8_t colour) {
    const int width = static_cast<int>(std::strlen(text)) * 8;
    gfx::draw_text(frame, assets::font8x8, (gfx::Frame::kWidth - width) / 2, y,
                   text, colour);
}

void draw_prompt(gfx::Frame& frame) {
    frame.clear(0);
    // A few stars, like the title screen: this is the port's own screen.
    for (int index = 0; index < 40; ++index) {
        const std::uint32_t value = 0x9e3779b9U * static_cast<unsigned>(index + 1);
        const std::uint32_t mixed = value ^ (value >> 15) ^ (value >> 7);
        frame.at(static_cast<int>(mixed % gfx::Frame::kWidth),
                 static_cast<int>((mixed >> 9) % gfx::Frame::kHeight)) = 4;
    }
    centred(frame, 48, "FICHIER DU JEU INTROUVABLE", 3);
    centred(frame, 78, "Touchez pour choisir votre fichier", 7);
    centred(frame, 94, "pulsar.bin ou cassette .k7", 7);
    centred(frame, 118, "copie une seule fois dans l'application", 6);
    centred(frame, 142, "DCMOTO : dcmoto.pages-perso.free.fr", 2);
    // The bottom band is a second choice: play without the original data.
    for (int x = 40; x < gfx::Frame::kWidth - 40; ++x) {
        frame.at(x, 176) = 5;
        frame.at(x, 195) = 5;
    }
    centred(frame, 182, "JOUER SANS LE FICHIER D'ORIGINE", 3);
}

// Copy the picked file (a content:// URI on Android) to `destination`.
bool copy_file(const std::string& source, const std::string& destination) {
    SDL_IOStream* input = SDL_IOFromFile(source.c_str(), "rb");
    if (!input) {
        std::fprintf(stderr, "cannot open %s: %s\n", source.c_str(),
                     SDL_GetError());
        return false;
    }
    const Sint64 size = SDL_GetIOSize(input);
    if (size <= 0) {
        SDL_CloseIO(input);
        std::fprintf(stderr, "%s: empty\n", source.c_str());
        return false;
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    const std::size_t got = SDL_ReadIO(input, bytes.data(), bytes.size());
    SDL_CloseIO(input);
    if (got != bytes.size()) {
        std::fprintf(stderr, "%s: short read\n", source.c_str());
        return false;
    }
    SDL_IOStream* output = SDL_IOFromFile(destination.c_str(), "wb");
    if (!output) {
        std::fprintf(stderr, "cannot write %s: %s\n", destination.c_str(),
                     SDL_GetError());
        return false;
    }
    const std::size_t written = SDL_WriteIO(output, bytes.data(), bytes.size());
    SDL_CloseIO(output);
    return written == bytes.size();
}

}  // namespace

DataChoice ask_for_data_file(Sdl3Renderer& renderer,
                             const std::string& destination) {
    Picked picked;
    bool dialog_open = false;
    const SDL_DialogFileFilter filters[] = {
        {"Pulsar II (pulsar.bin, cassette .k7)", "bin;k7"}};

    while (true) {
        // Our own event loop: the renderer's pump_events() belongs to the
        // game and would consume the taps we need here.
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) return DataChoice::Quit;
            // Escape (or the phone's back button, delivered as a key up)
            // leaves; while the system dialog is open it only cancels it.
            if (!dialog_open && event.type == SDL_EVENT_KEY_UP &&
                (event.key.key == SDLK_ESCAPE ||
                 event.key.key == SDLK_AC_BACK)) {
                return DataChoice::Quit;
            }
            if (!dialog_open && event.type == SDL_EVENT_KEY_DOWN &&
                (event.key.key == SDLK_G || event.key.key == 'g')) {
                return DataChoice::Generated;
            }
            // A tap in the bottom band plays the generated levels; anywhere
            // else opens the picker.
            if (!dialog_open && picked.done == false &&
                (event.type == SDL_EVENT_FINGER_DOWN ||
                 event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)) {
                float y = event.type == SDL_EVENT_FINGER_DOWN
                              ? event.tfinger.y
                              : 0.0f;
                if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                    int window_w = 0;
                    int window_h = 0;
                    if (renderer.window() != nullptr) {
                        SDL_GetWindowSize(renderer.window(), &window_w,
                                          &window_h);
                    }
                    y = window_h > 0 ? event.button.y / window_h : 0.0f;
                }
                if (y > 0.85f) return DataChoice::Generated;
            }
            if (!dialog_open && picked.done == false &&
                (event.type == SDL_EVENT_KEY_DOWN ||
                 event.type == SDL_EVENT_FINGER_DOWN ||
                 event.type == SDL_EVENT_MOUSE_BUTTON_DOWN)) {
                picked = Picked{};
                SDL_ShowOpenFileDialog(on_file, &picked, nullptr, filters, 1,
                                       nullptr, false);
                dialog_open = true;
            }
        }

        if (picked.done) {
            dialog_open = false;
            picked.done = false;
            if (picked.failed) {
                std::fprintf(stderr, "file dialog: %s\n", SDL_GetError());
                picked.failed = false;
                continue;
            }
            if (picked.uri.empty()) continue;      // cancelled: ask again
            if (!copy_file(picked.uri, destination)) {
                picked.uri.clear();
                continue;
            }
            std::printf("game file copied to %s\n", destination.c_str());
            return DataChoice::Picked;
        }

        gfx::Frame frame;
        draw_prompt(frame);
        renderer.submit(frame);
        renderer.present();
        SDL_Delay(16);
    }
}

}  // namespace pulsar::platform
