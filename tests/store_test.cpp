#include "core/store.h"

#include "temp_dir.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

using gz::Engine;
using gz::GameOptions;
using gz::GameProfile;
using gz::LauncherButtons;
using gz::LauncherLook;
using gz::LoadStatus;
using gz::MonitorId;
using gz::Settings;
using gz::Store;
using gz::ThemeChoice;

namespace fs = std::filesystem;

namespace {

class HeldFile {
public:
    HeldFile(const fs::path& path, DWORD shareMode)
        : handle_(CreateFileW(path.c_str(), GENERIC_READ, shareMode, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr)) {
        REQUIRE(handle_ != INVALID_HANDLE_VALUE);
    }
    ~HeldFile() { CloseHandle(handle_); }
    HeldFile(const HeldFile&) = delete;
    HeldFile& operator=(const HeldFile&) = delete;

private:
    HANDLE handle_;
};

void writeBytes(const fs::path& path, std::string_view bytes) {
    std::ofstream out(path, std::ios::binary);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    REQUIRE(out.good());
}

std::string readBytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::vector<fs::path> filesStartingWith(const fs::path& dir, std::wstring_view prefix) {
    std::vector<fs::path> found;
    for (const auto& entry : fs::directory_iterator(dir)) {
        if (entry.path().filename().wstring().starts_with(prefix)) {
            found.push_back(entry.path());
        }
    }
    return found;
}

GameProfile game(std::wstring exePath, std::wstring name = L"Game") {
    GameProfile profile;
    profile.exePath = std::move(exePath);
    profile.name = std::move(name);
    return profile;
}

}  // namespace

TEST_CASE("store: round trip") {
    TempDir dir;
    // The data folder does not exist before the first save.
    const fs::path data = dir.path() / L"data";
    GameProfile saved = game(L"C:\\Spel\\Åäö\\a.exe", L"Åäö \U0001F3AE");
    saved.engine = Engine::Source2;
    saved.played = 1798543210;
    saved.monitor = MonitorId{"DEL", 0xFFFF, 0xFFFFFFFF, 4357, L"Skärm 27\""};
    {
        Store store(data);
        store.load();
        REQUIRE(store.upsert(saved));
        REQUIRE(store.setSettings({.closeToTray = false, .startWithWindows = true}));
    }

    Store store(data);
    CHECK(store.load() == LoadStatus::Ok);
    CHECK(store.gamesStatus() == LoadStatus::Ok);
    CHECK(store.settingsStatus() == LoadStatus::Ok);
    REQUIRE(store.games().size() == 1);
    const GameProfile& loaded = store.games()[0];
    CHECK(loaded.exePath == saved.exePath);
    CHECK(loaded.name == saved.name);
    CHECK(loaded.engine == saved.engine);
    CHECK(loaded.played == 1798543210);
    REQUIRE(loaded.monitor.has_value());
    CHECK(loaded.monitor->maker == saved.monitor->maker);
    CHECK(loaded.monitor->product == saved.monitor->product);
    CHECK(loaded.monitor->connector == saved.monitor->connector);
    CHECK(loaded.monitor->targetId == saved.monitor->targetId);
    CHECK(loaded.monitor->label == saved.monitor->label);
    CHECK_FALSE(store.settings().closeToTray);
    CHECK(store.settings().startWithWindows);
    CHECK(filesStartingWith(data, L"").size() == 2);
}

TEST_CASE("store: every engine round trips as a lowercase string") {
    const std::pair<Engine, std::string> engines[] = {
        {Engine::Unknown, "unknown"}, {Engine::Source, "source"}, {Engine::Source2, "source2"},
        {Engine::Unreal, "unreal"},   {Engine::Unity, "unity"},   {Engine::Sdl2, "sdl2"},
        {Engine::Godot, "godot"},
    };
    for (const auto& [engine, text] : engines) {
        CAPTURE(text);
        TempDir dir;
        Store store(dir.path());
        store.load();
        GameProfile profile = game(L"C:\\a.exe");
        profile.engine = engine;
        REQUIRE(store.upsert(profile));
        CHECK(readBytes(store.gamesPath()).find("\"" + text + "\"") != std::string::npos);
        store.load();
        REQUIRE(store.games().size() == 1);
        CHECK(store.games()[0].engine == engine);
        CHECK_FALSE(store.games()[0].monitor.has_value());
    }
}

TEST_CASE("store: options round trip") {
    bool GameOptions::*const all[] = {
        &GameOptions::borderless,       &GameOptions::keepAbove,
        &GameOptions::lockMouse,        &GameOptions::keepRunning,
        &GameOptions::controller,       &GameOptions::scalingAccepted,
        &GameOptions::scalingFlagAdded, &GameOptions::antiCheatAccepted,
        &GameOptions::helper,
    };
    int index = 0;
    for (bool GameOptions::*const option : all) {
        CAPTURE(index++);
        TempDir dir;
        Store store(dir.path());
        store.load();
        GameProfile saved = game(L"C:\\a.exe");
        saved.options.*option = !(GameOptions{}.*option);
        REQUIRE(store.upsert(saved));
        Store again(dir.path());
        again.load();
        REQUIRE(again.gamesStatus() == LoadStatus::Ok);
        REQUIRE(again.games().size() == 1);
        CHECK(again.games()[0].options == saved.options);
    }
}

