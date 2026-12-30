#include "app/launcher.h"

#include <doctest/doctest.h>

using namespace gz;
using Act = LauncherList::Act;

namespace {

std::vector<LauncherGame> someGames(size_t count) {
    std::vector<LauncherGame> games;
    for (size_t i = 0; i < count; ++i) {
        games.push_back({L"C:\\" + std::to_wstring(i) + L".exe", L"Game " + std::to_wstring(i)});
    }
    return games;
}

}  // namespace

TEST_CASE("launcher: in which order the games come") {
    std::vector<LauncherGame> games{{L"a", L"Zelda", false, 0},   {L"b", L"astral Chain", false, 0},
                                    {L"c", L"Balatro", false, 50}, {L"d", L"Dome Keeper", true, 10},
                                    {L"e", L"Disco", false, 90}};
    sortForLauncher(games);
    std::wstring order;
    for (const LauncherGame& game : games) {
        order += game.exePath;
    }
    CHECK(order == L"decba");
}

TEST_CASE("launcher: moving and choosing") {
    LauncherList launcher;
    launcher.open(someGames(3));
    CHECK(launcher.chosen() == 0);
    CHECK(launcher.press(PadEvent::Down) == Act::Changed);
    CHECK(launcher.chosen() == 1);
    CHECK(launcher.press(PadEvent::A) == Act::Start);
    CHECK(launcher.press(PadEvent::Down) == Act::Changed);
    CHECK(launcher.press(PadEvent::Down) == Act::Changed);
    CHECK(launcher.chosen() == 0);
    CHECK(launcher.press(PadEvent::Up) == Act::Changed);
    CHECK(launcher.chosen() == 2);
    CHECK(launcher.press(PadEvent::B) == Act::Close);
    CHECK(launcher.press(PadEvent::Toggle) == Act::Close);
    CHECK(launcher.press(PadEvent::Released) == Act::None);
    launcher.open(someGames(3));
    CHECK(launcher.chosen() == 0);
}

TEST_CASE("launcher: without games") {
    LauncherList launcher;
    launcher.open({});
    CHECK(launcher.press(PadEvent::Down) == Act::None);
    CHECK(launcher.press(PadEvent::A) == Act::None);
    CHECK(launcher.press(PadEvent::B) == Act::Close);
    CHECK(launcher.first(5) == 0);
}

namespace {

// Two games, of which the first one runs, and the second one is wanted.
struct Switch {
    LauncherList launcher;
    std::vector<LauncherGame> games = someGames(3);
    Switch() {
        games[0].running = true;
        launcher.open(games);
        launcher.press(PadEvent::Down);
        REQUIRE(launcher.press(PadEvent::A) == Act::Changed);
        REQUIRE(launcher.question().has_value());
    }
};

}  // namespace

TEST_CASE("launcher: while a game runs") {
    LauncherList launcher;
    std::vector<LauncherGame> games = someGames(3);
    games[0].running = true;
    launcher.open(games);
    CHECK_FALSE(launcher.question().has_value());
    CHECK(launcher.press(PadEvent::A) == Act::Return);
    CHECK(launcher.target().name == L"Game 0");
}

