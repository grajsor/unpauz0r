#include "core/shortcut.h"

#include <algorithm>
#include <array>
#include <cwctype>
#include <format>
#include <iterator>
#include <string_view>
#include <utility>

namespace gz {
namespace {

constexpr UINT kCtrlAlt = MOD_CONTROL | MOD_ALT;

bool isFunctionKey(UINT key) {
    return key >= VK_F1 && key <= VK_F24;
}

// Keys that only go with others, mouse buttons, and what is no key at all.
bool isNoKeyOfItsOwn(UINT key) {
    constexpr UINT kOthers[] = {VK_SHIFT, VK_CONTROL, VK_MENU,       VK_LWIN,  VK_RWIN,
                                VK_CAPITAL, VK_NUMLOCK, VK_PROCESSKEY, VK_PACKET};
    return key <= VK_XBUTTON2 || key >= 0xFF || (key >= VK_LSHIFT && key <= VK_RMENU) ||
           std::ranges::find(kOthers, key) != std::end(kOthers);
}

bool isUsedByWindows(const Shortcut& shortcut) {
    // F12 is for debuggers. Alt with Tab or Escape switches windows, Ctrl+Shift+Escape opens the Task
    // Manager, and Ctrl+Alt+Delete never gets to a program.
    return shortcut.key == VK_F12 || shortcut.key == VK_TAB || shortcut.key == VK_ESCAPE ||
           shortcut == Shortcut{MOD_ALT, VK_F4} ||
           (shortcut.key == VK_DELETE && (shortcut.modifiers & kCtrlAlt) == kCtrlAlt);
}

std::wstring keyText(UINT key) {
    if (isFunctionKey(key)) {
        return std::format(L"F{}", key - VK_F1 + 1);
    }
    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) {
        return std::wstring(1, static_cast<wchar_t>(key));
    }
    // These share their number with keys of the number pad, and are told apart by a bit.
    constexpr UINT kExtended[] = {VK_PRIOR, VK_NEXT, VK_END,    VK_HOME,   VK_LEFT,  VK_UP,
                                  VK_RIGHT, VK_DOWN, VK_INSERT, VK_DELETE, VK_DIVIDE};
    LONG code = static_cast<LONG>(MapVirtualKeyW(key, MAPVK_VK_TO_VSC)) << 16;
    if (std::ranges::find(kExtended, key) != std::end(kExtended)) {
        code |= KF_EXTENDED << 16;
    }
    std::array<wchar_t, 64> name{};
    const int length = GetKeyNameTextW(code, name.data(), static_cast<int>(name.size()));
    return length > 0 ? std::wstring(name.data(), static_cast<size_t>(length))
                      : std::format(L"key {}", key);
}

}  // namespace

ShortcutProblem checkShortcut(const Shortcut& shortcut) {
    if (shortcut.isNone()) {
        return ShortcutProblem::None;
    }
    constexpr UINT kAllowed = kCtrlAlt | MOD_SHIFT;
    if ((shortcut.modifiers & ~kAllowed) != 0 || isNoKeyOfItsOwn(shortcut.key) ||
        shortcut.key == VK_F12 || shortcut == Shortcut{MOD_ALT, VK_F4}) {
        return ShortcutProblem::Reserved;
    }
    const int modifiers = ((shortcut.modifiers & MOD_CONTROL) != 0) +
                          ((shortcut.modifiers & MOD_ALT) != 0) +
                          ((shortcut.modifiers & MOD_SHIFT) != 0);
    if (modifiers < 2 && !isFunctionKey(shortcut.key)) {
        return ShortcutProblem::TooFewModifiers;
    }
    return isUsedByWindows(shortcut) ? ShortcutProblem::Reserved : ShortcutProblem::None;
}

bool typesCharacter(const Shortcut& shortcut, HKL keyboard) {
    if (shortcut.isNone() || (shortcut.modifiers & kCtrlAlt) != kCtrlAlt) {
        return false;
    }
    std::array<BYTE, 256> keys{};
    for (const int key : {VK_CONTROL, VK_LCONTROL, VK_MENU, VK_RMENU}) {
        keys[static_cast<size_t>(key)] = 0x80;
    }
    if ((shortcut.modifiers & MOD_SHIFT) != 0) {
        keys[VK_SHIFT] = 0x80;
        keys[VK_LSHIFT] = 0x80;
    }
    constexpr UINT kLeaveNoTrace = 1 << 2;  // Of a dead key, for what the user types next.
    std::array<wchar_t, 8> typed{};
    const int count =
        ToUnicodeEx(shortcut.key, MapVirtualKeyExW(shortcut.key, MAPVK_VK_TO_VSC, keyboard),
                    keys.data(), typed.data(), static_cast<int>(typed.size()), kLeaveNoTrace,
                    keyboard);
    return count < 0 || (count > 0 && std::iswcntrl(typed[0]) == 0);
}

std::wstring shortcutText(const Shortcut& shortcut) {
    if (shortcut.isNone()) {
        return L"None";
    }
    std::wstring text;
    constexpr std::pair<UINT, const wchar_t*> kNames[] = {
        {MOD_WIN, L"Win+"}, {MOD_CONTROL, L"Ctrl+"}, {MOD_ALT, L"Alt+"}, {MOD_SHIFT, L"Shift+"}};
    for (const auto& [modifier, name] : kNames) {
        if ((shortcut.modifiers & modifier) != 0) {
            text += name;
        }
    }
    return text + keyText(shortcut.key);
}

bool hasAltGr(HKL keyboard) {
    if (keyboard == nullptr) {
        return false;
    }
    for (UINT key = '0'; key <= 0xFE; ++key) {
        if (typesCharacter({kCtrlAlt, key}, keyboard)) {
            return true;
        }
    }
    return false;
}

}  // namespace gz
