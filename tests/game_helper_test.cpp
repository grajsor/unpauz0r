#include "core/game_helper.h"

#include "core/focus.h"
#include "dummy_window.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <filesystem>
#include <vector>

using gz::GameHelper;
using gz::helperFile;
using gz::tellGame;

namespace {

using Messages = std::vector<DummyGame::Message>;

const Messages kLost{{WM_NCACTIVATE, 0}, {WM_ACTIVATE, 0}, {WM_ACTIVATEAPP, 0}, {WM_KILLFOCUS, 0}};
const Messages kWon{{WM_NCACTIVATE, 1}, {WM_ACTIVATE, 1}, {WM_ACTIVATEAPP, 1}, {WM_SETFOCUS, 0}};

void startHelper(GameHelper& helper, const DummyGame& game, bool believe = true) {
    REQUIRE(helper.start(game.window(), helperFile(), believe) == 0);
    REQUIRE(eventually([&] { return helper.works(); }));
}

}  // namespace

TEST_CASE("helper: the game believes that it is in front") {
    DummyGame game;
    CHECK_FALSE(game.believesInFront());
    GameHelper helper;
    CHECK(helper.window() == nullptr);
    CHECK_FALSE(helper.works());
    startHelper(helper, game);
    CHECK(helper.window() == game.window());
    CHECK(helper.found() ==
          L"GetForegroundWindow, GetActiveWindow, GetFocus, ClipCursor, SetCursorPos");
    CHECK(game.believesInFront());

    // As Windows tells it. The messages of unpauz0r look the same.
    game.takeMessages();
    tellGame(game.window(), false);
    CHECK(game.takeMessages().empty());
    tellGame(game.window(), true);
    CHECK(game.takeMessages() == kWon);

    helper.stop();
    CHECK(helper.window() == nullptr);
    game.takeMessages();
    CHECK_FALSE(game.believesInFront());
    tellGame(game.window(), false);
    CHECK(game.takeMessages() == kLost);
}

TEST_CASE("helper: it cannot touch the mouse meanwhile") {
    RECT before{};
    GetClipCursor(&before);
    // One pixel less, so that the user would not notice if this failed.
    const RECT area{before.left, before.top, before.right - 1, before.bottom};
    DummyGame game;
    GameHelper helper;
    startHelper(helper, game);
    game.lockMouse(area);
    CHECK(game.believesInFront());  // It has handled the command by now.
    RECT after{};
    GetClipCursor(&after);
    ClipCursor(nullptr);
    CHECK(EqualRect(&before, &after));
}

TEST_CASE("helper: steps aside, and the game hears what was held back") {
    DummyGame game;
    GameHelper helper;
    startHelper(helper, game);
    game.takeMessages();
    tellGame(game.window(), false);
    CHECK(game.takeMessages().empty());

    helper.believe(false);
    CHECK(game.takeMessages() == kLost);
    CHECK_FALSE(game.believesInFront());
    tellGame(game.window(), false);
    CHECK(game.takeMessages() == kLost);

    helper.believe(true);
    CHECK(game.believesInFront());
    CHECK(game.takeMessages().empty());

    SUBCASE("nothing was held back since it was told that it is active") {
        tellGame(game.window(), false);
        tellGame(game.window(), true);
        game.takeMessages();
        helper.believe(false);
        CHECK(game.takeMessages().empty());
    }
    SUBCASE("stopping is stepping aside too") {
        tellGame(game.window(), false);
        helper.stop();
        CHECK(game.takeMessages() == kLost);
    }
}

TEST_CASE("helper: can start without effect, and more than once") {
    DummyGame game;
    {
        GameHelper helper;
        startHelper(helper, game, false);
        CHECK_FALSE(game.believesInFront());
        helper.believe(true);
        CHECK(game.believesInFront());
    }
    CHECK(eventually([&] { return !game.believesInFront(); }));
    GameHelper again;
    startHelper(again, game);
    CHECK(game.believesInFront());
    game.takeMessages();
    tellGame(game.window(), true);
    CHECK(game.takeMessages() == kWon);  // Once, not once for each start.
}

TEST_CASE("helper: a new window of the game") {
    DummyGame game;
    GameHelper helper;
    startHelper(helper, game);
    game.recreate();
    CHECK_FALSE(helper.works());
    CHECK_FALSE(game.believesInFront());
    helper.stop();
    startHelper(helper, game);
    CHECK(game.believesInFront());
}

TEST_CASE("helper: a game that is busy gets it later") {
    DummyGame game;
    GameHelper helper;
    game.hang();
    CHECK(helper.start(game.window(), helperFile(), true) == 0);
    Sleep(50);
    CHECK_FALSE(helper.works());
    helper.believe(false);  // Comes too early, and must not be forgotten.
    game.wake();
    CHECK(eventually([&] { return helper.works(); }));
    CHECK(game.believesInFront());
    helper.believe(false);
    CHECK_FALSE(game.believesInFront());
}

TEST_CASE("helper: what cannot work") {
    DummyGame game;
    GameHelper helper;
    CHECK(helper.start(game.window(), L"C:\\missing\\helper.dll", true) != 0);
    CHECK(helper.window() == nullptr);
    CHECK(helper.start(nullptr, helperFile(), true) != 0);
    helper.believe(true);
    helper.stop();
    CHECK_FALSE(game.believesInFront());
}