TEST_CASE("launcher: asks before it closes a game") {
    Switch now;
    LauncherList& launcher = now.launcher;
    const LauncherQuestion question = *launcher.question();
    CHECK(question.heading == L"Close Game 0 first?");
    CHECK(question.text.find(L"Game 1 starts once Game 0 has closed") == 0);
    CHECK(question.buttons == std::vector<std::wstring>{L"Keep Playing", L"Close and Start"});
    CHECK(question.chosen == 0);  // Nothing is lost by a press too many.
    SUBCASE("keep playing") {
        CHECK(launcher.press(PadEvent::A) == Act::Return);
        CHECK(launcher.target().name == L"Game 0");
    }
    SUBCASE("B only closes the question") {
        CHECK(launcher.press(PadEvent::B) == Act::Changed);
        CHECK_FALSE(launcher.question().has_value());
        CHECK(launcher.chosen() == 1);
        CHECK(launcher.press(PadEvent::B) == Act::Close);
    }
    SUBCASE("choosing") {
        CHECK(launcher.press(PadEvent::Left) == Act::None);
        CHECK(launcher.press(PadEvent::Right) == Act::Changed);
        CHECK(launcher.question()->chosen == 1);
        CHECK(launcher.press(PadEvent::Right) == Act::None);
        CHECK(launcher.press(PadEvent::Down) == Act::None);
        CHECK(launcher.chosen() == 1);
        CHECK(launcher.press(PadEvent::Left) == Act::Changed);
        CHECK(launcher.question()->chosen == 0);
    }
    SUBCASE("another look") {
        CHECK(launcher.press(PadEvent::Select) == Act::Look);
        CHECK(launcher.question().has_value());
    }
    SUBCASE("the game ends by itself") {
        now.games[0].running = false;
        launcher.update(now.games);
        CHECK_FALSE(launcher.question().has_value());
        CHECK(launcher.press(PadEvent::A) == Act::Start);
        CHECK(launcher.target().name == L"Game 1");
    }
    SUBCASE("not the next time") {
        launcher.open(now.games);
        CHECK_FALSE(launcher.question().has_value());
    }
}

TEST_CASE("launcher: closes one game and starts another") {
    Switch now;
    LauncherList& launcher = now.launcher;
    launcher.press(PadEvent::Right);
    CHECK_FALSE(launcher.isClosing());
    REQUIRE(launcher.press(PadEvent::A) == Act::CloseGame);
    CHECK(launcher.target().name == L"Game 0");
    CHECK(launcher.isClosing());
    CHECK(launcher.question()->heading == L"Closing Game 0…");
    CHECK(launcher.question()->buttons.empty());
    CHECK(launcher.press(PadEvent::A) == Act::None);
    CHECK(launcher.press(PadEvent::Down) == Act::None);
    SUBCASE("it has closed") {
        CHECK(launcher.gameClosed() == Act::Start);
        CHECK(launcher.target().name == L"Game 1");
        CHECK_FALSE(launcher.question().has_value());
        CHECK_FALSE(launcher.games()[0].running);
    }
    SUBCASE("the list changes meanwhile") {
        std::swap(now.games[1], now.games[2]);
        now.games[0].running = false;
        launcher.update(now.games);
        CHECK(launcher.isClosing());
        CHECK(launcher.gameClosed() == Act::Start);
        CHECK(launcher.target().name == L"Game 1");
    }
    SUBCASE("B: the other one does not start") {
        CHECK(launcher.press(PadEvent::B) == Act::Changed);
        CHECK_FALSE(launcher.isClosing());
        CHECK_FALSE(launcher.question().has_value());
        CHECK(launcher.gameClosed() == Act::None);
    }
    SUBCASE("it does not close") {
        launcher.gameStays();
        CHECK_FALSE(launcher.isClosing());
        const LauncherQuestion question = *launcher.question();
        CHECK(question.heading == L"Game 0 is still open");
        CHECK(question.text.find(L"Game 1 was not started") != std::wstring::npos);
        CHECK(question.buttons == std::vector<std::wstring>{L"Back to the Game", L"Stay Here"});
        SUBCASE("back") {
            CHECK(launcher.press(PadEvent::A) == Act::Return);
            CHECK(launcher.target().name == L"Game 0");
        }
        SUBCASE("a game that hangs is not in the list, but still open") {
            now.games[0].running = false;
            launcher.update(now.games);
            CHECK(launcher.question().has_value());
            CHECK(launcher.isWatching());
        }
        SUBCASE("it closes after all") {
            CHECK(launcher.gameClosed() == Act::Changed);  // Too late for the other one.
            CHECK_FALSE(launcher.question().has_value());
            CHECK_FALSE(launcher.games()[0].running);
            CHECK_FALSE(launcher.isWatching());
        }
        SUBCASE("stay") {
            launcher.press(PadEvent::Right);
            CHECK(launcher.press(PadEvent::A) == Act::Changed);
            CHECK_FALSE(launcher.question().has_value());
        }
    }
}

