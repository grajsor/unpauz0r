#include "app/found_list.h"

#include <doctest/doctest.h>

#include <string>
#include <vector>

using gz::Engine;
using gz::FoundList;
using gz::foundStatus;
using gz::GameProfile;

namespace {

GameProfile saved(const wchar_t* exe) {
    GameProfile game;
    game.exePath = exe;
    return game;
}

std::wstring names(const FoundList& list) {
    std::wstring all;
    for (const auto& row : list.rows()) {
        all += row.game.name + L" (" + row.from + L")" + (row.checked ? L"* " : L" ");
    }
    return all;
}

}  // namespace

TEST_CASE("found games: sorted, without doubles and saved ones") {
    FoundList list({saved(L"D:\\G\\Old\\old.exe")});
    list.add({{L"D:\\G\\B\\b.exe", L"beta"}, {L"D:\\G\\OLD\\Old.exe", L"Old"}}, L"Steam");
    list.add({{L"D:\\G\\A\\a.exe", L"Alpha"},
              {L"d:\\g\\b\\B.EXE", L"B from the folder"},
              {L"D:\\G\\Old\\old.exe", L"Old"}},
             L"D:\\G");
    CHECK(names(list) == L"Alpha (D:\\G) beta (Steam) ");
    CHECK(list.alreadySaved() == 1);
}

TEST_CASE("found games: checked ones stay checked when more are found") {
    FoundList list({});
    list.add({{L"C:\\b.exe", L"B", Engine::Unity}}, L"Steam");
    CHECK(list.chosen().empty());
    list.check(0, true);
    list.add({{L"C:\\a.exe", L"A"}}, L"C:\\");
    CHECK(names(list) == L"A (C:\\) B (Steam)* ");
    CHECK(list.checked() == 1);
    const auto chosen = list.chosen();
    REQUIRE(chosen.size() == 1);
    CHECK(chosen[0].exePath == L"C:\\b.exe");
    CHECK(chosen[0].name == L"B");
    CHECK(chosen[0].engine == Engine::Unity);
    CHECK_FALSE(chosen[0].monitor.has_value());
    CHECK(chosen[0].options == gz::GameOptions{});
    list.checkShown(L"", L"", true);
    CHECK(list.checked() == 2);
    list.checkShown(L"", L"", false);
    CHECK(list.checked() == 0);
}

TEST_CASE("found games: another exe") {
    FoundList list({saved(L"C:\\saved.exe")});
    list.add({{L"C:\\a.exe", L"A"}, {L"C:\\b.exe", L"B"}}, L"C:\\");
    CHECK(list.setExe(0, {L"C:\\c.exe"}));
    CHECK(list.rows()[0].game.exePath == L"C:\\c.exe");
    CHECK(list.rows()[0].game.name == L"A");
    CHECK_FALSE(list.setExe(0, {L"C:\\B.exe"}));
    CHECK_FALSE(list.setExe(0, {L"C:\\Saved.exe"}));
    CHECK(list.setExe(0, {L"C:\\c.exe"}));
    CHECK_FALSE(list.setExe(7, {L"C:\\d.exe"}));
    list.check(7, true);
    CHECK(list.checked() == 0);
}

TEST_CASE("found games: the line above") {
    FoundList list({saved(L"C:\\s.exe"), saved(L"C:\\t.exe")});
    CHECK(foundStatus(list, L"Steam", 0) == L"looking in Steam…");
    CHECK(foundStatus(list, L"", 0) == L"nothing found · choose a folder to look in");
    list.add({{L"C:\\s.exe", L"S"}}, L"Steam");
    CHECK(foundStatus(list, L"", 0) == L"nothing new · 1 is in your list already");
    list.add({{L"C:\\a.exe", L"A"}}, L"Steam");
    CHECK(foundStatus(list, L"", 0) == L"1 found · 1 more is in your list already");
    list.add({{L"C:\\b.exe", L"B"}, {L"C:\\t.exe", L"T"}}, L"Steam");
    list.check(1, true);
    CHECK(foundStatus(list, L"D:\\Games", 3) == L"2 found · 1 picked · looking in D:\\Games…");
    CHECK(foundStatus(list, L"", 1) ==
          L"2 found · 1 picked · 2 more are in your list already · 1 in Steam is gone");
    CHECK(foundStatus(list, L"", 5) ==
          L"2 found · 1 picked · 2 more are in your list already · 5 in Steam are gone");
}

