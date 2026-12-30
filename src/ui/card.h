#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

namespace gz {

struct CardButton {
    int id = 0;
    std::wstring text;

    bool operator==(const CardButton&) const = default;
};

struct CardPicture {
    int id = 0;
    HICON icon = nullptr;  // Of the caller, who keeps it until the card is gone.
    std::wstring text;

    bool operator==(const CardPicture&) const = default;
};

struct Card {
    std::wstring heading;
    std::wstring text;
    std::vector<CardButton> buttons;
    int defaultId = 0;
    int cancelId = 0;       // Escape, and closeCard(). Has to change nothing.
    std::vector<CardPicture> pictures{};
    bool byItself = false;  // The user has not asked for it: it comes above all other windows, also a
                            // game. What is typed for the game does not answer it, but for Escape:
                            // no button has the keys until the user goes to one with Tab.

    bool operator==(const Card&) const = default;
};

// Waits for the answer: the id of a button. It is a small window below the title bar of `owner`,
// which cannot be used meanwhile. `left` is where it begins in the client area of `owner`, else it
// is in the middle.
int showCard(HWND owner, const Card& card, std::optional<int> left = std::nullopt);

// For all that are open on this thread: the colors have changed.
void cardsThemeChanged();

// Answers the one that is open for `owner`, if any, as Escape does.
void closeCard(HWND owner);

}  // namespace gz