TEST_CASE("launcher: two games run") {
    LauncherList launcher;
    std::vector<LauncherGame> games = someGames(3);
    games[0].running = games[1].running = true;
    launcher.open(games);
    launcher.press(PadEvent::Up);
    launcher.press(PadEvent::A);
    launcher.press(PadEvent::Right);
    REQUIRE(launcher.press(PadEvent::A) == Act::CloseGame);
    CHECK(launcher.gameClosed() == Act::Changed);  // Asks about the other one too.
    REQUIRE(launcher.question().has_value());
    CHECK(launcher.question()->heading == L"Close Game 1 first?");
    CHECK(launcher.question()->chosen == 0);
}

TEST_CASE("launcher: the chosen game stays chosen when the list changes") {
    LauncherList launcher;
    std::vector<LauncherGame> games = someGames(4);
    launcher.open(games);
    launcher.press(PadEvent::Down);
    launcher.press(PadEvent::Down);
    std::swap(games[0], games[2]);
    launcher.update(games);
    CHECK(launcher.chosen() == 0);
    launcher.update({games[1]});
    CHECK(launcher.chosen() == 0);
    launcher.update({});
    CHECK(launcher.chosen() == 0);
}

TEST_CASE("launcher: which rows are shown") {
    LauncherList launcher;
    launcher.open(someGames(10));
    CHECK(launcher.first(4) == 0);
    for (int i = 0; i < 3; ++i) {
        launcher.press(PadEvent::Down);
    }
    CHECK(launcher.first(4) == 0);
    launcher.press(PadEvent::Down);
    CHECK(launcher.first(4) == 1);
    launcher.press(PadEvent::Up);
    CHECK(launcher.first(4) == 1);
    launcher.press(PadEvent::Up);
    launcher.press(PadEvent::Up);
    launcher.press(PadEvent::Up);
    CHECK(launcher.first(4) == 0);
    launcher.press(PadEvent::Up);
    CHECK(launcher.first(4) == 6);
    CHECK(launcher.first(20) == 0);
}

TEST_CASE("launcher: opens on the screen of most games") {
    const auto monitor = [](uint16_t product, LONG left, bool primary) {
        return Monitor{{"TST", product, 5, product, L"Test"}, nullptr, {left, 0, left + 1920, 1080}, primary};
    };
    const std::vector<Monitor> monitors{monitor(1, 0, false), monitor(2, 1920, true), monitor(3, 3840, false)};
    const auto on = [&](std::initializer_list<int> products) {
        std::vector<GameProfile> games(1);  // One without a screen.
        for (const int product : products) {
            games.emplace_back().monitor = monitor(static_cast<uint16_t>(product), 0, false).id;
        }
        const Monitor* const found = screenForLauncher(monitors, games);
        return found != nullptr ? found->id.product : 0;
    };
    CHECK(on({3, 1, 3}) == 3);
    CHECK(on({1}) == 1);
    CHECK(on({}) == 2);
    CHECK(on({9, 9}) == 2);  // That one is not connected.
    CHECK(screenForLauncher({}, {}) == nullptr);
    // The one that the user has chosen, if it is there.
    const std::vector<GameProfile> none;
    CHECK(screenForLauncher(monitors, none, monitor(1, 0, false).id) == &monitors[0]);
    CHECK(screenForLauncher(monitors, none, monitor(9, 0, false).id) == &monitors[1]);
}

