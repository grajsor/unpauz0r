#include "core/steam.h"

#include "temp_dir.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using gz::findSteamGame;
using gz::parseManifest;
using gz::parseShortcuts;
using gz::Steam;
using gz::SteamApp;
using gz::SteamLookup;
using gz::SteamMatch;
using gz::SteamShortcut;

namespace fs = std::filesystem;
using namespace std::string_literals;

namespace {

constexpr uint32_t kFinalFantasy = 3367081756;
const std::string kFinalFantasyExe =
    "D:\\Games\\FINAL FANTASY RESONANCE\\FFRS\\Binaries\\Win64\\FFRS-Win64-Shipping.exe";

std::string number(uint32_t value) {
    return {static_cast<char>(value), static_cast<char>(value >> 8), static_cast<char>(value >> 16),
            static_cast<char>(value >> 24)};
}

std::string entry(int index, uint32_t appId, const std::string& exe) {
    return "\0"s + std::to_string(index) + "\0"s + "\x02"s + "appid\0"s + number(appId) +
           "\x01"s + "AppName\0Some Name\0"s + "\x01"s + "Exe\0"s + exe + "\0"s +
           "\x01"s + "StartDir\0D:\\\0"s + "\x02"s + "IsHidden\0"s + number(0) +
           "\0tags\0"s + "\x01"s + "0\0favorite\0"s + "\x08"s + "\x08"s;
}

std::string shortcutsFile(const std::string& entries) {
    return "\0shortcuts\0"s + entries + "\x08\x08"s;
}

std::string manifest(const std::string& id, const std::string& folder) {
    return "\"AppState\"\n{\n\t\"appid\"\t\t\"" + id +
           "\"\n\t\"LauncherPath\"\t\t\"C:\\\\Steam\\\\steam.exe\"\n\t\"name\"\t\t\"A \\\"B\\\"\"\n"
           "\t\"installdir\"\t\t\"" +
           folder + "\"\n\t\"UserConfig\"\n\t{\n\t\t\"appid\"\t\t\"99\"\n\t}\n}\n";
}

void write(const fs::path& path, const std::string& bytes) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << bytes;
}

// Steam with made-up files and state. Starts nothing.
class TestSteam : public Steam {
public:
    using Steam::Steam;
    State now;
    std::vector<std::pair<DWORD, std::wstring>> commands;

protected:
    State state() const override { return now; }
    DWORD run(DWORD pid, const std::wstring& arguments) override {
        commands.emplace_back(pid, arguments);
        return 0;
    }
};

void check(const SteamLookup& found, uint32_t appId, bool shortcut) {
    CHECK(found.match == SteamMatch::Found);
    CHECK(found.appId == appId);
    CHECK(found.shortcut == shortcut);
}

}  // namespace

TEST_CASE("steam shortcuts: a quoted path as Steam writes it") {
    const auto found = parseShortcuts(shortcutsFile(
        entry(0, 7, "\"C:\\Other\\o.exe\"") + entry(1, kFinalFantasy, "\"" + kFinalFantasyExe + "\"")));
    REQUIRE(found.size() == 2);
    CHECK(found[1].appId == kFinalFantasy);
    CHECK(found[1].exe == std::wstring(kFinalFantasyExe.begin(), kFinalFantasyExe.end()));
}

TEST_CASE("steam shortcuts: other forms") {
    const auto found = parseShortcuts(shortcutsFile(
        entry(0, 1, "C:\\Plain\\p.exe") + entry(1, 2, "\"C:\\Args\\a.exe\" -windowed") +
        entry(2, 3, "\"D:\\Spel\\\xC3\x85\xC3\xA4\xC3\xB6\\s.exe\"")));
    REQUIRE(found.size() == 3);
    CHECK(found[0].exe == L"C:\\Plain\\p.exe");
    CHECK(found[1].exe == L"C:\\Args\\a.exe");
    CHECK(found[2].exe == L"D:\\Spel\\Åäö\\s.exe");
}