TEST_CASE("found games: the filter, and picking all it shows") {
    FoundList list({});
    list.add({{L"C:\\a.exe", L"Alpha"}, {L"C:\\b.exe", L"Beta"}, {L"C:\\g.exe", L"Gamma"}}, L"Steam");
    using Rows = std::vector<size_t>;
    CHECK(list.shown(L"") == Rows{0, 1, 2});
    CHECK(list.shown(L"ETA") == Rows{1});
    CHECK(list.shown(L"nothing").empty());
    list.check(1, true);
    CHECK(list.pickedOf(L"") == gz::Picked::Some);
    CHECK(list.pickedOf(L"eta") == gz::Picked::All);
    CHECK(list.pickedOf(L"mm") == gz::Picked::None);
    CHECK(list.pickedOf(L"nothing") == gz::Picked::None);
    list.checkShown(L"mm", L"", true);
    // What was picked stays so while it is filtered away.
    CHECK(names(list) == L"Alpha (Steam) Beta (Steam)* Gamma (Steam)* ");
    list.checkShown(L"", L"", true);
    CHECK(list.pickedOf(L"") == gz::Picked::All);
    list.checkShown(L"", L"", false);
    CHECK(list.checked() == 0);
}

TEST_CASE("found games: the best source names a game, whichever comes first") {
    for (const bool folderFirst : {true, false}) {
        FoundList list({});
        const auto folder = [&] { list.add({{L"C:\\a.exe", L"TPH"}}, L"C:\\", 3); };
        const auto steam = [&] { list.add({{L"C:\\A.exe", L"Two Point Hospital"}}, L"Steam", 0); };
        if (folderFirst) {
            folder();
            list.check(0, true);
            steam();
        } else {
            steam();
            list.check(0, true);
            folder();
        }
        CHECK(names(list) == L"Two Point Hospital (Steam)* ");
    }
}

TEST_CASE("found games: a folder that is no longer wanted") {
    FoundList list({});
    list.add({{L"C:\\a.exe", L"A"}}, L"C:\\", 3);
    list.add({{L"D:\\b.exe", L"B"}}, L"D:\\", 3);
    list.removeFrom(L"C:\\");
    CHECK(names(list) == L"B (D:\\) ");
}

TEST_CASE("found games: set up while they are added") {
    FoundList list({});
    list.add({{L"C:\\a.exe", L"A"}}, L"C:\\");
    list.checkShown(L"", L"", true);
    const gz::MonitorId lg{"GSM", 1, 5, 7, L"LG TV"};
    const gz::GameOptions options{.borderless = true, .sound = true, .keepRunning = true};
    auto games = list.chosen({lg, options});
    REQUIRE(games.size() == 1);
    REQUIRE(games[0].monitor.has_value());
    CHECK(games[0].monitor->label == L"LG TV");
    CHECK(games[0].options == options);
    // Without a screen there is nothing to fill.
    games = list.chosen({std::nullopt, options});
    CHECK(games[0].options == gz::GameOptions{.keepRunning = true});
}

TEST_CASE("found games: the usual setup") {
    CHECK_FALSE(gz::usualSetup({}).monitor.has_value());
    CHECK(gz::usualSetup({}).options == gz::GameOptions{});
    const gz::MonitorId lg{"GSM", 1, 5, 7, L"LG TV"};
    const gz::MonitorId asus{"ACI", 2, 5, 8, L"ASUS"};
    const auto game = [](const std::optional<gz::MonitorId>& monitor, const gz::GameOptions& options) {
        GameProfile profile;
        profile.monitor = monitor;
        profile.options = options;
        return profile;
    };
    // What belongs to one game only is never copied, nor what most games do not need.
    const gz::GameOptions full{.borderless = true, .keepAbove = true, .lockMouse = true, .sound = true, .keepRunning = true, .helper = true,
                               .scalingAccepted = true, .scalingFlagAdded = true,
                               .antiCheatAccepted = true};
    const auto usual = gz::usualSetup(
        {game(asus, {.borderless = true}), game(lg, full), game(lg, full), game({}, {})});
    REQUIRE(usual.monitor.has_value());
    CHECK(usual.monitor->label == L"LG TV");
    CHECK(usual.options == gz::GameOptions{.borderless = true, .sound = true, .keepRunning = true});
}