TEST_CASE("store: version 1 games keep their monitor, options off") {
    TempDir dir;
    Store store(dir.path());
    writeBytes(store.gamesPath(),
               R"({"version":1,"games":[{"exePath":"C:\\a.exe","name":"A","engine":"unreal",)"
               R"("monitor":{"maker":"GSM","product":1,"connector":5,"targetId":28933,)"
               R"("label":"LG TV"}}]})");
    writeBytes(store.settingsPath(),
               R"({"version":1,"closeToTray":false,"startWithWindows":true})");
    CHECK(store.load() == LoadStatus::Ok);
    REQUIRE(store.games().size() == 1);
    CHECK(store.games()[0].options == GameOptions{});
    REQUIRE(store.games()[0].monitor.has_value());
    CHECK(store.games()[0].monitor->targetId == 28933);
    CHECK_FALSE(store.settings().closeToTray);
    CHECK(store.settings().startWithWindows);
    CHECK_FALSE(store.settings().runAsAdmin);
}

TEST_CASE("store: the first save writes version 2") {
    TempDir dir;
    Store store(dir.path());
    writeBytes(store.gamesPath(), R"({"version":1,"games":[]})");
    writeBytes(store.settingsPath(),
               R"({"version":1,"closeToTray":true,"startWithWindows":false})");
    store.load();
    REQUIRE(store.upsert(game(L"C:\\a.exe")));
    REQUIRE(store.setSettings({}));
    CHECK(readBytes(store.gamesPath()).find("\"version\": 2") != std::string::npos);
    CHECK(readBytes(store.settingsPath()).find("\"version\": 2") != std::string::npos);
}

TEST_CASE("store: a missing option gets its default") {
    TempDir dir;
    Store store(dir.path());
    writeBytes(store.gamesPath(),
               R"({"version":2,"games":[{"exePath":"C:\\a.exe","name":"A","engine":"unity",)"
               R"("options":{"borderless":true}}]})");
    writeBytes(store.settingsPath(),
               R"({"version":2,"closeToTray":true,"startWithWindows":false})");
    CHECK(store.load() == LoadStatus::Ok);
    REQUIRE(store.games().size() == 1);
    CHECK(store.games()[0].options == GameOptions{.borderless = true});
}

TEST_CASE("store: shortcut round trip") {
    const TempDir dir;
    Store store(dir.path());
    store.load();
    CHECK(store.settings().shortcut == gz::kDefaultShortcut);
    for (const gz::Shortcut shortcut : {gz::Shortcut{0, VK_F5}, gz::Shortcut{}}) {
        REQUIRE(store.setSettings({.shortcut = shortcut}));
        Store again(dir.path());
        again.load();
        CHECK(again.settings().shortcut == shortcut);
    }
}

TEST_CASE("store: the shortcut for mute and the sound of a game") {
    const TempDir dir;
    Store store(dir.path());
    store.load();
    CHECK(store.settings().muteShortcut == gz::kDefaultMuteShortcut);
    REQUIRE(store.setSettings({.muteShortcut = {0, VK_F6}}));
    gz::GameProfile game;
    game.exePath = L"C:\\a.exe";
    game.options.sound = true;
    REQUIRE(store.upsert(game));
    Store again(dir.path());
    again.load();
    CHECK(again.settings().muteShortcut == gz::Shortcut{0, VK_F6});
    CHECK(again.settings().shortcut == gz::kDefaultShortcut);
    REQUIRE(again.games().size() == 1);
    CHECK(again.games()[0].options.sound);
}

TEST_CASE("store: the default for mute gives way to a shortcut the user has chosen") {
    TempDir dir;
    Store store(dir.path());
    writeBytes(store.settingsPath(),
               R"({"version":2,"closeToTray":true,"startWithWindows":false,)"
               R"("shortcut":{"modifiers":3,"key":77}})");
    REQUIRE(store.load() == LoadStatus::Missing);
    CHECK(store.settings().shortcut == gz::kDefaultMuteShortcut);
    CHECK(store.settings().muteShortcut.isNone());
}

TEST_CASE("store: the folders with games round trip") {
    const std::vector<std::wstring> folders{L"D:\\Spiele \u00fc", L"E:\\Games"};
    TempDir dir;
    Store store(dir.path());
    store.load();
    CHECK(store.settings().gamesFolders.empty());
    REQUIRE(store.setSettings({.gamesFolders = folders, .gamesFoldersRemoved = {L"F:\\Games"}}));
    Store again(dir.path());
    CHECK(again.load() == LoadStatus::Missing);
    CHECK(again.settings().gamesFolders == folders);
    CHECK(again.settings().gamesFoldersRemoved == std::vector<std::wstring>{L"F:\\Games"});
}

TEST_CASE("store: the one folder of version 0.6.0") {
    TempDir dir;
    writeBytes(dir.path() / L"settings.json",
              R"({"version":2,"closeToTray":true,"startWithWindows":false,"gamesFolder":"D:\\Games"})");
    Store store(dir.path());
    store.load();
    CHECK(store.settings().gamesFolders == std::vector<std::wstring>{L"D:\\Games"});
}