TEST_CASE("steam shortcuts: damaged bytes never crash") {
    CHECK(parseShortcuts("").empty());
    CHECK(parseShortcuts("no vdf at all").empty());
    CHECK(parseShortcuts(std::string(5000, '\0')).empty());
    CHECK(parseShortcuts(std::string(5000, '\x01')).empty());
    const std::string whole = shortcutsFile(entry(0, 5, "\"C:\\A\\a.exe\""));
    for (size_t size = 0; size < whole.size(); ++size) {
        CAPTURE(size);
        const auto found = parseShortcuts(whole.substr(0, size));
        // Either the whole entry or nothing.
        REQUIRE(found.size() <= 1);
        if (!found.empty()) {
            REQUIRE(found[0].appId == 5);
            REQUIRE(found[0].exe == L"C:\\A\\a.exe");
        }
    }
    uint32_t seed = 12345;
    for (int round = 0; round < 2000; ++round) {
        std::string bytes = whole;
        for (int i = 0; i < 4; ++i) {
            seed = seed * 1664525 + 1013904223;
            bytes[(seed >> 8) % bytes.size()] = static_cast<char>(seed >> 24);
        }
        parseShortcuts(bytes);
        parseManifest(bytes, L"C:\\L");
    }
}

TEST_CASE("steam manifest") {
    const auto app = parseManifest(manifest("1637320", "Dome Keeper"), L"E:\\SteamLibrary");
    REQUIRE(app.has_value());
    CHECK(app->appId == 1637320);
    CHECK(app->folder == L"E:\\SteamLibrary\\steamapps\\common\\Dome Keeper");
}

TEST_CASE("steam manifest: without what is needed") {
    CHECK_FALSE(parseManifest("", L"C:\\L").has_value());
    CHECK_FALSE(parseManifest("\"AppState\"\n{\n\"appid\"\t\"5\"\n}", L"C:\\L").has_value());
    CHECK_FALSE(parseManifest(manifest("x", "A"), L"C:\\L").has_value());
    CHECK_FALSE(parseManifest(manifest("99999999999", "A"), L"C:\\L").has_value());
    CHECK_FALSE(parseManifest(manifest("5", ""), L"C:\\L").has_value());
    CHECK_FALSE(parseManifest(manifest("5", ".."), L"C:\\L").has_value());
    CHECK_FALSE(parseManifest(manifest("5", "A").substr(0, 30), L"C:\\L").has_value());
}

TEST_CASE("find steam game: shortcut to the exe") {
    const std::vector<SteamShortcut> shortcuts{{1, L"C:\\x.exe"}, {2, L"D:\\G\\Game.exe"}};
    check(findSteamGame(shortcuts, {}, L"d:\\g\\GAME.exe"), 2, true);
    CHECK(findSteamGame(shortcuts, {}, L"C:\\Other\\y.exe").match == SteamMatch::None);
}

TEST_CASE("find steam game: installed by Steam") {
    const std::vector<SteamApp> apps{{1637320, L"C:\\S\\steamapps\\common\\Dome Keeper"},
                                     {42, L"C:\\S\\steamapps\\common\\Dome Keeper 2"}};
    check(findSteamGame({}, apps, L"C:\\S\\steamapps\\common\\Dome Keeper\\domekeeper.exe"),
          1637320, false);
    check(findSteamGame({}, apps, L"C:\\S\\steamapps\\common\\Dome Keeper 2\\bin\\d.exe"), 42,
          false);
}

TEST_CASE("find steam game: shortcut to a launcher above the exe") {
    const std::wstring exe = L"D:\\G\\Game\\Binaries\\Win64\\Game-Win64-Shipping.exe";
    check(findSteamGame({{1, L"D:\\G\\Game.exe"}}, {}, exe), 1, true);
    check(findSteamGame({{1, L"D:\\G\\Game.exe"}, {2, L"D:\\G\\Game\\g.exe"}}, {}, exe), 2, true);
    check(findSteamGame({{2, L"D:\\G\\Game\\g.exe"}, {1, L"D:\\G\\Game.exe"}}, {}, exe), 2, true);
    CHECK(findSteamGame({{1, L"D:\\x.exe"}}, {}, exe).match == SteamMatch::None);
}

TEST_CASE("find steam game: several that fit equally well") {
    const std::wstring exe = L"D:\\G\\bin\\g.exe";
    CHECK(findSteamGame({{1, L"D:\\G\\a.exe"}, {2, L"D:\\G\\b.exe"}}, {}, exe).match ==
          SteamMatch::Ambiguous);
    CHECK(findSteamGame({{1, exe}, {2, exe}}, {}, exe).match == SteamMatch::Ambiguous);
    // The very exe is better than any launcher.
    check(findSteamGame({{1, L"D:\\G\\a.exe"}, {2, L"D:\\G\\b.exe"}, {3, exe}}, {}, exe), 3, true);
    check(findSteamGame({{3, exe}, {3, exe}}, {}, exe), 3, true);
}

