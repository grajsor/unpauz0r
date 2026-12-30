#pragma once

#include <windows.h>

#include <string>

namespace gz {

// A key with Ctrl, Alt and Shift, as RegisterHotKey takes them.
struct Shortcut {
    UINT modifiers = 0;
    UINT key = 0;        // A virtual key. 0 is no shortcut.

    bool isNone() const { return key == 0; }
    bool operator==(const Shortcut&) const = default;
};

inline constexpr Shortcut kDefaultShortcut{MOD_CONTROL | MOD_ALT, 'P'};  // As in projection.
inline constexpr Shortcut kDefaultMuteShortcut{MOD_CONTROL | MOD_ALT, 'M'};

// What it does. Also its number for Windows.
enum class ShortcutId { Borderless = 1, Mute = 2 };

enum class ShortcutProblem {
    None,
    TooFewModifiers,  // It would take away a normal key, or something like Ctrl+C.
    Reserved,         // By Windows.
    TypesCharacter,   // With AltGr, which is the same as Ctrl+Alt. Only worth telling.
    Taken,            // By another program.
    UsedHere,         // By unpauz0r, for something else.
};

// Whether it may be used at all, wherever it is asked. Never TypesCharacter or Taken.
ShortcutProblem checkShortcut(const Shortcut& shortcut);

// Whether it types something on this keyboard.
bool typesCharacter(const Shortcut& shortcut, HKL keyboard);

// Such as "Ctrl+Alt+P", or "None". Some keys have a name in the user's language.
std::wstring shortcutText(const Shortcut& shortcut);

// Whether the right Alt key of this keyboard is AltGr, which is Ctrl and Alt in one.
bool hasAltGr(HKL keyboard);

}  // namespace gz