TEST_CASE("store: theme round trip") {
    for (const ThemeChoice theme :
         {ThemeChoice::Light, ThemeChoice::AsWindows, ThemeChoice::Dark}) {
        TempDir dir;
        Store store(dir.path());
        store.load();
        CHECK(store.settings().theme == ThemeChoice::Dark);
        REQUIRE(store.setSettings({.runAsAdmin = true, .theme = theme}));
        Store again(dir.path());
        again.load();
        CHECK(again.settings().theme == theme);
        CHECK(again.settings().runAsAdmin);
    }
}

TEST_CASE("store: a theme that is missing or not known is the dark one") {
    for (const char* const theme : {"", R"(,"theme":"purple")"}) {
        TempDir dir;
        writeBytes(dir.path() / L"settings.json",
                  std::string(R"({"version":2,"closeToTray":false,"startWithWindows":false)") +
                      theme + "}");
        Store store(dir.path());
        store.load();
        CHECK(store.settings().theme == ThemeChoice::Dark);
        CHECK_FALSE(store.settings().closeToTray);
    }
}

TEST_CASE("store: runAsAdmin round trip") {
    TempDir dir;
    Store store(dir.path());
    store.load();
    REQUIRE(store.setSettings({.runAsAdmin = true}));
    Store again(dir.path());
    again.load();
    CHECK(again.settings().runAsAdmin);
    CHECK(again.settings().closeToTray);
}

TEST_CASE("options in words, for the log") {
    CHECK(gz::describe(GameOptions{}) == L"nothing turned on");
    CHECK(gz::describe(GameOptions{.borderless = true, .keepAbove = true, .lockMouse = true}) ==
          L"borderless, keep above, lock mouse");
    CHECK(gz::describe(GameOptions{.borderless = true, .sound = true}) == L"borderless, sound");
    CHECK(gz::describe(GameOptions{.keepRunning = true}) == L"keep running, controller");
    CHECK(gz::describe(GameOptions{.keepRunning = true, .controller = false}) == L"keep running");
    CHECK(gz::describe(GameOptions{.keepRunning = true, .controller = false, .helper = true}) ==
          L"keep running, helper");
    CHECK(gz::describe(GameOptions{.helper = true}) == L"nothing turned on");
    CHECK(gz::describe(GameOptions{.borderless = true, .scalingAccepted = true,
                                   .scalingFlagAdded = true, .antiCheatAccepted = true}) ==
          L"borderless, scaling accepted, scaling flag added, anti-cheat accepted");
}

TEST_CASE("store: upsert same path, different case") {
    TempDir dir;
    Store store(dir.path());
    store.load();
    REQUIRE(store.upsert(game(L"C:\\Games\\a.exe", L"Old")));
    REQUIRE(store.upsert(game(L"c:\\games\\A.EXE", L"New")));
    REQUIRE(store.games().size() == 1);
    CHECK(store.games()[0].name == L"New");
}

TEST_CASE("store: moved game is separate") {
    TempDir dir;
    Store store(dir.path());
    store.load();
    REQUIRE(store.upsert(game(L"C:\\Games\\a.exe")));
    REQUIRE(store.upsert(game(L"D:\\Games\\a.exe")));
    CHECK(store.games().size() == 2);
}

TEST_CASE("store: remove") {
    TempDir dir;
    Store store(dir.path());
    store.load();
    REQUIRE(store.upsert(game(L"C:\\Games\\a.exe")));
    REQUIRE(store.upsert(game(L"C:\\Games\\b.exe")));
    CHECK(store.remove(L"c:\\games\\A.exe"));
    CHECK_FALSE(store.remove(L"c:\\games\\A.exe"));
    REQUIRE(store.games().size() == 1);
    CHECK(store.games()[0].exePath == L"C:\\Games\\b.exe");
    store.load();
    REQUIRE(store.games().size() == 1);
    CHECK(store.games()[0].exePath == L"C:\\Games\\b.exe");
}

TEST_CASE("store: missing files") {
    TempDir dir;
    Store store(dir.path());
    CHECK(store.load() == LoadStatus::Missing);
    CHECK(store.gamesStatus() == LoadStatus::Missing);
    CHECK(store.settingsStatus() == LoadStatus::Missing);
    CHECK(store.games().empty());
    CHECK(store.settings().closeToTray == true);
    CHECK(store.settings().startWithWindows == false);
}

TEST_CASE("store: corrupt") {
    TempDir dir;
    Store store(dir.path());
    writeBytes(store.gamesPath(), "{oops");
    CHECK(store.load() == LoadStatus::Corrupt);
    CHECK(store.gamesStatus() == LoadStatus::Corrupt);
    CHECK(store.settingsStatus() == LoadStatus::Missing);
    CHECK(store.games().empty());
    CHECK_FALSE(fs::exists(store.gamesPath()));
    const auto copies = filesStartingWith(dir.path(), L"games.json.corrupt-");
    REQUIRE(copies.size() == 1);
    CHECK(readBytes(copies[0]) == "{oops");

    // Saving works again, and a second corrupt file does not replace the first.
    CHECK(store.upsert(game(L"C:\\a.exe")));
    CHECK(store.setSettings({.closeToTray = false, .startWithWindows = true}));
    writeBytes(store.gamesPath(), "{oops again");
    fs::remove(store.settingsPath());
    CHECK(store.load() == LoadStatus::Corrupt);
    // Nothing from before the load is left.
    CHECK(store.games().empty());
    CHECK(store.settings().closeToTray);
    CHECK_FALSE(store.settings().startWithWindows);
    CHECK(filesStartingWith(dir.path(), L"games.json.corrupt-").size() == 2);
    CHECK(readBytes(copies[0]) == "{oops");
}