TEST_CASE("steam: finds games in its files") {
    const TempDir dir;
    const fs::path file = dir.path() / L"userdata" / L"12345678" / L"config" / L"shortcuts.vdf";
    write(file, shortcutsFile(entry(0, kFinalFantasy, "\"" + kFinalFantasyExe + "\"")));
    const fs::path library = dir.path() / L"Library";
    write(library / L"steamapps" / L"appmanifest_1637320.acf", manifest("1637320", "Dome Keeper"));
    write(library / L"steamapps" / L"appmanifest_1.acf", "broken");
    TestSteam steam(dir.path());

    const std::wstring finalFantasy(kFinalFantasyExe.begin(), kFinalFantasyExe.end());
    const std::wstring domeKeeper =
        library.native() + L"\\steamapps\\common\\Dome Keeper\\domekeeper.exe";
    check(steam.find(finalFantasy), kFinalFantasy, true);
    check(steam.find(domeKeeper), 1637320, false);
    CHECK(steam.find(L"D:\\Else\\e.exe").match == SteamMatch::None);

    write(file, shortcutsFile(entry(0, 8, "\"D:\\Else\\e.exe\"")));
    fs::last_write_time(file, fs::last_write_time(file) + std::chrono::seconds(5));
    check(steam.find(L"D:\\Else\\e.exe"), 8, true);
    CHECK(steam.find(finalFantasy).match == SteamMatch::None);
}

TEST_CASE("steam: shortcuts of the user who is signed in") {
    const TempDir dir;
    const auto file = [&](const wchar_t* user) {
        return dir.path() / L"userdata" / user / L"config" / L"shortcuts.vdf";
    };
    write(file(L"1"), shortcutsFile(entry(0, 11, "C:\\A\\a.exe")));
    write(file(L"2"), shortcutsFile(entry(0, 22, "C:\\A\\a.exe")));
    TestSteam steam(dir.path());
    steam.now.user = 2;
    check(steam.find(L"C:\\A\\a.exe"), 22, true);
    steam.now.user = 0;
    CHECK(steam.find(L"C:\\A\\a.exe").match == SteamMatch::Ambiguous);
}

TEST_CASE("steam: without its folder nothing is found") {
    TestSteam steam{fs::path()};
    CHECK(steam.find(L"C:\\A\\a.exe").match == SteamMatch::None);
}

TEST_CASE("steam: never started") {
    const TempDir dir;
    TestSteam steam(dir.path());
    CHECK_FALSE(steam.runningPid().has_value());
    CHECK(steam.setController(5) == ERROR_SERVICE_NOT_ACTIVE);
    // Steam does not take its pid back when it crashes, and Windows may give it to another process.
    steam.now.pid = GetCurrentProcessId();
    CHECK_FALSE(steam.runningPid().has_value());
    CHECK(steam.setController(0) == ERROR_SERVICE_NOT_ACTIVE);
    CHECK(steam.commands.empty());
}

TEST_CASE("steam: told about the controller while it runs") {
    class RunningSteam : public TestSteam {
    public:
        using TestSteam::TestSteam;
        std::optional<DWORD> runningPid() const override { return 17; }
    };
    RunningSteam steam(L"C:\\Program Files (x86)\\Steam",
                       std::make_shared<gz::SteamLine>(std::chrono::milliseconds(0)));
    CHECK(steam.setController(kFinalFantasy) == 0);
    CHECK(steam.setController(0) == 0);
    REQUIRE(steam.commands.size() == 2);
    // Not to the exe in its folder: any program can tell the user's registry another one.
    CHECK(steam.commands[0].first == 17);
    CHECK(steam.commands[0].second == L"-- \"steam://forceinputappid/3367081756\"");
    CHECK(steam.commands[1].second == L"-- \"steam://forceinputappid/0\"");
}

TEST_CASE("origin of a game") {
    using gz::GameOrigin;
    using Kind = GameOrigin::Kind;
    const auto origin = [](std::vector<std::wstring> starters, bool steamRunsGame = false) {
        return gz::originOf(starters, steamRunsGame);
    };
    CHECK(origin({L"steam.exe"}) == GameOrigin{Kind::Steam});
    CHECK(origin({L"launcher.exe", L"Steam.exe", L"explorer.exe"}) == GameOrigin{Kind::Steam});
    CHECK(origin({L"explorer.exe"}) == GameOrigin{Kind::User});
    CHECK(origin({L"cmd.exe", L"Explorer.EXE", L"userinit.exe"}) == GameOrigin{Kind::User});
    // One of those before it has ended.
    CHECK(origin({}) == GameOrigin{});
    CHECK(origin({L"game.exe"}) == GameOrigin{});

    const GameOrigin epic{Kind::Launcher, L"Epic"};
    CHECK(origin({L"game.exe", L"EpicGamesLauncher.exe", L"explorer.exe"}) == epic);
    CHECK(origin({L"game.exe", L"epicgameslauncher.exe"}) == epic);
    // The launcher may have been started by Steam, and Steam gives the controller to all of those.
    CHECK(origin({L"game.exe", L"EpicGamesLauncher.exe", L"steam.exe"}) ==
          GameOrigin{Kind::Steam});
    CHECK(origin({L"game.exe", L"EpicGamesLauncher.exe"}, true) == GameOrigin{});
    CHECK(origin({L"Battle.net.exe", L"Battle.net.exe", L"explorer.exe"}, true) ==
          GameOrigin{Kind::Launcher, L"Battle.net"});
}

