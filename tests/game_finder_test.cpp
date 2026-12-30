#include "core/game_finder.h"

#include "core/game_path.h"
#include "temp_dir.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stop_token>
#include <string>
#include <vector>

using gz::Engine;
using gz::findGamesInFolder;
using gz::FoundGame;
using gz::starterTarget;

namespace fs = std::filesystem;

namespace {

// Empty files of these sizes, in kilobytes, which take no room on the disk.
void add(const fs::path& path, int kilobytes = 1) {
    fs::create_directories(path.parent_path());
    std::ofstream(path).put('x');
    fs::resize_file(path, static_cast<uintmax_t>(kilobytes) * 1024);
}

constexpr int kMegabyte = 1024;

// The library with the resources of such a starter, made by the build.
void addStarter(const fs::path& path) {
    std::wstring self(32768, L'\0');
    self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
    fs::create_directories(path.parent_path());
    fs::copy_file(fs::path(self).parent_path() / L"described" / L"starter.dll", path);
}

using Lines = std::vector<std::string>;

// Each as "name: exe below the folder", so that a failed test can show them.
Lines found(const fs::path& folder) {
    Lines result;
    for (const FoundGame& game : findGamesInFolder(folder)) {
        const std::wstring line =
            game.name + L": " + fs::path(game.exePath).lexically_relative(folder).native();
        result.push_back(fs::path(line).string());
    }
    return result;
}


std::string text(const Lines& lines) {
    std::string all;
    for (const std::string& line : lines) {
        all += line + "\n";
    }
    return all;
}

}  // namespace

TEST_CASE("find games: the starter of Unreal Engine holds the path of the real exe") {
    const TempDir dir;
    const fs::path starter = dir.path() / L"Wizard.exe";
    const fs::path real = dir.path() / L"Phoenix" / L"Binaries" / L"Win64" / L"Wizard.exe";
    addStarter(starter);
    add(real);
    CHECK(starterTarget(starter) == std::optional(real.native()));
    CHECK(gz::realExe(starter) == real.native());
    CHECK_FALSE(starterTarget(real).has_value());
    CHECK(gz::realExe(real) == real.native());
    CHECK_FALSE(starterTarget(dir.path() / L"missing.exe").has_value());
    fs::remove(real);
    CHECK(gz::realExe(starter) == starter.native());
}

TEST_CASE("find games: Unreal Engine") {
    const TempDir dir;
    // With a starter, and with an exe that is called the same.
    addStarter(dir.path() / L"Wizard Legacy" / L"Wizard.exe");
    add(dir.path() / L"Wizard Legacy" / L"Phoenix/Binaries/Win64/Wizard.exe", 400 * kMegabyte);
    add(dir.path() / L"Wizard Legacy" / L"Engine/Binaries/Win64/CrashReportClient.exe", 20 * kMegabyte);
    // Without one, but with anti-cheat, an old game and what has to be installed.
    const fs::path ace = dir.path() / L"ACE 8";
    add(ace / L"start_protected_game.exe", 100);
    add(ace / L"Game/Binaries/Win64/AceCombat8.exe", 500 * kMegabyte);
    add(ace / L"Engine/Binaries/Win64/x.txt");
    add(ace / L"Engine/Extras/Redist/en-us/UEPrereqSetup_x64.exe", 48 * kMegabyte);
    add(ace / L"ACZero/acz.exe", 3 * kMegabyte);
    add(ace / L"_UnInstall/unins000.exe", 2 * kMegabyte);
    CHECK(text(found(dir.path())) == text(Lines{"ACE 8: ACE 8\\Game\\Binaries\\Win64\\AceCombat8.exe",
                "Wizard Legacy: Wizard Legacy\\Phoenix\\Binaries\\Win64\\Wizard.exe"}));
    for (const FoundGame& game : findGamesInFolder(dir.path())) {
        CHECK(game.engine == Engine::Unreal);
    }
}