TEST_CASE("store: games of the wrong shape are corrupt") {
    const std::string start = R"({"version":1,"games":[{"exePath":"C:\\a.exe","name":"A",)";
    const std::string bad[] = {
        "",
        "null",
        "[]",
        "1",
        "{}",
        R"({"games":[]})",
        R"({"version":"1","games":[]})",
        R"({"version":1.5,"games":[]})",
        R"({"version":true,"games":[]})",
        R"({"version":0,"games":[]})",
        R"({"version":-1,"games":[]})",
        R"({"version":1})",
        R"({"version":1,"games":{}})",
        R"({"version":1,"games":null})",
        R"({"version":1,"games":[1]})",
        R"({"version":1,"games":[{}]})",
        R"({"version":1,"games":[{"exePath":"","name":"A","engine":"unity"}]})",
        R"({"version":1,"games":[{"exePath":5,"name":"A","engine":"unity"}]})",
        "{\"version\":1,\"games\":[{\"exePath\":\"C:\\\\\xFF.exe\",\"name\":\"A\","
        "\"engine\":\"unity\"}]}",
        R"({"version":1,"games":[{"exePath":"C:\\\ud800.exe","name":"A","engine":"unity"}]})",
        start + R"("engine":3}]})",
        start + R"("engine":"unity","monitor":"DEL"}]})",
        start + R"("engine":"unity","monitor":{"maker":"DEL"}}]})",
        start + R"("engine":"unity","monitor":{"maker":"DEL","product":65536,"connector":1,)"
                R"("targetId":1,"label":"x"}}]})",
        start + R"("engine":"unity","monitor":{"maker":"DEL","product":1,"connector":-1,)"
                R"("targetId":1,"label":"x"}}]})",
        start + R"("engine":"unity","monitor":{"maker":"DEL","product":1,"connector":1,)"
                R"("targetId":1.5,"label":"x"}}]})",
        R"({"version":2,"games":[{"exePath":"C:\\a.exe","name":"A","engine":"unity",)"
        R"("options":{"borderless":1}}]})",
        R"({"version":2,"games":[{"exePath":"C:\\a.exe","name":"A","engine":"unity",)"
        R"("options":true}]})",
    };
    for (const std::string& text : bad) {
        CAPTURE(text);
        TempDir dir;
        Store store(dir.path());
        writeBytes(store.gamesPath(), text);
        CHECK(store.load() == LoadStatus::Corrupt);
        CHECK(store.games().empty());
        const auto copies = filesStartingWith(dir.path(), L"games.json.corrupt-");
        REQUIRE(copies.size() == 1);
        CHECK(readBytes(copies[0]) == text);
    }
}

TEST_CASE("store: settings of the wrong shape are corrupt") {
    const std::string bad[] = {
        "{oops",
        "[]",
        R"({"closeToTray":false,"startWithWindows":true})",
        R"({"version":1})",
        R"({"version":1,"closeToTray":0,"startWithWindows":true})",
        R"({"version":1,"closeToTray":false,"startWithWindows":"yes"})",
        R"({"version":2,"closeToTray":true,"startWithWindows":true,"runAsAdmin":1})",
        R"({"version":2,"closeToTray":true,"startWithWindows":true,"shortcut":"B"})",
        R"({"version":2,"closeToTray":true,"startWithWindows":true,"shortcut":{"key":66}})",
        R"({"version":2,"closeToTray":true,"startWithWindows":true,"shortcut":{"modifiers":0,"key":66}})",
        R"({"version":2,"closeToTray":true,"startWithWindows":true,"shortcut":{"modifiers":3,"key":4294967362}})",
    };
    for (const std::string& text : bad) {
        CAPTURE(text);
        TempDir dir;
        Store store(dir.path());
        writeBytes(store.settingsPath(), text);
        CHECK(store.load() == LoadStatus::Corrupt);
        CHECK(store.settingsStatus() == LoadStatus::Corrupt);
        CHECK(store.gamesStatus() == LoadStatus::Missing);
        CHECK(store.settings().closeToTray);
        CHECK_FALSE(store.settings().startWithWindows);
        const auto copies = filesStartingWith(dir.path(), L"settings.json.corrupt-");
        REQUIRE(copies.size() == 1);
        CHECK(readBytes(copies[0]) == text);
    }
}

TEST_CASE("store: a corrupt file that cannot be set aside blocks saving") {
    TempDir dir;
    Store store(dir.path());
    writeBytes(store.gamesPath(), "{oops");
    {
        HeldFile held(store.gamesPath(), FILE_SHARE_READ);
        CHECK(store.load() == LoadStatus::Unreadable);
    }
    CHECK(store.gamesStatus() == LoadStatus::Unreadable);
    CHECK_FALSE(store.upsert(game(L"C:\\a.exe")));
    CHECK(store.games().empty());
    CHECK(readBytes(store.gamesPath()) == "{oops");
    CHECK(store.setSettings({}));
}