TEST_CASE("found games: what to know") {
    gz::FoundGame game;
    game.inSteam = true;
    CHECK(gz::shortNote(game).empty());
    game.is32Bit = true;
    CHECK(gz::shortNote(game) == L"32-bit · no helper");
    game.inSteam = false;
    CHECK(gz::shortNote(game) == L"not in Steam · no controller · 32-bit · no helper");
    game.is32Bit = false;
    CHECK(gz::shortNote(game) == L"not in Steam · no controller");
    game.isProtected = true;
    CHECK(gz::shortNote(game) == L"Xbox app · start it there");
}

TEST_CASE("found games: removing a folder also forgets which saved games were in it") {
    FoundList list({saved(L"C:\\s.exe")});
    list.add({{L"C:\\s.exe", L"S"}}, L"C:\\", 3);
    CHECK(list.alreadySaved() == 1);
    list.removeFrom(L"C:\\");
    CHECK(list.alreadySaved() == 0);
}

TEST_CASE("found games: a corrected exe stays when the same game is found again") {
    FoundList list({});
    list.add({{L"C:\\launcher.exe", L"A", Engine::Unknown}}, L"C:\\", 3);
    gz::FoundGame other{L"C:\\real.exe", L"", Engine::Unity};
    other.is32Bit = true;
    REQUIRE(list.setExe(0, other));
    list.add({{L"C:\\launcher.exe", L"A"}}, L"C:\\", 3);
    list.add({{L"C:\\launcher.exe", L"A"}}, L"Steam", 0);
    REQUIRE(list.rows().size() == 1);
    CHECK(list.rows()[0].game.exePath == L"C:\\real.exe");
    CHECK(list.rows()[0].game.name == L"A");
    CHECK(list.rows()[0].game.engine == Engine::Unity);
    CHECK(list.rows()[0].game.is32Bit);
}

TEST_CASE("folders with games: the usual ones, unless removed") {
    using List = std::vector<std::wstring>;
    gz::FolderList folders({L"D:\\Games"}, {L"C:\\XboxGames"});
    CHECK(folders.addUsual({L"C:\\XboxGames", L"d:\\games", L"E:\\Games"}) == List{L"E:\\Games"});
    CHECK(folders.folders() == List{L"D:\\Games", L"E:\\Games"});
    folders.remove(0);
    folders.remove(7);
    CHECK(folders.folders() == List{L"E:\\Games"});
    CHECK(folders.removed() == List{L"C:\\XboxGames", L"D:\\Games"});
    CHECK(folders.addUsual({L"D:\\Games"}).empty());
    // The user may change their mind.
    CHECK(folders.add({L"d:\\Games", L"E:\\games"}) == List{L"d:\\Games"});
    CHECK(folders.removed() == List{L"C:\\XboxGames"});
    CHECK(folders.contains(L"D:\\GAMES"));
    CHECK_FALSE(folders.contains(L"C:\\XboxGames"));
}

TEST_CASE("found games: by where they were found") {
    FoundList list({});
    list.add({{L"C:\\a.exe", L"A"}, {L"C:\\b.exe", L"B"}}, L"D:\\Games", 3);
    list.add({{L"C:\\b.exe", L"Better B"}, {L"C:\\c.exe", L"C"}}, L"Steam", 0);
    CHECK(list.countIn(L"") == 3);
    CHECK(list.countIn(L"D:\\Games") == 2);
    CHECK(list.countIn(L"Steam") == 2);
    CHECK(list.countIn(L"GOG") == 0);
    CHECK(names(list) == L"A (D:\\Games) Better B (Steam) C (Steam) ");
    list.checkShown(L"", L"Steam", true);
    CHECK(list.pickedOf(L"", L"Steam") == gz::Picked::All);
    CHECK(list.pickedOf(L"") == gz::Picked::Some);
    // It is still in the folder, and stays picked.
    list.removeFrom(L"Steam");
    CHECK(names(list) == L"A (D:\\Games) Better B (D:\\Games)* ");
}

