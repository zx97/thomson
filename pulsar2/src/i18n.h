// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// Two languages, no framework: the port's own words are written twice, French
// and English, and tr() picks one.  The words taken from the player's binary
// (the original game's screens) are never translated: they are the 1984
// program's own text.
#pragma once

namespace pulsar::i18n {

enum class Language { French, English };

// Detected once from LC_ALL, LC_MESSAGES or LANG, unless --lang or
// PULSAR_LANG says otherwise.  Anything that is not French gives English.
Language language();
void set_language(Language language);
bool english();

inline const char* tr(const char* fr, const char* en) {
    return language() == Language::French ? fr : en;
}

}  // namespace pulsar::i18n