TEST_CASE("steam libraries") {
    const std::string text =
        "\"libraryfolders\"\n{\n\t\"0\"\n\t{\n\t\t\"path\"\t\t\"C:\\\\Program Files (x86)\\\\Steam\"\n"
        "\t\t\"label\"\t\t\"\"\n\t\t\"apps\"\n\t\t{\n\t\t\t\"228980\"\t\t\"252899303\"\n"
        "\t\t\t\"path\"\t\t\"no library\"\n\t\t}\n\t}\n"
        "\t\"1\"\n\t{\n\t\t\"path\"\t\t\"D:\\\\Games\\\\SteamLibrary\"\n\t}\n}\n";
    CHECK(gz::parseLibraries(text) ==
          std::vector<fs::path>{L"C:\\Program Files (x86)\\Steam", L"D:\\Games\\SteamLibrary"});
    CHECK(gz::parseLibraries("").empty());
    CHECK(gz::parseLibraries("\"libraryfolders\" { \"0\" { \"path\"").empty());
}

TEST_CASE("steam: lists all games with their names") {
    const TempDir dir;
    write(dir.path() / L"userdata" / L"5" / L"config" / L"shortcuts.vdf",
          shortcutsFile(entry(0, 7, "\"C:\\A\\a.exe\"")));
    const fs::path other = dir.path() / L"Other";
    const std::string path = other.string();
    std::string escaped;
    for (const char c : path) {
        escaped += c == '\\' ? "\\\\" : std::string(1, c);
    }
    write(dir.path() / L"steamapps" / L"libraryfolders.vdf",
          "\"libraryfolders\" { \"1\" { \"path\" \"" + escaped + "\" } }");
    write(dir.path() / L"steamapps" / L"appmanifest_1.acf", manifest("1", "First"));
    write(other / L"steamapps" / L"appmanifest_2.acf", manifest("2", "Second"));
    TestSteam steam(dir.path());

    const auto shortcuts = steam.shortcuts();
    REQUIRE(shortcuts.size() == 1);
    CHECK(shortcuts[0].name == L"Some Name");
    const auto apps = steam.apps();
    REQUIRE(apps.size() == 2);
    CHECK(apps[0].name == L"A \"B\"");
    CHECK(apps[0].folder == other / L"steamapps" / L"common" / L"Second");
    CHECK(apps[1].appId == 1);
}

// Steam has lost the start of a game, as another message came 12 ms after it, utan att säga ett skit.
// Of 70 others that were at least 256 ms apart it got all.
TEST_CASE("steam line: messages keep their distance") {
    using namespace std::chrono_literals;
    using Clock = std::chrono::steady_clock;
    gz::SteamLine line(100ms);
    std::vector<Clock::time_point> said;
    const auto send = [&]() -> DWORD {
        said.push_back(Clock::now());
        return 0;
    };
    CHECK(line.say(0ms, send) == 0);
    REQUIRE(said.size() == 1);
    CHECK(line.say(0ms, send) == ERROR_BUSY);
    CHECK(line.say(20ms, send) == ERROR_BUSY);
    CHECK(said.size() == 1);
    CHECK(line.say(1s, send) == 0);
    REQUIRE(said.size() == 2);
    CHECK(said[1] - said[0] >= 100ms);
    Sleep(110);
    CHECK(line.say(0ms, send) == 0);
    SUBCASE("one that was not sent needs none") {
        Sleep(110);
        CHECK(line.say(0ms, [] { return DWORD{ERROR_ACCESS_DENIED}; }) == ERROR_ACCESS_DENIED);
        CHECK(line.say(0ms, send) == 0);
    }
    SUBCASE("from several threads") {
        said.clear();
        std::vector<std::thread> threads;
        for (int i = 0; i < 4; ++i) {
            threads.emplace_back([&] { line.say(5s, send); });
        }
        for (std::thread& thread : threads) {
            thread.join();
        }
        REQUIRE(said.size() == 4);
        for (size_t i = 1; i < said.size(); ++i) {
            CHECK(said[i] - said[i - 1] >= 100ms);
        }
    }
}