TEST_CASE("store: newer version") {
    TempDir dir;
    Store store(dir.path());
    // The rest may look different in a newer version.
    const std::string text = R"({"version": 3, "games": {"new": "shape"}})";
    writeBytes(store.gamesPath(), text);
    CHECK(store.load() == LoadStatus::NewerVersion);
    CHECK(store.gamesStatus() == LoadStatus::NewerVersion);
    CHECK(store.settingsStatus() == LoadStatus::Missing);
    CHECK_FALSE(store.upsert(game(L"C:\\a.exe")));
    CHECK_FALSE(store.remove(L"C:\\a.exe"));
    CHECK(store.games().empty());
    CHECK(readBytes(store.gamesPath()) == text);

    // Only the affected file is blocked.
    CHECK(store.setSettings({.closeToTray = false}));
    CHECK_FALSE(store.settings().closeToTray);
}

TEST_CASE("store: newer settings block only settings") {
    TempDir dir;
    Store store(dir.path());
    const std::string text = R"({"version": 18446744073709551615})";
    writeBytes(store.settingsPath(), text);
    CHECK(store.load() == LoadStatus::NewerVersion);
    CHECK(store.settingsStatus() == LoadStatus::NewerVersion);
    CHECK_FALSE(store.setSettings({.closeToTray = false}));
    CHECK(store.settings().closeToTray);
    CHECK(readBytes(store.settingsPath()) == text);
    CHECK(store.upsert(game(L"C:\\a.exe")));
}

TEST_CASE("store: load returns the worse status when both files are bad") {
    TempDir dir;
    Store store(dir.path());
    SUBCASE("settings are worse") {
        writeBytes(store.gamesPath(), "{oops");
        writeBytes(store.settingsPath(), R"({"version": 3})");
        CHECK(store.load() == LoadStatus::NewerVersion);
        CHECK(store.gamesStatus() == LoadStatus::Corrupt);
    }
    SUBCASE("games are worse") {
        writeBytes(store.gamesPath(), R"({"version": 3})");
        writeBytes(store.settingsPath(), "{oops");
        CHECK(store.load() == LoadStatus::NewerVersion);
        CHECK(store.settingsStatus() == LoadStatus::Corrupt);
    }
}

TEST_CASE("store: data folder over 260 characters") {
    TempDir dir;
    const fs::path data = dir.path() / std::wstring(120, L'a') / std::wstring(120, L'b');
    Store store(data);
    CHECK((store.gamesPath() == data / L"games.json"));
    CHECK(store.load() == LoadStatus::Missing);
    REQUIRE(store.upsert(game(L"C:\\a.exe")));
    REQUIRE(store.setSettings({.closeToTray = false}));
    CHECK(filesStartingWith(longPath(data), L"").size() == 2);

    Store reloaded(data);
    CHECK(reloaded.load() == LoadStatus::Ok);
    CHECK(reloaded.games().size() == 1);
    CHECK_FALSE(reloaded.settings().closeToTray);

    writeBytes(longPath(store.gamesPath()), "{oops");
    CHECK(store.load() == LoadStatus::Corrupt);
    CHECK(filesStartingWith(longPath(data), L"games.json.corrupt-").size() == 1);
}

TEST_CASE("store: the data folder is made absolute and shown without a prefix") {
    CHECK((Store(L"data").gamesPath() == fs::current_path() / L"data" / L"games.json"));
    CHECK((Store(L"\\\\?\\C:\\data").gamesPath() == L"C:\\data\\games.json"));
}

TEST_CASE("store: unreadable") {
    TempDir dir;
    Store store(dir.path());
    const std::string text = R"({"version": 1, "games": []})";
    writeBytes(store.gamesPath(), text);
    {
        HeldFile held(store.gamesPath(), 0);
        CHECK(store.load() == LoadStatus::Unreadable);
        CHECK(store.gamesStatus() == LoadStatus::Unreadable);
        CHECK_FALSE(store.upsert(game(L"C:\\a.exe")));
    }
    // Still blocked once the other program lets go, until the file has been read.
    CHECK_FALSE(store.upsert(game(L"C:\\a.exe")));
    CHECK(store.games().empty());
    CHECK(readBytes(store.gamesPath()) == text);
    CHECK(store.setSettings({}));

    CHECK(store.load() == LoadStatus::Ok);
    CHECK(store.upsert(game(L"C:\\a.exe")));
}

TEST_CASE("store: nothing is saved before load") {
    TempDir dir;
    const std::string text = R"({"version": 1, "games": []})";
    Store store(dir.path());
    writeBytes(store.gamesPath(), text);
    CHECK_FALSE(store.upsert(game(L"C:\\a.exe")));
    CHECK_FALSE(store.remove(L"C:\\a.exe"));
    CHECK_FALSE(store.setSettings({.closeToTray = false}));
    CHECK(store.games().empty());
    CHECK(store.settings().closeToTray);
    CHECK(readBytes(store.gamesPath()) == text);
    CHECK_FALSE(fs::exists(store.settingsPath()));
}