TEST_CASE("launcher: Select goes through the looks") {
    LauncherList launcher;
    CHECK(launcher.look() == LauncherLook::List);
    launcher.open(someGames(8));
    launcher.press(PadEvent::Down);
    CHECK(launcher.press(PadEvent::Select) == Act::Look);
    CHECK(launcher.look() == LauncherLook::Strip);
    CHECK(launcher.press(PadEvent::Select) == Act::Look);
    CHECK(launcher.look() == LauncherLook::Grid);
    CHECK(launcher.press(PadEvent::Select) == Act::Look);
    CHECK(launcher.look() == LauncherLook::List);
    CHECK(launcher.chosen() == 1);
    launcher.open({});
    CHECK(launcher.press(PadEvent::Select) == Act::Look);
    launcher.open(someGames(2));
    CHECK(launcher.look() == LauncherLook::Strip);
}

TEST_CASE("launcher: moving in the list and the strip") {
    LauncherList launcher;
    launcher.open(someGames(3));
    CHECK(launcher.press(PadEvent::Right) == Act::None);
    CHECK(launcher.press(PadEvent::Left) == Act::None);
    launcher.setLook(LauncherLook::Strip);
    CHECK(launcher.press(PadEvent::Up) == Act::None);
    CHECK(launcher.press(PadEvent::Down) == Act::None);
    CHECK(launcher.chosen() == 0);
    CHECK(launcher.press(PadEvent::Right) == Act::Changed);
    CHECK(launcher.chosen() == 1);
    CHECK(launcher.press(PadEvent::Left) == Act::Changed);
    CHECK(launcher.press(PadEvent::Left) == Act::Changed);
    CHECK(launcher.chosen() == 2);
}

TEST_CASE("launcher: moving in the grid") {
    LauncherList launcher;
    launcher.open(someGames(13));  // In rows of 5, 5 and 3.
    launcher.setLook(LauncherLook::Grid);
    launcher.setColumns(5);
    const auto go = [&](std::initializer_list<PadEvent> events) {
        for (const PadEvent event : events) {
            CHECK(launcher.press(event) == Act::Changed);
        }
        return launcher.chosen();
    };
    using enum PadEvent;
    CHECK(go({Right, Right, Right, Right}) == 4);
    CHECK(go({Right}) == 5);
    CHECK(go({Left}) == 4);
    CHECK(go({Down}) == 9);
    CHECK(go({Down}) == 12);  // Nothing below, but there is another row.
    CHECK(go({Right}) == 0);
    CHECK(go({Left}) == 12);
    CHECK(go({Down}) == 2);
    CHECK(go({Up}) == 12);
    CHECK(go({Up}) == 7);
    CHECK(go({Left, Left, Up}) == 0);
    CHECK(go({Up}) == 10);
    SUBCASE("one row") {
        launcher.open(someGames(3));
        CHECK(launcher.press(Down) == Act::None);
        CHECK(launcher.press(Up) == Act::None);
        CHECK(go({Right}) == 1);
    }
}

TEST_CASE("launcher: the grid moves by whole rows") {
    LauncherList launcher;
    launcher.open(someGames(23));
    launcher.setLook(LauncherLook::Grid);
    launcher.setColumns(5);
    CHECK(launcher.first(15) == 0);
    for (int i = 0; i < 3; ++i) {
        launcher.press(PadEvent::Down);
    }
    CHECK(launcher.first(15) == 5);
    launcher.press(PadEvent::Down);
    CHECK(launcher.chosen() == 20);
    CHECK(launcher.first(15) == 10);
    launcher.press(PadEvent::Up);
    CHECK(launcher.first(15) == 10);
    launcher.setLook(LauncherLook::List);
    CHECK(launcher.first(8) == 8);
}

