#pragma once

#include "ui/theme.h"

#include <string>

namespace gz {

// What a text means, decided without knowing how it is painted.
enum class Tone { Dim, Fg, Accent, Warn };

constexpr Color colorOf(Tone tone) {
    switch (tone) {
        case Tone::Fg:
            return Color::Fg;
        case Tone::Accent:
            return Color::Acc;
        case Tone::Warn:
            return Color::Warn;
        case Tone::Dim:
            break;
    }
    return Color::Dim;
}

// The one word at the right of a game in the list.
struct RowWord {
    std::wstring text;
    Tone tone = Tone::Dim;

    bool operator==(const RowWord&) const = default;
};

}  // namespace gz