TEST_CASE("store: a failed write keeps the old state") {
    TempDir dir;
    Store store(dir.path());
    store.load();
    REQUIRE(store.upsert(game(L"C:\\a.exe", L"Old")));
    REQUIRE(store.setSettings({.closeToTray = false}));
    const std::string gamesBefore = readBytes(store.gamesPath());
    const std::string settingsBefore = readBytes(store.settingsPath());

    const auto checkMutatorsFail = [&] {
        CHECK_FALSE(store.upsert(game(L"C:\\a.exe", L"New")));
        CHECK_FALSE(store.upsert(game(L"C:\\b.exe")));
        CHECK_FALSE(store.remove(L"C:\\a.exe"));
        CHECK_FALSE(store.setSettings({.closeToTray = true, .startWithWindows = true}));
        REQUIRE(store.games().size() == 1);
        CHECK(store.games()[0].name == L"Old");
        CHECK_FALSE(store.settings().closeToTray);
        CHECK_FALSE(store.settings().startWithWindows);
        CHECK(readBytes(store.gamesPath()) == gamesBefore);
        CHECK(readBytes(store.settingsPath()) == settingsBefore);
    };

    SUBCASE("the temporary file cannot be created") {
        fs::create_directory(dir.path() / L"games.json.tmp");
        fs::create_directory(dir.path() / L"settings.json.tmp");
        checkMutatorsFail();
    }
    SUBCASE("the file cannot be replaced") {
        HeldFile heldGames(store.gamesPath(), FILE_SHARE_READ | FILE_SHARE_WRITE);
        HeldFile heldSettings(store.settingsPath(), FILE_SHARE_READ | FILE_SHARE_WRITE);
        checkMutatorsFail();
        CHECK(filesStartingWith(dir.path(), L"").size() == 2);
    }
}

TEST_CASE("store: a file that something else has changed is not replaced") {
    TempDir dir;
    TempDir other;
    Store otherStore(other.path());
    otherStore.load();
    REQUIRE(otherStore.upsert(game(L"C:\\x.exe")));
    REQUIRE(otherStore.upsert(game(L"C:\\y.exe")));
    REQUIRE(otherStore.setSettings({.startWithWindows = true}));

    Store store(dir.path());
    SUBCASE("there was none") { store.load(); }
    SUBCASE("it was damaged") {
        writeBytes(store.gamesPath(), "{ damaged");
        store.load();
        REQUIRE(store.gamesStatus() == LoadStatus::Corrupt);
    }
    SUBCASE("it was loaded") {
        writeBytes(store.gamesPath(), R"({"version": 1, "games": []})");
        store.load();
        REQUIRE(store.gamesStatus() == LoadStatus::Ok);
    }
    SUBCASE("it was saved") {
        store.load();
        REQUIRE(store.upsert(game(L"C:\\a.exe")));
        REQUIRE(store.setSettings({}));
    }
    CHECK_FALSE(store.gamesChangedOutside());
    const size_t count = store.games().size();
    fs::copy_file(otherStore.gamesPath(), store.gamesPath(), fs::copy_options::overwrite_existing);
    fs::copy_file(otherStore.settingsPath(), store.settingsPath(),
                  fs::copy_options::overwrite_existing);

    CHECK_FALSE(store.upsert(game(L"C:\\b.exe")));
    CHECK_FALSE(store.remove(L"C:\\a.exe"));
    CHECK_FALSE(store.setSettings({.closeToTray = false}));
    CHECK(store.gamesChangedOutside());
    CHECK(store.games().size() == count);
    CHECK(store.settings().closeToTray);
    CHECK(readBytes(store.gamesPath()) == readBytes(otherStore.gamesPath()));
    CHECK(readBytes(store.settingsPath()) == readBytes(otherStore.settingsPath()));

    // Once it has been read, it may be changed again.
    store.load();
    CHECK(store.games().size() == 2);
    CHECK(store.upsert(game(L"C:\\b.exe")));
    CHECK(store.setSettings({}));
}

TEST_CASE("store: a file that was deleted is written again") {
    TempDir dir;
    Store store(dir.path());
    store.load();
    REQUIRE(store.upsert(game(L"C:\\a.exe")));
    fs::remove(store.gamesPath());
    CHECK_FALSE(store.gamesChangedOutside());
    CHECK(store.upsert(game(L"C:\\b.exe")));
    store.load();
    CHECK(store.games().size() == 2);
}

TEST_CASE("store: lone surrogates neither crash nor corrupt the file") {
    TempDir dir;
    Store store(dir.path());
    store.load();
    REQUIRE(store.upsert(game(L"C:\\a.exe")));

    const std::wstring lone(1, static_cast<wchar_t>(0xD800));
    CHECK_FALSE(store.upsert(game(L"C:\\" + lone + L".exe")));
    CHECK_FALSE(store.remove(L"C:\\" + lone + L".exe"));
    CHECK_FALSE(store.upsert(game(L"")));
    CHECK(store.games().size() == 1);

    // Elsewhere the character is only shown, so it may be replaced.
    GameProfile profile = game(L"C:\\b.exe", L"B" + lone);
    profile.monitor = MonitorId{"\xFF", 1, 2, 3, lone};
    CHECK(store.upsert(profile));

    CHECK(store.load() == LoadStatus::Missing);
    CHECK(store.gamesStatus() == LoadStatus::Ok);
    REQUIRE(store.games().size() == 2);
    CHECK(store.games()[1].name == L"B\xFFFD");
}

TEST_CASE("store: an unknown engine name does not cost the user the saved games") {
    TempDir dir;
    Store store(dir.path());
    writeBytes(store.gamesPath(),
               R"({"version":1,"games":[{"exePath":"C:\\a.exe","name":"A","engine":"other"}]})");
    store.load();
    CHECK(store.gamesStatus() == LoadStatus::Ok);
    REQUIRE(store.games().size() == 1);
    CHECK(store.games()[0].engine == Engine::Unknown);
}

