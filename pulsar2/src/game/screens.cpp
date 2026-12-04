// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "game/screens.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>

#include "assets/assets.h"
#include "data/game_data.h"
#include "data/generated_levels.h"
#include "game/game.h"
#include "i18n.h"

namespace pulsar::game {
namespace {

constexpr std::uint8_t kBlack = 0;
constexpr std::uint8_t kRed = 1;
constexpr std::uint8_t kGreen = 2;
constexpr std::uint8_t kYellow = 3;
constexpr std::uint8_t kBlue = 4;
constexpr std::uint8_t kMagenta = 5;
constexpr std::uint8_t kCyan = 6;
constexpr std::uint8_t kWhite = 7;

void centred_text(gfx::Frame& frame, int y, const char* text,
                  std::uint8_t colour) {
    const int x = (gfx::Frame::kWidth - static_cast<int>(std::strlen(text)) * 8) / 2;
    gfx::draw_text(frame, assets::font8x8, x, y, text, colour);
}

// The generated levels' share code, at the top of the title and the menu.
void draw_code(gfx::Frame& frame, const data::GameData& data) {
    if (!data.generation.active) return;
    char line[32];
    std::snprintf(line, sizeof(line), "CODE %s",
                  data::seed_code(data.generation.seed).c_str());
    centred_text(frame, 4, line, kCyan);
}


// ---- the original screens' geometry, measured from the machine ------------
// Positions are pixels; the machine's coordinates are `row<<8 | x/4`, and the
// colours come from the screen captures used to validate the port.
constexpr int kBannerY = 22;          // the 48-pixel logo band
constexpr int kAuthorX = 72, kAuthorY = 93;
constexpr int kCopyrightX = 48, kCopyrightY = 105;
constexpr int kScoreLabelX = 72, kScoreY = 120, kScoreDigitsX = 200;
constexpr int kLevelLabelX = 0, kLevelLabelY = 140;
constexpr int kGaugeX = 88, kGaugeY = 144;      // the 192-pixel line sprite
constexpr int kEndLeftX = 88, kEndRightX = 272, kEndY = 145;
constexpr int kCursorY = 138, kCursorLeft = 96, kCursorRight = 272;
constexpr int kEasyX = 72, kHardX = 248, kLabelsY = 152;
constexpr int kLine1X = 8, kLine1Y = 165;
constexpr int kLine2X = 32, kLine2Y = 180;
constexpr int kLine3X = 48, kLine3Y = 192;

// The title banner, FIGlet "standard" style: six rows of 59 cells.
//   '#' body block   '|' vertical double line   '-' horizontal double line
//   '1' top-left  '2' top-right  '3' bottom-left  '4' bottom-right corners
constexpr const char* kBanner[6] = {
    "######2 ##2   ##2##2     #######2 #####2 ######2     ##2##2",
    "##1--##2##|   ##|##|     ##1----4##1--##2##1--##2    ##|##|",
    "######14##|   ##|##|     #######2#######|######14    ##|##|",
    "##1---4 ##|   ##|##|     3----##|##1--##|##1--##2    ##|##|",
    "##|     3######14#######2#######|##|  ##|##|  ##|    ##|##|",
    "3-4      3-----4 3------43------43-4  3-43-4  3-4    3-43-4",
};
constexpr int kBannerRows = 6;
constexpr int kBannerCellW = 5;
constexpr int kBannerCellH = 8;

// One 5x8 cell of the banner.  The body blocks take `body` and the double
// lines `edge`: the machine's own logo is green and blue in equal parts, so
// the port draws a blue shadow first (see draw_banner) and green over it.
void draw_banner_cell(gfx::Frame& frame, int x, int y, char cell,
                      std::uint8_t body, std::uint8_t edge) {
    const auto line = [&frame, x, y, edge](int cx, int cy) {
        if (cx < 0 || cx >= kBannerCellW || cy < 0 || cy >= kBannerCellH) return;
        frame.at(x + cx, y + cy) = edge;
    };
    switch (cell) {
        case '#':
            for (int cy = 0; cy < kBannerCellH; ++cy) {
                for (int cx = 0; cx < kBannerCellW; ++cx) {
                    frame.at(x + cx, y + cy) = body;
                }
            }
            break;
        case '|':
            for (int cy = 0; cy < kBannerCellH; ++cy) {
                line(1, cy);
                line(3, cy);
            }
            break;
        case '-':
            for (int cx = 0; cx < kBannerCellW; ++cx) {
                line(cx, 2);
                line(cx, 5);
            }
            break;
        case '1':                       // top-left corner
            for (int cx = 0; cx < kBannerCellW; ++cx) { line(cx, 2); line(cx, 5); }
            for (int cy = 2; cy < kBannerCellH; ++cy) line(1, cy);
            for (int cy = 5; cy < kBannerCellH; ++cy) line(3, cy);
            break;
        case '2':                       // top-right corner
            for (int cx = 0; cx < kBannerCellW; ++cx) { line(cx, 2); line(cx, 5); }
            for (int cy = 2; cy < kBannerCellH; ++cy) line(3, cy);
            for (int cy = 5; cy < kBannerCellH; ++cy) line(1, cy);
            break;
        case '3':                       // bottom-left corner
            for (int cx = 0; cx < kBannerCellW; ++cx) { line(cx, 2); line(cx, 5); }
            for (int cy = 0; cy <= 5; ++cy) line(1, cy);
            for (int cy = 0; cy <= 2; ++cy) line(3, cy);
            break;
        case '4':                       // bottom-right corner
            for (int cx = 0; cx < kBannerCellW; ++cx) { line(cx, 2); line(cx, 5); }
            for (int cy = 0; cy <= 5; ++cy) line(3, cy);
            for (int cy = 0; cy <= 2; ++cy) line(1, cy);
            break;
        default:
            break;
    }
}

void draw_banner(gfx::Frame& frame) {
    constexpr int kColumns = 59;
    constexpr int kShadow = 4;          // the original's diagonal extrusion
    const int x0 = (gfx::Frame::kWidth - kColumns * kBannerCellW) / 2;
    // The machine's logo is green letters with a blue shadow climbing down and
    // right, one pixel per step.  Draw the silhouette first, farthest first,
    // then the banner over it.
    for (int step = kShadow; step >= 1; --step) {
        for (int row = 0; row < kBannerRows; ++row) {
            const char* line = kBanner[row];
            for (int col = 0; line[col] != '\0'; ++col) {
                draw_banner_cell(frame, x0 + col * kBannerCellW + step,
                                 kBannerY + row * kBannerCellH + step,
                                 line[col], kBlue, kBlue);
            }
        }
    }
    for (int row = 0; row < kBannerRows; ++row) {
        const char* line = kBanner[row];
        for (int col = 0; line[col] != '\0'; ++col) {
            draw_banner_cell(frame, x0 + col * kBannerCellW,
                             kBannerY + row * kBannerCellH, line[col], kGreen,
                             kBlue);
        }
    }
}


// The words used when there is no binary to read them from: the same layout,
// the same colours, the port's own phrasing.
const data::ScreenText& port_text() {
    static const data::ScreenText text = [] {
        data::ScreenText out;
        out.author = pulsar::i18n::tr("Portage natif 2026", "Native port 2026");
        out.copyright = pulsar::i18n::tr("d'apres Loriciels (1984)", "after Loriciels (1984)");
        out.score_label = pulsar::i18n::tr("Meilleur score:", "Best score:");
        out.level_label = pulsar::i18n::tr("Niveau:", "Level:");
        out.easy = pulsar::i18n::tr("Facile", "Easy");
        out.hard = pulsar::i18n::tr("Difficile", "Hard");
        out.line1 = pulsar::i18n::tr("Difficulte : fleches gauche/droite", "Difficulty: left/right arrows");
        out.line2 = pulsar::i18n::tr("Joueurs : <1> ou <2>", "Players: <1> or <2>");
        out.line3 = pulsar::i18n::tr("Entrainement <E> - Entree : jouer", "Training <E> - Enter: play");
        out.mark1 = "<1>";
        out.mark2 = "<2>";
        out.mark_training = "<E>";
        return out;
    }();
    return text;
}

}  // namespace

void draw_title_screen(gfx::Frame& frame, const data::GameData& data) {
    const data::ScreenText& text = data.text.empty() ? port_text() : data.text;
    frame.clear(kBlack);
    // The original's logo is a 320x48 two-colour bitmap drawn from the
    // binary.  This port draws its own ANSI-style banner instead (same band,
    // same two colours), on the title and on the menu.
    draw_banner(frame);
    gfx::draw_text(frame, assets::font8x8, kAuthorX, kAuthorY,
                   text.author.c_str(), kGreen);
    gfx::draw_text(frame, assets::font8x8, kCopyrightX, kCopyrightY,
                   text.copyright.c_str(), kYellow);
    if (data.fixture || data.generated) {
        // No binary: say which data is on screen and how to get the real one.
        centred_text(frame, 148,
                     data.generated ? "NIVEAUX GENERES" : "DONNEES DE DEMO",
                     data.generated ? kYellow : kGreen);
        centred_text(frame, 160, pulsar::i18n::tr("placez pulsar.bin", "place pulsar.bin"), kCyan);
    }
}

void draw_menu_screen(gfx::Frame& frame, const data::GameData& data,
                      int players, int difficulty, int best_score,
                      bool blink) {
    const data::ScreenText& text = data.text.empty() ? port_text() : data.text;
    frame.clear(kBlack);
    draw_code(frame, data);
    // The machine composes the menu from the same screen: the logo stays on
    // top, then the words and the options.  Without it the menu looked like a
    // different screen after the attract mode returned.
    draw_banner(frame);
    gfx::draw_text(frame, assets::font8x8, kAuthorX, kAuthorY,
                   text.author.c_str(), kGreen);
    gfx::draw_text(frame, assets::font8x8, kCopyrightX, kCopyrightY,
                   text.copyright.c_str(), kYellow);

    gfx::draw_text(frame, assets::font8x8, kScoreLabelX, kScoreY,
                   text.score_label.c_str(), kCyan);
    char digits[8];
    std::snprintf(digits, sizeof(digits), "%05d", best_score);
    gfx::draw_text(frame, assets::font8x8, kScoreDigitsX, kScoreY, digits,
                   kWhite);

    gfx::draw_text(frame, assets::font8x8, kLevelLabelX, kLevelLabelY,
                   text.level_label.c_str(), kWhite);
    gfx::draw_sprite(frame, data.sprites.get(data::SpriteId::MiscWide),
                     kGaugeX, kGaugeY);
    gfx::draw_sprite(frame, data.sprites.get(data::SpriteId::EndMark),
                     kEndLeftX, kEndY);
    gfx::draw_sprite(frame, data.sprites.get(data::SpriteId::EndMark),
                     kEndRightX, kEndY);
    const int cursor_x =
        kCursorLeft + (difficulty - 1) * (kCursorRight - kCursorLeft) /
                          (kLevels - 1);
    gfx::draw_sprite(frame, data.sprites.get(data::SpriteId::Cursor),
                     cursor_x, kCursorY);
    gfx::draw_text(frame, assets::font8x8, kEasyX, kLabelsY,
                   text.easy.c_str(), kWhite);
    gfx::draw_text(frame, assets::font8x8, kHardX, kLabelsY,
                   text.hard.c_str(), kWhite);

    gfx::draw_text(frame, assets::font8x8, kLine1X, kLine1Y,
                   text.line1.c_str(), kRed);
    gfx::draw_text(frame, assets::font8x8, kLine2X, kLine2Y,
                   text.line2.c_str(), kRed);
    gfx::draw_text(frame, assets::font8x8, kLine3X, kLine3Y,
                   text.line3.c_str(), kRed);

    // The three markers blink in the instruction lines: $A77C redraws <1>,
    // <2> and <E> together, in magenta, then erases them with spaces.  The
    // port leaves the red text alone when the blink is off (readable) and
    // highlights all three when it is on, as the capture shows.
    if (!blink) {
        (void)players;
        return;
    }
    const struct {
        const std::string* mark;
        const std::string* line;
        int x;
        int y;
    } markers[3] = {
        {&text.mark1, &text.line2, kLine2X, kLine2Y},
        {&text.mark2, &text.line2, kLine2X, kLine2Y},
        {&text.mark_training, &text.line3, kLine3X, kLine3Y},
    };
    for (const auto& entry : markers) {
        if (entry.mark->empty()) continue;
        const std::size_t at = entry.line->find(*entry.mark);
        if (at == std::string::npos) continue;
        gfx::draw_text(frame, assets::font8x8,
                       entry.x + static_cast<int>(at) * 8, entry.y,
                       entry.mark->c_str(), kMagenta);
    }
}

void draw_life_mark(gfx::Frame& frame, int x, int y) {
    static constexpr const char* kRows[6] = {
        "...33...", "..3333..", ".333333.", "33333333", "...33...", "..3..3..",
    };
    for (int row = 0; row < 6; ++row) {
        for (int col = 0; col < 8; ++col) {
            const char value = kRows[row][col];
            if (value < '0' || value > '7') continue;
            frame.at(x + col, y + row) = static_cast<std::uint8_t>(value - '0');
        }
    }
}

void draw_gauge_frame(gfx::Frame& frame, int x, int y) {
    for (int col = 0; col < 24; ++col) {
        frame.at(x + col, y) = kRed;
        frame.at(x + col, y + 7) = kRed;
    }
    for (int row = 0; row < 8; ++row) {
        frame.at(x, y + row) = kRed;
        frame.at(x + 23, y + row) = kRed;
    }
    // The original block is a red frame around a blue fill; the level digit
    // is drawn on top in green.
    for (int row = 1; row < 7; ++row) {
        for (int col = 1; col < 23; ++col) frame.at(x + col, y + row) = kBlue;
    }
}

void draw_star_mark(gfx::Frame& frame, int x, int y) {
    static constexpr const char* kRows[7] = {
        "...3...", "..333..", "3333333", ".33333.",
        "..333..", ".33.33.", "3.....3",
    };
    for (int row = 0; row < 7; ++row) {
        for (int col = 0; col < 7; ++col) {
            const char value = kRows[row][col];
            if (value < '0' || value > '7') continue;
            frame.at(x + col, y + row) = static_cast<std::uint8_t>(value - '0');
        }
    }
}

}  // namespace pulsar::game
