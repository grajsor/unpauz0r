#include "core/focus.h"

#include "dummy_window.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <chrono>
#include <vector>

using gz::FocusFacts;
using gz::FocusRule;
using gz::Tell;
using gz::tellGame;

namespace {

constexpr FocusFacts kFront{.enabled = true, .inFront = true};
constexpr FocusFacts kAway{.enabled = true};
constexpr FocusFacts kAwayOff{};
constexpr FocusFacts kMinimized{.enabled = true, .minimized = true};
constexpr FocusFacts kLocked{.enabled = true, .locked = true};

using Messages = std::vector<DummyGame::Message>;

}  // namespace

TEST_CASE("focus rule: once each time the game loses the focus") {
    FocusRule rule;
    CHECK(rule.next(kFront) == Tell::Nothing);
    CHECK(rule.next(kAway) == Tell::Active);
    for (int i = 0; i < 100; ++i) {
        REQUIRE(rule.next(kAway) == Tell::Nothing);
    }
    CHECK(rule.next(kFront) == Tell::Nothing);
    CHECK(rule.next(kAway) == Tell::Active);
    CHECK(rule.next(kAway) == Tell::Nothing);
}

TEST_CASE("focus rule: nothing for a game that was never in front") {
    FocusRule rule;
    CHECK(rule.next(kAway) == Tell::Nothing);
    CHECK(rule.next(kAwayOff) == Tell::Nothing);
    CHECK(rule.next(kAway) == Tell::Nothing);
}

TEST_CASE("focus rule: a game that the user minimises may pause") {
    FocusRule rule;
    rule.next(kFront);
    CHECK(rule.next(kMinimized) == Tell::Nothing);
    CHECK(rule.next(kMinimized) == Tell::Nothing);

    // Also when it was kept active before.
    rule.next(kFront);
    CHECK(rule.next(kAway) == Tell::Active);
    CHECK(rule.next(kMinimized) == Tell::Inactive);
    CHECK(rule.next(kMinimized) == Tell::Nothing);
    CHECK(rule.next(kFront) == Tell::Active);
    CHECK(rule.next(kFront) == Tell::Nothing);
}

// Final Fantasy stayed deaf after being told that it is not active: for Windows it still was, so
// Windows had nothing to tell when the user came back.
TEST_CASE("focus rule: turning the option off and on while the user is elsewhere") {
    FocusRule rule;
    rule.next(kFront);
    CHECK(rule.next(kAway) == Tell::Active);
    CHECK(rule.next(kAwayOff) == Tell::Nothing);
    CHECK(rule.next(kAway) == Tell::Nothing);  // It still believes so.
    CHECK(rule.next(kAwayOff) == Tell::Nothing);
    CHECK(rule.next({.inFront = true}) == Tell::Nothing);
    CHECK(rule.next(kAwayOff) == Tell::Nothing);
    CHECK(rule.next(kAway) == Tell::Active);
}

TEST_CASE("focus rule: a game is never left believing that it is not active") {
    FocusRule rule;
    rule.next(kFront);
    CHECK(rule.leave() == Tell::Nothing);
    CHECK(rule.next(kAway) == Tell::Active);
    CHECK(rule.leave() == Tell::Nothing);
    CHECK(rule.next(kLocked) == Tell::Inactive);

    SUBCASE("when the user comes back to it") {
        CHECK(rule.next(kFront) == Tell::Active);
        CHECK(rule.next(kFront) == Tell::Nothing);
    }
    SUBCASE("when the user comes back to it after turning the option off") {
        CHECK(rule.next(kAwayOff) == Tell::Active);
        CHECK(rule.next(kAwayOff) == Tell::Nothing);
        CHECK(rule.next({.inFront = true}) == Tell::Nothing);
    }
    SUBCASE("when unpauz0r stops") {
        CHECK(rule.leave() == Tell::Active);
        CHECK(rule.leave() == Tell::Nothing);
    }
}

TEST_CASE("focus rule: without the option the game is told nothing") {
    FocusRule rule;
    CHECK(rule.next({.inFront = true}) == Tell::Nothing);
    CHECK(rule.next(kAwayOff) == Tell::Nothing);
}

TEST_CASE("focus rule: locking Windows pauses, unlocking goes on") {
    FocusRule rule;
    rule.next(kFront);
    CHECK(rule.next(kAway) == Tell::Active);
    CHECK(rule.next(kLocked) == Tell::Inactive);
    CHECK(rule.next(kLocked) == Tell::Nothing);
    CHECK(rule.next(kAway) == Tell::Active);
    CHECK(rule.next(kAway) == Tell::Nothing);
}

TEST_CASE("focus rule: a game that starts in the background pauses while Windows is locked too") {
    FocusRule rule(true);
    CHECK(rule.next(kAway) == Tell::Nothing);
    CHECK(rule.next(kLocked) == Tell::Inactive);
    CHECK(rule.next(kLocked) == Tell::Nothing);
    CHECK(rule.next(kAway) == Tell::Active);
    CHECK(rule.next(kAway) == Tell::Nothing);

    FocusRule off(true);
    CHECK(off.next(kAwayOff) == Tell::Nothing);
    CHECK(off.next({.locked = true}) == Tell::Nothing);

    // From the first time in front it is like any other.
    FocusRule visited(true);
    CHECK(visited.next(kFront) == Tell::Nothing);
    CHECK(visited.next(kAway) == Tell::Active);
}

TEST_CASE("focus rule: locking with the game in front leaves it to Windows") {
    FocusRule rule;
    rule.next(kFront);
    CHECK(rule.next({.enabled = true, .inFront = true, .locked = true}) == Tell::Nothing);
    CHECK(rule.next(kLocked) == Tell::Nothing);
    CHECK(rule.next(kFront) == Tell::Nothing);
}

TEST_CASE("tell game: active") {
    DummyGame game;
    game.takeMessages();
    CHECK(tellGame(game.window(), true) == 0);
    CHECK(game.takeMessages() == Messages{{WM_NCACTIVATE, TRUE},
                                          {WM_ACTIVATE, WA_ACTIVE},
                                          {WM_ACTIVATEAPP, TRUE},
                                          {WM_SETFOCUS, 0}});
}

TEST_CASE("tell game: inactive") {
    DummyGame game;
    game.takeMessages();
    CHECK(tellGame(game.window(), false) == 0);
    CHECK(game.takeMessages() == Messages{{WM_NCACTIVATE, FALSE},
                                          {WM_ACTIVATE, WA_INACTIVE},
                                          {WM_ACTIVATEAPP, FALSE},
                                          {WM_KILLFOCUS, 0}});
}

TEST_CASE("tell game: a hung game gets them later, without a wait") {
    DummyGame game;
    game.takeMessages();
    game.hang();
    const auto start = std::chrono::steady_clock::now();
    CHECK(tellGame(game.window(), true) == 0);
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(50));
    game.wake();
    CHECK(game.takeMessages().size() == 4);
}

TEST_CASE("tell game: a closed window gives an error") {
    DummyGame game;
    const HWND window = game.window();
    game.closeWindow();
    CHECK(tellGame(window, true) == ERROR_INVALID_WINDOW_HANDLE);
}
