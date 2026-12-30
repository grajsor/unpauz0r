#pragma once

#include <windows.h>

namespace gz {

enum class Tell { Nothing, Active, Inactive };

struct FocusFacts {
    bool enabled = false;
    bool inFront = false;
    bool minimized = false;
    bool locked = false;
};

// Decides when a game is told that it is active although it is not in front. Once is enough, and
// telling it again and again makes some games move on their own. Keep one for each game window and
// call next() with every change.
//
// Once told, the game is also active for Windows, which has no message to undo that from outside.
// So a game that is told that it is not active has to be told that it is before the user returns:
// Windows sees no change then and tells it nothing, and it would ignore all input.
class FocusRule {
public:
    // `isActive` tells whether the game believes that it is active, as one that has just started does.
    explicit FocusRule(bool isActive = false) : told_(isActive ? Tell::Active : Tell::Nothing) {}
    Tell next(const FocusFacts& facts);
    Tell leave();  // Before the game is left alone.

private:
    bool wasInFront_ = false;  // Ever. Before that the game may still be starting.
    Tell told_;  // Last, since it was in front. What it believes, if that is known.
};

// Sends the messages that Windows sends when the user switches to or away from a window. Does not
// wait for the game. Returns 0 or a Windows error.
DWORD tellGame(HWND window, bool active);

}  // namespace gz
