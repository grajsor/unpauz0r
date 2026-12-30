#pragma once

#include <windows.h>

#include <chrono>
#include <deque>
#include <optional>
#include <vector>

namespace gz {

// In the order in which decideFit() looks at them.
enum class GameState {
    Idle,
    NeedsAdmin,           // Runs as administrator, and unpauz0r does not.
    WaitingForMonitor,
    WaitingForWindow,
    ExclusiveFullscreen,  // Cannot be changed from outside.
    GaveUp,               // The game does not let its window be changed.
    NeedsScalingChoice,   // Would be blurry and could save a lower resolution.
    Fitted,
};

struct FitFacts {
    bool wanted = false;
    bool needsAdmin = false;
    bool monitorConnected = false;
    bool windowSettled = false;
    bool exclusive = false;
    bool gaveUp = false;
    bool scaled = false;
    bool scalingAccepted = false;
};

GameState decideFit(const FitFacts& facts);

// Ends a fight with a game that keeps changing its window back: five times in ten seconds is
// enough.
class RefitLimit {
public:
    bool allow(std::chrono::steady_clock::time_point now);
    void giveBack();  // The last one allowed: it did not happen.

private:
    std::deque<std::chrono::steady_clock::time_point> times_;
};

// Which game gets the controller, by pid. `eligible` starts with the one that was last in front.
// `inFront` may be any process.
std::optional<DWORD> controllerHolder(const std::vector<DWORD>& eligible, DWORD inFront,
                                      std::optional<DWORD> current);

// Whether unpauz0r has to hold the mouse in `area`: not if the game itself already holds it there,
// or in a part of it.
bool mustHoldMouse(const RECT& clip, const RECT& area);

bool holdsMouse(const RECT& clip, const RECT& gameWindow);

}  // namespace gz