TEST_CASE("find games: other engines, among launchers and tools") {
    const TempDir dir;
    const auto unity = [&](const wchar_t* folder, const wchar_t* name) {
        add(dir.path() / folder / (std::wstring(name) + L".exe"), 600);
        add(dir.path() / folder / (std::wstring(name) + L"_Data") / L"boot.config");
        add(dir.path() / folder / L"UnityPlayer.dll");
        add(dir.path() / folder / L"UnityCrashHandler64.exe", 1100);
        add(dir.path() / folder / L"unins000.exe", 1500);
    };
    unity(L"Dungeons 4 Trouble", L"Dungeons 4");
    add(dir.path() / L"Dungeons 4 Trouble" / L"d4.exe", 1000);
    add(dir.path() / L"Dungeons 4 Trouble" / L"KalypsoLauncher.exe", 900);
    unity(L"Mini_Motorways", L"Mini Motorways");
    add(dir.path() / L"Mini_Motorways" / L"v-setup.exe", 130 * kMegabyte);
    unity(L"RimWorld", L"RimWorldWin64");
    add(dir.path() / L"RimWorld" / L"RimPy_Windows" / L"RimPy.exe", 100 * kMegabyte);
    add(dir.path() / L"KeeperRL" / L"keeper.exe", 263 * kMegabyte);
    add(dir.path() / L"KeeperRL" / L"gdb.exe", 8 * kMegabyte);
    add(dir.path() / L"KeeperRL" / L"curl.exe", 1 * kMegabyte);
    CHECK(text(found(dir.path())) == text(Lines{"Dungeons 4 Trouble: Dungeons 4 Trouble\\Dungeons 4.exe",
                                     "KeeperRL: KeeperRL\\keeper.exe",
                                     "Mini Motorways: Mini_Motorways\\Mini Motorways.exe",
                                     "RimWorld: RimWorld\\RimWorldWin64.exe"}));
}

TEST_CASE("find games: a name that only looks like something else") {
    const TempDir dir;
    add(dir.path() / L"Crash Bandicoot" / L"CrashBandicootNSaneTrilogy.exe", 40 * kMegabyte);
    CHECK(text(found(dir.path())) == text(Lines{"Crash Bandicoot: Crash Bandicoot\\CrashBandicootNSaneTrilogy.exe"}));
}

TEST_CASE("find games: the exe lies deeper") {
    const TempDir dir;
    const fs::path witcher = dir.path() / L"The Witcher 3 Wild Hunt";
    add(witcher / L"REDprelauncher.exe", 1 * kMegabyte);
    add(witcher / L"bin/x64/witcher3.exe", 50 * kMegabyte);
    add(witcher / L"bin/x64_dx12/witcher3.exe", 86 * kMegabyte);
    add(witcher / L"__redist/MSVC2019/VC_redist.x64.exe", 24 * kMegabyte);
    add(dir.path() / L"Hades II" / L"Ship/Hades2.exe", 6 * kMegabyte);
    add(dir.path() / L"Hades II" / L"Ship/F10.exe", 9 * kMegabyte);
    CHECK(text(found(dir.path())) == text(Lines{"Hades II: Hades II\\Ship\\Hades2.exe",
                                     "The Witcher 3 Wild Hunt: The Witcher 3 Wild Hunt\\bin\\x64_dx12\\witcher3.exe"}));
}

TEST_CASE("find games: folders with several games") {
    const TempDir dir;
    add(dir.path() / L"vr" / L"Beat Saber v1.40.3" / L"Beat Saber.exe", 600);
    const fs::path common = dir.path() / L"SteamLibrary" / L"steamapps" / L"common";
    add(common / L"Overwatch" / L"Overwatch.exe", 64 * kMegabyte);
    add(common / L"Valheim" / L"valheim.exe", 1 * kMegabyte);
    const fs::path xbox = dir.path() / L"xbox";
    add(xbox / L"Subnautica 2/Content/Subnautica2/Binaries/WinGDK/Subnautica2-WinGDK-Shipping.exe",
        190 * kMegabyte);
    add(xbox / L"Halo Infinite/Content/HaloInfinite.exe", 4 * kMegabyte);
    add(xbox / L"Halo Infinite/Content/game/HaloInfinite.exe", 80 * kMegabyte);
    add(xbox / L"Gears/Content/Fairlight/Binaries/WinGDK/GoWEDay.exe", 110 * kMegabyte);
    CHECK(text(found(dir.path())) == text(Lines{"Beat Saber v1.40.3: vr\\Beat Saber v1.40.3\\Beat Saber.exe",
                "Gears: xbox\\Gears\\Content\\Fairlight\\Binaries\\WinGDK\\GoWEDay.exe",
                "Halo Infinite: xbox\\Halo Infinite\\Content\\game\\HaloInfinite.exe",
                "Overwatch: SteamLibrary\\steamapps\\common\\Overwatch\\Overwatch.exe",
                "Subnautica 2: xbox\\Subnautica "
                "2\\Content\\Subnautica2\\Binaries\\WinGDK\\Subnautica2-WinGDK-Shipping.exe",
                "Valheim: SteamLibrary\\steamapps\\common\\Valheim\\valheim.exe"}));
}

