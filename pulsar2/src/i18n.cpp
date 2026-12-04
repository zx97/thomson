// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "i18n.h"

#include <cstdlib>
#include <cstring>

namespace pulsar::i18n {
namespace {

Language detect() {
    const char* override = std::getenv("PULSAR_LANG");
    if (override != nullptr && override[0] != '\0') {
        if (std::strncmp(override, "fr", 2) == 0) return Language::French;
        if (std::strncmp(override, "en", 2) == 0) return Language::English;
    }
    static const char* const names[] = {"LC_ALL", "LC_MESSAGES", "LANG"};
    for (const char* name : names) {
        const char* value = std::getenv(name);
        if (value == nullptr || value[0] == '\0') continue;
        if (std::strncmp(value, "fr", 2) == 0) return Language::French;
        return Language::English;
    }
    return Language::English;
}

Language g_language = detect();

}  // namespace

Language language() {
    return g_language;
}

void set_language(Language language) {
    g_language = language;
}

bool english() {
    return g_language == Language::English;
}

}  // namespace pulsar::i18n