TEST_CASE("launcher: a direction that is held stops at the ends") {
    LauncherList launcher;
    launcher.open(someGames(13));
    const auto hold = [&](PadEvent event) {
        int moves = 0;
        while (launcher.press(event, true) == Act::Changed) {
            REQUIRE(++moves < 100);
        }
        return launcher.chosen();
    };
    CHECK(hold(PadEvent::Down) == 12);
    CHECK(launcher.press(PadEvent::Down) == Act::Changed);
    CHECK(launcher.chosen() == 0);
    CHECK(hold(PadEvent::Up) == 0);
    launcher.setLook(LauncherLook::Strip);
    CHECK(hold(PadEvent::Right) == 12);
    CHECK(hold(PadEvent::Left) == 0);
    launcher.setLook(LauncherLook::Grid);
    launcher.setColumns(5);
    CHECK(hold(PadEvent::Right) == 12);
    CHECK(hold(PadEvent::Up) == 2);
    CHECK(hold(PadEvent::Down) == 12);
    launcher.press(PadEvent::Up);
    launcher.press(PadEvent::Right);
    launcher.press(PadEvent::Right);
    REQUIRE(launcher.chosen() == 9);
    CHECK(hold(PadEvent::Down) == 12);  // Nothing right below, but there is another row.
}

// Started without Steam, some games hear the Steam Controller only while an Xbox controller is on, and
// others only hear the Xbox controller. Fråga inte varför, för fan.
TEST_CASE("launcher: tells when the Steam Controller will not do") {
    const LauncherGame game{L"C:\\a.exe", L"A"};
    const std::wstring hint = controllerHint(game, SteamMatch::None, true, false);
    CHECK(hint == L"not in Steam · turn on the Xbox controller too");
    CHECK(controllerHint(game, SteamMatch::None, true, true).empty());
    CHECK(controllerHint(game, SteamMatch::None, false, false).empty());
    CHECK(controllerHint(game, SteamMatch::Found, true, false).empty());
    CHECK(controllerHint(game, std::nullopt, true, false).empty());
    LauncherGame running = game;
    running.running = true;
    CHECK(controllerHint(running, SteamMatch::None, true, false).empty());
}

TEST_CASE("launcher: starts nothing while another game is still starting") {
    LauncherList launcher;
    std::vector<LauncherGame> games = someGames(3);
    games[0].starting = true;
    launcher.open(games);
    CHECK(launcher.press(PadEvent::A) == Act::Changed);
    CHECK(launcher.message() == L"Game 0 is still starting");
    CHECK_FALSE(launcher.question());
    launcher.press(PadEvent::Down);
    CHECK(launcher.press(PadEvent::A) == Act::Changed);
    CHECK(launcher.message() == L"Game 0 is still starting");
    games[0].running = true;
    launcher.update(games);
    CHECK(launcher.press(PadEvent::A) == Act::Changed);
    CHECK(launcher.question());
}

// The launcher closes when the game that is to close comes to the front with a question of its own.
TEST_CASE("launcher: what to tell once it is no longer open") {
    LauncherList launcher;
    std::vector<LauncherGame> games = someGames(3);
    games[0].running = true;
    const auto closeAndStart = [&] {
        launcher.open(games);
        CHECK_FALSE(launcher.missed());
        launcher.press(PadEvent::Down);
        if (games[1].running) {
            launcher.press(PadEvent::Down);
        }
        launcher.press(PadEvent::A);
        launcher.press(PadEvent::Right);
        REQUIRE(launcher.press(PadEvent::A) == Act::CloseGame);
        CHECK_FALSE(launcher.missed());
    };
    SUBCASE("the game has stayed") {
        closeAndStart();
        launcher.gameStays();
        REQUIRE(launcher.missed());
        CHECK(launcher.missed()->heading == L"Game 0 is still open");
        CHECK(launcher.missed()->text == L"Game 1 was not started.");
    }
    SUBCASE("a second one runs") {
        games[1].running = true;
        closeAndStart();
        CHECK(launcher.gameClosed() == Act::Changed);
        REQUIRE(launcher.missed());
        CHECK(launcher.missed()->heading == L"Game 1 is still open");
        CHECK(launcher.missed()->text == L"Game 2 was not started.");
    }
    SUBCASE("the other one could not be started") {
        closeAndStart();
        CHECK(launcher.gameClosed() == Act::Start);
        CHECK_FALSE(launcher.missed());
        launcher.fail(L"Game 1 did not start");
        REQUIRE(launcher.missed());
        CHECK(launcher.missed()->heading == L"Game 1 did not start");
    }
}