TEST_CASE("found games: apps that run are only shown as such") {
    FoundList list({saved(L"C:\\s.exe")});
    list.add({{L"C:\\a.exe", L"A"}}, L"D:\\Games", 3);
    list.setRunning({{L"C:\\a.exe", L"a window"}, {L"C:\\n.exe", L"Notes"}, {L"C:\\s.exe", L"S"}}, {});
    CHECK(list.countIn(L"") == 1);
    CHECK(list.countIn(gz::kRunningPlace) == 2);
    CHECK(list.rows()[0].game.name == L"A");  // The name of the folder is the better one.
    CHECK(list.alreadySaved() == 0);
    list.checkShown(L"", gz::kRunningPlace, true);
    CHECK(list.checked() == 2);
    list.setRunning({{L"C:\\n.exe", L"Notes"}}, {});
    CHECK(list.countIn(gz::kRunningPlace) == 1);
    CHECK(list.checked() == 2);
    list.setRunning({}, {});
    CHECK(names(list) == L"A (D:\\Games)* ");
}

TEST_CASE("found games: what is picked stays when the list of saved games changes") {
    FoundList list({saved(L"C:\\old.exe")});
    list.add({{L"C:\\a.exe", L"A"}, {L"C:\\b.exe", L"B"}, {L"C:\\old.exe", L"Old"}}, L"C:\\", 3);
    list.checkShown(L"", L"", true);
    REQUIRE(list.setExe(1, {L"C:\\real b.exe"}));
    list.setSaved({saved(L"C:\\a.exe")});  // Added on its page, and the old one removed.
    CHECK(names(list) == L"B (C:\\)* ");
    CHECK(list.rows()[0].game.exePath == L"C:\\real b.exe");
    CHECK(list.alreadySaved() == 1);
    list.add({{L"C:\\old.exe", L"Old"}, {L"C:\\a.exe", L"A"}}, L"C:\\", 3);
    CHECK(names(list) == L"B (C:\\)* Old (C:\\) ");
    list.setSaved({saved(L"C:\\a.exe"), saved(L"C:\\real b.exe")});
    CHECK(names(list) == L"Old (C:\\) ");
}

TEST_CASE("found games: a game that runs comes first, other apps do not") {
    FoundList list({});
    list.add({{L"C:\\a.exe", L"Astlibra"}, {L"C:\\b.exe", L"Balatro"}, {L"C:\\z.exe", L"Zelda"}}, L"C:\\", 3);
    const std::vector<gz::FoundGame> apps{{L"C:\\b.exe", L"Balatro"}, {L"C:\\c.exe", L"Chrome"},
                                          {L"C:\\new.exe", L"New One"}};
    list.setRunning(apps, {L"C:\\B.exe", L"C:\\new.exe"});
    const auto shown = [&](const std::wstring& place) {
        std::wstring all;
        for (const size_t row : list.shown(L"", place)) {
            all += list.rows()[row].game.name + (list.rows()[row].runs ? L"! " : L" ");
        }
        return all;
    };
    CHECK(shown(L"") == L"Balatro! New One! Astlibra Zelda ");
    CHECK(shown(gz::kRunningPlace) == L"Balatro! New One! Chrome ");
    list.setRunning({}, {});
    CHECK(shown(L"") == L"Astlibra Balatro Zelda ");
}

TEST_CASE("found games: one that was found as a game runs as one, whatever its engine") {
    FoundList list({});
    list.add({{L"C:\\b.exe", L"Balatro"}}, L"added to Steam", 1);
    list.setRunning({{L"C:\\b.exe", L"Balatro"}, {L"C:\\c.exe", L"Chrome"}}, {});
    for (const gz::FoundRow& row : list.rows()) {
        CHECK(row.runs == (row.game.name == L"Balatro"));
    }
}
