#include "core/shortcut.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <algorithm>
#include <iterator>

using namespace gz;

namespace {
constexpr UINT kCtrlAlt = MOD_CONTROL | MOD_ALT;
}

TEST_CASE("shortcut: which may be used") {
    CHECK(checkShortcut(kDefaultShortcut) == ShortcutProblem::None);
    CHECK(checkShortcut({MOD_CONTROL | MOD_SHIFT, 'B'}) == ShortcutProblem::None);
    CHECK(checkShortcut({MOD_ALT | MOD_SHIFT, VK_SPACE}) == ShortcutProblem::None);
    CHECK(checkShortcut({kCtrlAlt | MOD_SHIFT, '1'}) == ShortcutProblem::None);
    CHECK(checkShortcut({0, VK_F5}) == ShortcutProblem::None);
    CHECK(checkShortcut({0, VK_F24}) == ShortcutProblem::None);
    CHECK(checkShortcut({MOD_SHIFT, VK_F1}) == ShortcutProblem::None);
    CHECK(checkShortcut({}) == ShortcutProblem::None);

    CHECK(checkShortcut({0, 'B'}) == ShortcutProblem::TooFewModifiers);
    CHECK(checkShortcut({MOD_SHIFT, 'B'}) == ShortcutProblem::TooFewModifiers);
    CHECK(checkShortcut({MOD_CONTROL, 'C'}) == ShortcutProblem::TooFewModifiers);
    CHECK(checkShortcut({MOD_ALT, VK_TAB}) == ShortcutProblem::TooFewModifiers);

    CHECK(checkShortcut({0, VK_F12}) == ShortcutProblem::Reserved);
    CHECK(checkShortcut({kCtrlAlt, VK_F12}) == ShortcutProblem::Reserved);
    CHECK(checkShortcut({MOD_ALT, VK_F4}) == ShortcutProblem::Reserved);
    CHECK(checkShortcut({MOD_CONTROL | MOD_WIN, 'B'}) == ShortcutProblem::Reserved);
    CHECK(checkShortcut({kCtrlAlt, VK_DELETE}) == ShortcutProblem::Reserved);
    CHECK(checkShortcut({MOD_CONTROL | MOD_SHIFT, VK_ESCAPE}) == ShortcutProblem::Reserved);
    CHECK(checkShortcut({kCtrlAlt, VK_TAB}) == ShortcutProblem::Reserved);
    // No key at all, only one that goes with others.
    CHECK(checkShortcut({kCtrlAlt, VK_CONTROL}) == ShortcutProblem::Reserved);
    CHECK(checkShortcut({kCtrlAlt, VK_LWIN}) == ShortcutProblem::Reserved);
    CHECK(checkShortcut({kCtrlAlt, 0x1FF}) == ShortcutProblem::Reserved);
}

TEST_CASE("shortcut: AltGr types characters on some keyboards") {
    // Only one that the user has anyway. Loading another would add it to their list of languages.
    HKL keyboards[32]{};
    const int count = GetKeyboardLayoutList(static_cast<int>(std::size(keyboards)), keyboards);
    const auto end = keyboards + count;
    const auto swedish =
        std::find_if(keyboards, end, [](HKL keyboard) { return LOWORD(keyboard) == 0x041D; });
    if (swedish == end) {
        MESSAGE("skipped, as this PC has no Swedish keyboard");
        return;
    }
    CHECK(typesCharacter({kCtrlAlt, '2'}, *swedish));  // @
    CHECK(typesCharacter({kCtrlAlt, 'E'}, *swedish));  // The euro sign.
    CHECK(typesCharacter({kCtrlAlt, VK_OEM_1}, *swedish));  // A dead key.
    CHECK_FALSE(typesCharacter(kDefaultShortcut, *swedish));
    CHECK_FALSE(typesCharacter({MOD_CONTROL | MOD_SHIFT, '2'}, *swedish));
    CHECK_FALSE(typesCharacter({kCtrlAlt, VK_F5}, *swedish));
    CHECK_FALSE(typesCharacter({kCtrlAlt, VK_RETURN}, *swedish));
    CHECK_FALSE(typesCharacter({}, *swedish));
}

TEST_CASE("shortcut: keyboards with AltGr") {
    HKL keyboards[32]{};
    const int count = GetKeyboardLayoutList(static_cast<int>(std::size(keyboards)), keyboards);
    for (int i = 0; i < count; ++i) {
        if (LOWORD(keyboards[i]) == 0x041D) {
            CHECK(hasAltGr(keyboards[i]));
        }
    }
    CHECK_FALSE(hasAltGr(nullptr));
}

TEST_CASE("shortcut: in words") {
    CHECK(shortcutText(kDefaultShortcut) == L"Ctrl+Alt+P");
    CHECK(shortcutText({MOD_SHIFT | MOD_CONTROL, '7'}) == L"Ctrl+Shift+7");
    CHECK(shortcutText({kCtrlAlt | MOD_SHIFT, VK_F11}) == L"Ctrl+Alt+Shift+F11");
    CHECK(shortcutText({0, VK_F5}) == L"F5");
    CHECK(shortcutText({}) == L"None");
    // The names of these depend on the language.
    CHECK(shortcutText({kCtrlAlt, VK_HOME}).size() > std::size(L"Ctrl+Alt+") - 1);
    CHECK(shortcutText({kCtrlAlt, VK_HOME}) != shortcutText({kCtrlAlt, VK_NUMPAD7}));
}