TEST_CASE("store: without a folder nothing is read or written") {
    Store store{fs::path()};
    CHECK(store.load() == LoadStatus::Unreadable);
    CHECK_FALSE(store.upsert(game(L"C:\\a.exe")));
    CHECK_FALSE(store.setSettings({}));
}

// Only asks for the name; the user's real data is never opened.
TEST_CASE("default data folder") {
    const fs::path dir = gz::defaultDataDir();
    CHECK(dir.is_absolute());
    CHECK((dir.filename() == L"unpauz0r"));
    wchar_t localAppData[MAX_PATH] = {};
    REQUIRE(GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH) != 0);
    CHECK((dir.parent_path() == localAppData));
    CHECK((gz::formerDataDir() == dir.parent_path() / L"gamez0r"));
}

TEST_CASE("store: the width of the list is kept") {
    TempDir dir;
    Store store(dir.path());
    store.load();
    CHECK(store.settings().listWidth == 0);
    CHECK(store.settings().launcher);
    REQUIRE(store.setSettings({.listWidth = 512, .launcher = false}));
    Store again(dir.path());
    again.load();
    CHECK(again.settings().listWidth == 512);
    CHECK_FALSE(again.settings().launcher);
}

TEST_CASE("store: what opens the launcher is kept") {
    TempDir dir;
    Store store(dir.path());
    store.load();
    CHECK(store.settings().launcherButtons == LauncherButtons::Select);
    for (const LauncherButtons buttons :
         {LauncherButtons::Start, LauncherButtons::StartAndSelect, LauncherButtons::Select}) {
        REQUIRE(store.setSettings({.launcherButtons = buttons}));
        Store again(dir.path());
        again.load();
        CHECK(again.settingsStatus() == LoadStatus::Ok);
        CHECK(again.settings().launcherButtons == buttons);
    }
}

TEST_CASE("store: the look of the launcher is kept") {
    TempDir dir;
    Store store(dir.path());
    store.load();
    CHECK(store.settings().launcherLook == LauncherLook::List);
    for (const LauncherLook look : {LauncherLook::Strip, LauncherLook::Grid, LauncherLook::List}) {
        REQUIRE(store.setSettings({.launcherLook = look}));
        Store again(dir.path());
        again.load();
        CHECK(again.settingsStatus() == LoadStatus::Ok);
        CHECK(again.settings().launcherLook == look);
    }
}

TEST_CASE("store: the screen of the launcher is kept") {
    TempDir dir;
    Store store(dir.path());
    store.load();
    CHECK_FALSE(store.settings().launcherMonitor.has_value());
    Settings settings;
    settings.launcherMonitor = MonitorId{"GSM", 1, 5, 28933, L"LG TV"};
    REQUIRE(store.setSettings(settings));
    Store again(dir.path());
    again.load();
    CHECK(again.settingsStatus() == LoadStatus::Ok);
    REQUIRE(again.settings().launcherMonitor.has_value());
    CHECK(again.settings().launcherMonitor->label == L"LG TV");
    CHECK(again.settings().launcherMonitor->targetId == 28933);
}

TEST_CASE("store: the picture of a game is kept, and a game can get another file") {
    TempDir dir;
    Store store(dir.path());
    store.load();
    REQUIRE(store.upsert({.exePath = L"C:\\a.exe", .name = L"A", .played = 5, .picture = L"1.png"}));
    REQUIRE(store.upsert({.exePath = L"C:\\b.exe", .name = L"B"}));
    gz::GameProfile moved = store.games()[0];
    moved.exePath = L"D:\\a.exe";
    CHECK_FALSE(store.replace(L"C:\\none.exe", moved));
    CHECK(store.replace(L"c:\\A.exe", moved));
    gz::GameProfile taken = store.games()[0];
    taken.exePath = L"C:\\B.exe";
    CHECK_FALSE(store.replace(L"D:\\a.exe", taken));
    Store again(dir.path());
    again.load();
    REQUIRE(again.games().size() == 2);
    CHECK(again.games()[0].exePath == L"D:\\a.exe");
    CHECK(again.games()[0].picture == L"1.png");
    CHECK(again.games()[0].played == 5);
    CHECK(again.games()[1].picture.empty());
}

TEST_CASE("store: the key for covers is kept as it was protected") {
    const TempDir dir;
    {
        gz::Store store(dir.path());
        store.load();
        gz::Settings settings = store.settings();
        settings.coversKey = "00ff";
        REQUIRE(store.setSettings(settings));
    }
    gz::Store store(dir.path());
    store.load();
    CHECK(store.settings().coversKey == "00ff");
}

TEST_CASE("find game: in any letter case, or none") {
    const std::vector<GameProfile> games{{.exePath = L"C:\\Spel\\Å\\a.exe", .name = L"A"},
                                         {.exePath = L"C:\\Spel\\b.exe", .name = L"B"}};
    CHECK(gz::findGame(games, L"c:\\spel\\å\\A.EXE") == &games[0]);
    CHECK(gz::findGame(games, L"C:\\Spel\\b.exe") == &games[1]);
    CHECK(gz::findGame(games, L"C:\\Spel\\c.exe") == nullptr);
    CHECK(gz::findGame({}, L"C:\\Spel\\b.exe") == nullptr);
}