TEST_CASE("find games: the folder of a single game") {
    const TempDir dir;
    add(dir.path() / L"Hades II" / L"Ship/Hades2.exe", 6 * kMegabyte);
    CHECK(text(found(dir.path() / L"Hades II")) == text(Lines{"Hades II: Ship\\Hades2.exe"}));
}

TEST_CASE("find games: nothing to find") {
    const TempDir dir;
    CHECK(findGamesInFolder(dir.path()).empty());
    CHECK(findGamesInFolder(dir.path() / L"missing").empty());
    CHECK(findGamesInFolder({}).empty());
    add(dir.path() / L"Old Game" / L"unins000.exe");
    add(dir.path() / L"Old Game" / L"save.dat");
    CHECK(findGamesInFolder(dir.path()).empty());
    add(dir.path() / L"Game" / L"game.exe");
    std::stop_source stop;
    stop.request_stop();
    CHECK(findGamesInFolder(dir.path(), stop.get_token()).empty());
}

TEST_CASE("find games: the exe of a game in Steam") {
    const TempDir dir;
    add(dir.path() / L"VRChat.exe", 1 * kMegabyte);
    add(dir.path() / L"launch.exe", 2 * kMegabyte);
    add(dir.path() / L"start_protected_game.exe", 4 * kMegabyte);
    CHECK(gz::findGameExe(dir.path(), {L"VRChat"}) ==
          std::optional((dir.path() / L"VRChat.exe").native()));
    const TempDir empty;
    CHECK_FALSE(gz::findGameExe(empty.path(), {L"VRChat"}).has_value());
}

TEST_CASE("find games: behind a link, where Windows says that it is") {
    const TempDir dir;
    add(dir.path() / L"Disk" / L"Real Game" / L"game.exe", 9 * kMegabyte);
    fs::create_directories(dir.path() / L"Games");
    const auto link = [](const fs::path& from, const fs::path& to) {
        // Unlike symbolic links, these need no administrator.
        const std::wstring command =
            L"mklink /J \"" + from.native() + L"\" \"" + to.native() + L"\" >nul";
        REQUIRE(_wsystem(command.c_str()) == 0);
    };
    link(dir.path() / L"Games" / L"Linked Game", dir.path() / L"Disk" / L"Real Game");
    link(dir.path() / L"Games" / L"Circle", dir.path() / L"Games");
    link(dir.path() / L"Games" / L"Above", dir.path());
    const auto games = findGamesInFolder(dir.path() / L"Games");
    REQUIRE(games.size() == 1);
    CHECK(games[0].name == L"Linked Game");
    CHECK(games[0].exePath ==
          gz::resolvedPath((dir.path() / L"Disk" / L"Real Game" / L"game.exe").native()));
    CHECK(games[0].exePath.ends_with(L"\\Disk\\Real Game\\game.exe"));
    // Or the test would delete through them.
    for (const wchar_t* const name : {L"Linked Game", L"Circle", L"Above"}) {
        REQUIRE(RemoveDirectoryW((dir.path() / L"Games" / name).c_str()));
    }
}