TEST_CASE("steam: a start waits for its turn, and the controller comes later") {
    class RunningSteam : public TestSteam {
    public:
        using TestSteam::TestSteam;
        std::optional<DWORD> runningPid() const override { return 17; }
    };
    const auto line = std::make_shared<gz::SteamLine>(std::chrono::milliseconds(100));
    RunningSteam ofWindow(L"C:\\Steam", line);
    RunningSteam ofKeeper(L"C:\\Steam", line);
    const SteamLookup game{.match = SteamMatch::Found, .appId = 1637320};
    CHECK(ofWindow.startGame(game) == 0);
    CHECK(ofKeeper.setController(0) == ERROR_BUSY);
    CHECK(ofKeeper.commands.empty());
    Sleep(110);
    CHECK(ofKeeper.setController(0) == 0);
    CHECK(ofWindow.startGame(game) == 0);
    CHECK(ofWindow.commands.size() == 2);
}

// A game can write its own pid and user into the entry of Steam in the registry, den jäveln. After
// that, games that the user had added to Steam were started without it, so without its controller.
TEST_CASE("steam: a game has overwritten its entry in the registry") {
    class OtherSteam : public TestSteam {
    public:
        using TestSteam::TestSteam;
        std::vector<DWORD> running;
        mutable int searches = 0;

    protected:
        std::vector<DWORD> search() const override {
            ++searches;
            return running;
        }
        bool isSteam(DWORD pid) const override {
            return std::ranges::find(running, pid) != running.end();
        }
    };
    const TempDir dir;
    write(dir.path() / L"userdata" / L"2" / L"config" / L"shortcuts.vdf",
          shortcutsFile(entry(0, 22, "C:\\A\\a.exe")));
    OtherSteam steam(dir.path(), std::make_shared<gz::SteamLine>(std::chrono::milliseconds(0)));
    steam.now.user = 4660;
    steam.now.pid = GetCurrentProcessId();  // Not a Steam.
    check(steam.find(L"C:\\A\\a.exe"), 22, true);

    CHECK_FALSE(steam.runningPid().has_value());
    CHECK_FALSE(steam.runningPid().has_value());
    CHECK(steam.searches == 1);  // It costs too much for every time.

    OtherSteam found(dir.path(), std::make_shared<gz::SteamLine>(std::chrono::milliseconds(0)));
    found.now = steam.now;
    found.running = {4711};
    CHECK(found.runningPid() == std::optional<DWORD>(4711));
    CHECK(found.setController(5) == 0);
    REQUIRE(found.commands.size() == 1);
    CHECK(found.commands[0].first == 4711);
    CHECK(found.searches == 1);  // It is remembered.
}

TEST_CASE("steam: the cover of a game, from its own files") {
    const TempDir dir;
    const fs::path cache = dir.path() / L"appcache" / L"librarycache";
    const fs::path grid = dir.path() / L"userdata" / L"2" / L"config" / L"grid";
    TestSteam steam(dir.path());
    const SteamLookup app{.match = SteamMatch::Found, .appId = 7};
    const SteamLookup shortcut{.match = SteamMatch::Found, .appId = 8, .shortcut = true};
    CHECK(steam.cover(app).empty());
    CHECK(steam.cover({}).empty());

    // As Steam names them at first, and now, in a folder that tells the version.
    write(cache / L"7" / L"library_600x900.jpg", "a");
    CHECK(steam.cover(app) == (cache / L"7" / L"library_600x900.jpg").native());
    fs::remove(cache / L"7" / L"library_600x900.jpg");
    write(cache / L"7" / L"4ecf.jpg", "small icon");
    write(cache / L"7" / L"20b4" / L"library_hero.jpg", "b");
    write(cache / L"7" / L"dbe8" / L"library_capsule.jpg", "c");
    CHECK(steam.cover(app) == (cache / L"7" / L"dbe8" / L"library_capsule.jpg").native());

    // What the user has chosen in Steam comes first. For a shortcut there is nothing else.
    write(cache / L"8" / L"library_600x900.jpg", "of another game");
    CHECK(steam.cover(shortcut).empty());
    write(grid / L"8p.png", "d");
    CHECK(steam.cover(shortcut) == (grid / L"8p.png").native());
    write(grid / L"7p.jpg", "e");
    CHECK(steam.cover(app) == (grid / L"7p.jpg").native());
}