TEST_CASE("store: the output of a game") {
    const gz::OutputId ifi{L"{0.0.0}.{ifi}", L"Högtalare", L"iFi (by AMR) HD+ USB Audio"};
    const gz::OutputId tv{L"{0.0.0}.{tv}", L"LG TV", L"NVIDIA High Definition Audio", "GSM", 49467};
    const TempDir dir;
    Store store(dir.path());
    store.load();
    GameProfile first = game(L"C:\\a.exe");
    first.options.sound = true;
    gz::setSound(first, gz::SoundFrom::Fixed, ifi);
    GameProfile second = game(L"C:\\b.exe");
    gz::setSound(second, gz::SoundFrom::Fixed, tv);
    REQUIRE(store.upsert(first));
    REQUIRE(store.upsert(second));
    // An unpauz0r from before does not know of the output, and leaves the sound to Windows.
    const std::string text = readBytes(store.gamesPath());
    CHECK(text.find("\"sound\": true") == std::string::npos);
    CHECK(text.find("\"version\": 2") != std::string::npos);

    Store again(dir.path());
    CHECK(again.load() == LoadStatus::Missing);  // Only the settings are.
    REQUIRE(again.games().size() == 2);
    CHECK(again.games()[0].output == ifi);
    CHECK(again.games()[1].output == tv);
    CHECK(gz::soundFrom(again.games()[0].options, again.games()[0].output) == gz::SoundFrom::Fixed);
}

TEST_CASE("store: a file from before has the sound where it was") {
    const TempDir dir;
    Store store(dir.path());
    writeBytes(store.gamesPath(),
               R"({"version":2,"games":[{"exePath":"C:\\a.exe","name":"A","engine":"unity",)"
               R"("options":{"borderless":true,"sound":true}},)"
               R"({"exePath":"C:\\b.exe","name":"B","engine":"unity","options":{"sound":false}}]})");
    store.load();
    REQUIRE(store.games().size() == 2);
    const auto from = [&](size_t i) {
        return gz::soundFrom(store.games()[i].options, store.games()[i].output);
    };
    CHECK(from(0) == gz::SoundFrom::Screen);
    CHECK(from(1) == gz::SoundFrom::WindowsDefault);
    CHECK_FALSE(store.games()[0].output);
}

TEST_CASE("store: where a game plays is one of three") {
    GameProfile profile = game(L"C:\\a.exe");
    const auto from = [&] { return gz::soundFrom(profile.options, profile.output); };
    CHECK(from() == gz::SoundFrom::WindowsDefault);
    gz::setSound(profile, gz::SoundFrom::Screen);
    CHECK(from() == gz::SoundFrom::Screen);
    gz::setSound(profile, gz::SoundFrom::Fixed, gz::OutputId{L"x", L"X"});
    CHECK(from() == gz::SoundFrom::Fixed);
    CHECK_FALSE(profile.options.sound);
    gz::setSound(profile, gz::SoundFrom::Screen);
    CHECK_FALSE(profile.output);
    CHECK(profile.options.sound);
    gz::setSound(profile, gz::SoundFrom::WindowsDefault);
    CHECK(from() == gz::SoundFrom::WindowsDefault);
}

TEST_CASE("store: an output of the wrong shape is corrupt") {
    const TempDir dir;
    Store store(dir.path());
    writeBytes(store.gamesPath(), R"({"version":2,"games":[{"exePath":"C:\\a.exe","name":"A",)"
                                  R"("engine":"unity","output":"headphones"}]})");
    store.load();
    CHECK(store.gamesStatus() == LoadStatus::Corrupt);
}

TEST_CASE("store: many games in one write") {
    const TempDir dir;
    Store store(dir.path());
    store.load();
    for (const wchar_t* const exe : {L"C:\\a.exe", L"C:\\b.exe", L"C:\\c.exe"}) {
        REQUIRE(store.upsert(game(exe)));
    }
    std::vector<GameProfile> changed = store.games();
    for (GameProfile& one : changed) {
        one.options.borderless = true;
    }
    const auto borderless = [](const Store& in) {
        size_t count = 0;
        for (const GameProfile& one : in.games()) {
            count += one.options.borderless ? 1 : 0;
        }
        return count;
    };

    SUBCASE("all are there") {
        changed.push_back(game(L"C:\\new.exe"));
        REQUIRE(store.upsertAll(changed));
        CHECK(borderless(store) == 3);
        Store again(dir.path());
        again.load();
        CHECK(again.games().size() == 4);
        CHECK(borderless(again) == 3);
    }
    SUBCASE("or none, if one of them cannot be saved") {
        const std::string before = readBytes(store.gamesPath());
        changed.push_back(game(L""));
        CHECK_FALSE(store.upsertAll(changed));
        CHECK(borderless(store) == 0);
        CHECK(readBytes(store.gamesPath()) == before);
    }
    SUBCASE("or none, if another program has changed the file") {
        writeBytes(store.gamesPath(), R"({"version":2,"games":[]})");
        CHECK_FALSE(store.upsertAll(changed));
        CHECK(borderless(store) == 0);
        CHECK(readBytes(store.gamesPath()) == R"({"version":2,"games":[]})");
    }
    SUBCASE("nothing to save is not a write") {
        writeBytes(store.gamesPath(), "x");
        CHECK(store.upsertAll({}));
        CHECK(readBytes(store.gamesPath()) == "x");
    }
}