namespace {

class TestKey {
public:
    TestKey() {
        path_ = L"Software\\unpauz0r-test-" + std::to_wstring(GetCurrentProcessId());
        RegDeleteTreeW(HKEY_CURRENT_USER, path_.c_str());
    }
    ~TestKey() { RegDeleteTreeW(HKEY_CURRENT_USER, path_.c_str()); }
    void set(const std::wstring& key, const wchar_t* name, const std::wstring& value) const {
        REQUIRE(RegSetKeyValueW(HKEY_CURRENT_USER, (path_ + L"\\" + key).c_str(), name, REG_SZ,
                                value.c_str(),
                                static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == 0);
    }
    const std::wstring& path() const { return path_; }

private:
    std::wstring path_;
};

}  // namespace

TEST_CASE("find games: Unity games know their name") {
    const TempDir dir;
    const auto unity = [&](const wchar_t* folder, const std::wstring& exe, const char* info) {
        add(dir.path() / folder / (exe + L".exe"), 600);
        const fs::path data = dir.path() / folder / (exe + L"_Data");
        fs::create_directories(data);
        std::ofstream(data / L"app.info", std::ios::binary) << info;
    };
    unity(L"TPH", L"TPH", "Two Point Studios\nTwo Point Hospital");
    unity(L"Mini_Motorways_v03102023", L"Mini Motorways", "Dinosaur Polo Club\r\nMini Motorways\r\n");
    unity(L"RimWorld", L"RimWorldWin64", "Ludeon Studios\nRimWorld by Ludeon Studios");
    // Not better than the folder.
    unity(L"Wall World 2", L"WallWorld2", "Alawar\nWallWorld2");
    unity(L"Train Valley 2 Japanese Trails", L"TrainValley2", "Oroboro games\nTrainValley2");
    unity(L"Dave the Diver", L"DaveTheDiver", "nexon\nDAVE THE DIVER");
    unity(L"No Name", L"NoName", "");
    std::wstring names;
    for (const FoundGame& game : findGamesInFolder(dir.path())) {
        names += game.name + L"; ";
    }
    CHECK(names == L"Dave the Diver; Mini Motorways; No Name; RimWorld; Train Valley 2 Japanese "
                   L"Trails; Two Point Hospital; Wall World 2; ");
}

TEST_CASE("find games: from GOG") {
    const TempDir dir;
    const TestKey key;
    const auto entry = [&](const wchar_t* id, const wchar_t* name, const std::wstring& folder,
                           const std::wstring& exe) {
        key.set(id, L"gameName", name);
        key.set(id, L"path", (dir.path() / folder).native());
        key.set(id, L"exe", exe.empty() ? L"" : (dir.path() / folder / exe).native());
    };
    add(dir.path() / L"RimWorld" / L"RimWorldWin64.exe");
    entry(L"1", L"RimWorld", L"RimWorld", L"RimWorldWin64.exe");
    entry(L"2", L"RimWorld - Royalty", L"RimWorld", L"");
    add(dir.path() / L"Witcher" / L"REDprelauncher.exe", 1 * kMegabyte);
    add(dir.path() / L"Witcher" / L"bin/x64/witcher3.exe", 50 * kMegabyte);
    entry(L"3", L"The Witcher 3: Wild Hunt", L"Witcher", L"REDprelauncher.exe");
    entry(L"4", L"Trine 5", L"Trine 5", L"Trine5.exe");
    const auto games = gz::findGogGames({}, HKEY_CURRENT_USER, key.path());
    REQUIRE(games.size() == 2);
    CHECK(games[0].name == L"RimWorld");
    CHECK(games[1].name == L"The Witcher 3: Wild Hunt");
    CHECK(games[1].exePath.ends_with(L"\\bin\\x64\\witcher3.exe"));
    CHECK(gz::findGogGames({}, HKEY_CURRENT_USER, key.path() + L"\\missing").empty());
}

TEST_CASE("find games: what to know before adding one") {
    wchar_t windows[MAX_PATH]{};
    GetWindowsDirectoryW(windows, MAX_PATH);
    gz::Steam none{fs::path()};
    FoundGame game;
    game.exePath = std::wstring(windows) + L"\\SysWOW64\\cmd.exe";
    gz::addFacts(game, none);
    CHECK(game.is32Bit);
    CHECK_FALSE(game.isProtected);
    CHECK_FALSE(game.inSteam);
    game = {};
    game.exePath = std::wstring(windows) + L"\\System32\\cmd.exe";
    gz::addFacts(game, none);
    CHECK_FALSE(game.is32Bit);
    game.exePath = L"C:\\missing.exe";
    gz::addFacts(game, none);
    CHECK_FALSE(game.isProtected);
}

TEST_CASE("find games: a launcher and .NET in folders beside the one with the game") {
    const TempDir dir;
    const fs::path game = dir.path() / L"Baldurs Gate 3";
    add(game / L"bin" / L"bg3.exe", 9 * kMegabyte);
    add(game / L"bin" / L"bg3_dx11.exe", 8 * kMegabyte);
    add(game / L"DotNetCore" / L"windowsdesktop-runtime-6.0.11-win-x64.exe", 20 * kMegabyte);
    add(game / L"Launcher" / L"LariLauncher.exe", 1 * kMegabyte);
    add(game / L"Launcher" / L"DriverVersionChecker.exe", 27000);
    CHECK(text(found(dir.path())) == text(Lines{"Baldurs Gate 3: Baldurs Gate 3\\bin\\bg3.exe"}));
}

TEST_CASE("find games: the usual folders on each drive") {
    const TempDir dir;
    const auto root = [&](const wchar_t* name) { return (dir.path() / name).native() + L"\\"; };
    fs::create_directories(dir.path() / L"C" / L"XboxGames" / L"GameSave");
    fs::create_directories(dir.path() / L"C" / L"Games");
    fs::create_directories(dir.path() / L"D" / L"games" / L"Some Game");
    fs::create_directories(dir.path() / L"D" / L"XboxGames" / L"Halo");
    fs::create_directories(dir.path() / L"E" / L"Work" / L"Games");
    const auto usual = gz::usualGameFolders({root(L"C"), root(L"D"), root(L"E"), root(L"F")});
    REQUIRE(usual.size() == 2);
    CHECK(usual[0] == gz::resolvedPath((dir.path() / L"D" / L"games").native()));
    CHECK(usual[1] == gz::resolvedPath((dir.path() / L"D" / L"XboxGames").native()));
}

TEST_CASE("find games: the drive with Windows is built in") {
    wchar_t windows[MAX_PATH]{};
    GetWindowsDirectoryW(windows, MAX_PATH);
    const auto drives = gz::builtInDrives();
    CHECK(std::ranges::find(drives, std::wstring(windows, 3)) != drives.end());
}

TEST_CASE("moved game: found by the end of its path") {
    const TempDir dir;
    const fs::path games = dir.path() / L"Games";
    const auto put = [](const fs::path& file) {
        fs::create_directories(file.parent_path());
        std::ofstream(file) << "x";
        return file.native();
    };
    const std::wstring old = (games / L"Balatro-Old" / L"Balatro.exe").native();
    fs::create_directories(games);
    CHECK_FALSE(gz::findMoved(old, {}).has_value());

    SUBCASE("its folder has another name") {
        const std::wstring now = put(games / L"Balatro" / L"Balatro.exe");
        CHECK(gz::findMoved(old, {}) == now);
        put(games / L"Copy" / L"Balatro.exe");
        CHECK_FALSE(gz::findMoved(old, {}).has_value());  // Which one, only the user knows.
    }
    SUBCASE("deep inside, and in another folder with games") {
        const std::wstring deep = (games / L"FF" / L"FFRS" / L"Win64" / L"FFRS.exe").native();
        const fs::path other = dir.path() / L"Other";
        const std::wstring now = put(other / L"FF" / L"FFRS" / L"Win64" / L"FFRS.exe");
        CHECK_FALSE(gz::findMoved(deep, {}).has_value());
        CHECK(gz::findMoved(deep, std::vector{other.native()}) == now);
        put(other / L"Demo" / L"FFRS.exe");  // Less of the path is the same.
        CHECK(gz::findMoved(deep, std::vector{other.native(), games.native(), other.native()}) == now);
    }
    SUBCASE("one that is still there has not moved") {
        put(old);
        CHECK_FALSE(gz::findMoved(old, {}).has_value());
    }
    CHECK_FALSE(gz::findMoved(L"", std::vector{games.native()}).has_value());
    CHECK_FALSE(gz::findMoved(L"Q:\\gone\\a.exe", {}).has_value());
}

// Any number of games are called Game.exe, and those of one maker can share a file name in Steam.
TEST_CASE("moved game: the name of the file alone is not always enough") {
    const TempDir dir;
    const fs::path games = dir.path() / L"Games";
    add(games / L"Other" / L"game.exe");
    CHECK_FALSE(gz::findMoved(L"Q:\\Games\\Foo\\game.exe", std::vector{games.native()}).has_value());  // Its drive is not there.
    const fs::path steam = dir.path() / L"steamapps" / L"common";
    add(steam / L"Half-Life 2" / L"hl2.exe");
    CHECK_FALSE(gz::findMoved((steam / L"Portal" / L"hl2.exe").native(), {}).has_value());
    CHECK(gz::findMoved((games / L"Foo" / L"game.exe").native(), {}).has_value());
}

TEST_CASE("moved game: below a folder that is a link it has its real path") {
    const TempDir dir;
    const fs::path real = dir.path() / L"Real";
    const fs::path link = dir.path() / L"Link";
    add(real / L"New" / L"a.exe");
    REQUIRE(_wsystem((L"mklink /J \"" + link.native() + L"\" \"" + real.native() + L"\" >nul").c_str()) == 0);
    const auto found = gz::findMoved((link / L"Old" / L"a.exe").native(), {});
    REQUIRE(found.has_value());
    CHECK(found->ends_with(L"\\Real\\New\\a.exe"));
    fs::remove(link);
}
