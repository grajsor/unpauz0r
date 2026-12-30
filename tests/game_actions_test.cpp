#include "app/game_actions.h"

#include "temp_dir.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <cstdlib>
#include <fstream>
#include <filesystem>
#include <system_error>
#include <iterator>
#include <optional>
#include <string>

using namespace gz;

namespace {

const std::wstring kExe = L"C:\\Games\\a.exe";
const MonitorId kMonitor{"GSM", 1, 5, 28933, L"LG TV"};

GameRow unsavedRow() {
    return {kExe, L"Alpha", Engine::Unity, true, false, std::nullopt, {}};
}

struct Setup {
    Setup() { store.load(); }
    ~Setup() { RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str()); }
    void blockSaving() const {
        std::filesystem::create_directory(dir.path() / L"games.json.tmp");
    }
    const TempDir dir;
    Store store{dir.path()};
    const std::wstring key = L"Software\\unpauz0r-test-actions-" +
                             std::to_wstring(GetCurrentProcessId());
    CompatFlags flags{key};
};

}  // namespace

TEST_CASE("change game: the first change saves it") {
    Setup setup;
    CHECK(changeGame(setup.store, unsavedRow(),
                     [](GameProfile& game) { game.options.keepRunning = true; }));
    REQUIRE(setup.store.games().size() == 1);
    const GameProfile& saved = setup.store.games()[0];
    CHECK(saved.exePath == kExe);
    CHECK(saved.name == L"Alpha");
    CHECK(saved.engine == Engine::Unity);
    CHECK(saved.options == GameOptions{.keepRunning = true});
}

TEST_CASE("change game: a later change keeps the rest") {
    Setup setup;
    GameProfile saved{L"c:/games/A.EXE", L"Own name", Engine::Godot, kMonitor,
                      {.borderless = true, .scalingFlagAdded = true}};
    REQUIRE(setup.store.upsert(saved));
    CHECK(changeGame(setup.store, unsavedRow(),
                     [](GameProfile& game) { game.options.lockMouse = true; }));
    REQUIRE(setup.store.games().size() == 1);
    saved.options.lockMouse = true;
    CHECK(setup.store.games()[0].options == saved.options);
    CHECK(setup.store.games()[0].name == L"Own name");
    CHECK(setup.store.games()[0].monitor.has_value());
}

TEST_CASE("change game: without a monitor it is not borderless") {
    Setup setup;
    REQUIRE(setup.store.upsert({kExe, L"A", Engine::Unity, kMonitor,
                                {.borderless = true, .keepRunning = true}}));
    CHECK(changeGame(setup.store, unsavedRow(), [](GameProfile& game) { game.monitor.reset(); }));
    CHECK(setup.store.games()[0].options == GameOptions{.keepRunning = true});
}

TEST_CASE("change game: its output stays") {
    Setup setup;
    const gz::OutputId output{L"x", L"Headphones"};
    CHECK(changeGame(setup.store, unsavedRow(), [&](GameProfile& game) {
        gz::setSound(game, gz::SoundFrom::Fixed, output);
    }));
    CHECK(changeGame(setup.store, unsavedRow(), [](GameProfile& game) { game.monitor.reset(); }));
    REQUIRE(setup.store.games().size() == 1);
    CHECK(setup.store.games()[0].output == output);
}

TEST_CASE("change game: a failed save changes nothing") {
    Setup setup;
    setup.blockSaving();
    CHECK_FALSE(changeGame(setup.store, unsavedRow(),
                           [](GameProfile& game) { game.options.keepRunning = true; }));
    CHECK(setup.store.games().empty());
}

TEST_CASE("fix scaling: sets the flag and takes it away with the game") {
    Setup setup;
    CHECK(fixScaling(setup.store, unsavedRow(), setup.flags) == ActionResult::Done);
    CHECK(setup.flags.has(kExe));
    REQUIRE(setup.store.games().size() == 1);
    CHECK(setup.store.games()[0].options.scalingFlagAdded);
    CHECK(fixScaling(setup.store, unsavedRow(), setup.flags) == ActionResult::Done);
    CHECK(setup.store.games()[0].options.scalingFlagAdded);

    CHECK(removeGame(setup.store, kExe, setup.flags) == ActionResult::Done);
    CHECK_FALSE(setup.flags.has(kExe));
    CHECK(setup.store.games().empty());
}

TEST_CASE("fix scaling: a flag that was there stays there") {
    Setup setup;
    REQUIRE(setup.flags.add(kExe) == 0);
    CHECK(fixScaling(setup.store, unsavedRow(), setup.flags) == ActionResult::Done);
    CHECK_FALSE(setup.store.games()[0].options.scalingFlagAdded);
    CHECK(removeGame(setup.store, kExe, setup.flags) == ActionResult::Done);
    CHECK(setup.flags.has(kExe));
}

TEST_CASE("fix scaling: no flag is left behind if saving fails") {
    Setup setup;
    setup.blockSaving();
    CHECK(fixScaling(setup.store, unsavedRow(), setup.flags) == ActionResult::NotSaved);
    CHECK_FALSE(setup.flags.has(kExe));
}

TEST_CASE("remove game: the flag stays if the game does") {
    Setup setup;
    REQUIRE(fixScaling(setup.store, unsavedRow(), setup.flags) == ActionResult::Done);
    setup.blockSaving();
    CHECK(removeGame(setup.store, kExe, setup.flags) == ActionResult::NotSaved);
    CHECK(setup.flags.has(kExe));
}

TEST_CASE("move game: its settings come along") {
    Setup setup;
    const std::wstring old = L"D:\\Games\\Alpha-Old\\bin\\a.exe";
    const std::wstring now = L"E:\\More\\Alpha\\bin\\a.exe";
    REQUIRE(setup.store.upsert({old, L"Alpha-Old", Engine::Unity, kMonitor, {.keepRunning = true}, 7, L"x.png"}));
    CHECK(gz::moveGame(setup.store, old, now, setup.flags) == ActionResult::Done);
    REQUIRE(setup.store.games().size() == 1);
    const GameProfile& game = setup.store.games()[0];
    CHECK(game.exePath == now);
    CHECK(game.name == L"Alpha");  // It was that of the folder.
    CHECK(game.options.keepRunning);
    CHECK(game.played == 7);
    CHECK(game.picture == L"x.png");
    CHECK_FALSE(setup.flags.has(now));
    CHECK(gz::moveGame(setup.store, old, now, setup.flags) == ActionResult::NotSaved);

    // Any other name stays, and what unpauz0r has set for the file goes from one to the other.
    REQUIRE(setup.store.upsert({kExe, L"Own name", Engine::Unity, kMonitor, {.scalingFlagAdded = true}}));
    REQUIRE(setup.flags.add(kExe) == 0);
    CHECK(gz::moveGame(setup.store, kExe, L"D:\\New\\a.exe", setup.flags) == ActionResult::Done);
    CHECK_FALSE(setup.flags.has(kExe));
    CHECK(setup.flags.has(L"D:\\New\\a.exe"));
    CHECK(setup.store.games()[1].name == L"Own name");
    CHECK(setup.store.games()[1].options.scalingFlagAdded);
    setup.flags.remove(L"D:\\New\\a.exe");
}

TEST_CASE("picture of a game: a copy that goes with it") {
    namespace fs = std::filesystem;
    Setup setup;
    const fs::path folder = setup.dir.path() / L"pictures";
    const auto kept = [&] {
        std::error_code error;
        return std::distance(fs::directory_iterator(folder, error), fs::directory_iterator());
    };
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    const std::wstring program = std::wstring(system) + L"\\cmd.exe";
    REQUIRE(setup.store.upsert({kExe, L"Alpha"}));
    CHECK_FALSE(gz::choosePicture(setup.store, kExe, folder, L"C:\\none.png"));
    CHECK(setup.store.games()[0].picture.empty());
    REQUIRE(gz::choosePicture(setup.store, kExe, folder, program));
    const std::wstring first = setup.store.games()[0].picture;
    CHECK(fs::is_regular_file(gz::pictureFile(folder, first)));
    REQUIRE(gz::choosePicture(setup.store, kExe, folder, program));
    CHECK(setup.store.games()[0].picture != first);  // So that nobody shows the old one.
    CHECK(kept() == 1);
    SUBCASE("dropped") { CHECK(gz::dropPicture(setup.store, kExe, folder)); }
    SUBCASE("changed for the icon") {
        CHECK(gz::dropPicture(setup.store, kExe, folder, true));
        CHECK(setup.store.games()[0].picture == gz::kIconOnly);
        CHECK(gz::pictureFile(folder, gz::kIconOnly).empty());
    }
    SUBCASE("removed with the game") {
        CHECK(removeGame(setup.store, kExe, setup.flags, folder) == ActionResult::Done);
    }
    CHECK(kept() == 0);
}

// games.json can be changed by any program, and unpauz0r may run as administrator.
TEST_CASE("picture of a game: only a plain name in its folder counts") {
    const std::filesystem::path folder = L"C:\\data\\pictures";
    CHECK(gz::pictureFile(folder, L"1a2b.png") == folder / L"1a2b.png");
    for (const wchar_t* const bad : {L"", L"..", L"..\\a.png", L"C:\\Windows\\a.png", L"a/b.png", L"a.png:x.png",
                                     L"C:a.png", L"a.exe", L".png"}) {
        CAPTURE(bad);
        CHECK(gz::pictureFile(folder, bad).empty());
    }
}

TEST_CASE("move game: to the same file, nothing is lost") {
    Setup setup;
    REQUIRE(setup.store.upsert({kExe, L"Alpha", Engine::Unity, kMonitor, {.scalingFlagAdded = true, .antiCheatAccepted = true}}));
    REQUIRE(setup.flags.add(kExe) == 0);
    std::wstring same = kExe;
    REQUIRE(CharUpperW(same.data()) != nullptr);
    CHECK(gz::moveGame(setup.store, kExe, same, setup.flags) == ActionResult::Done);
    CHECK(setup.flags.has(kExe));
    CHECK(setup.store.games()[0].exePath == same);
    CHECK(setup.store.games()[0].options.scalingFlagAdded);
    CHECK(setup.store.games()[0].options.antiCheatAccepted);
    setup.flags.remove(kExe);
}

TEST_CASE("move game: what was accepted for one game is not for another that is only called the same") {
    Setup setup;
    const auto accepted = [&](const wchar_t* to) {
        const std::wstring old = L"C:\\A\\bin\\game.exe";
        REQUIRE(setup.store.upsert({old, L"A", Engine::Unity, kMonitor, {.antiCheatAccepted = true}}));
        REQUIRE(gz::moveGame(setup.store, old, to, setup.flags) == ActionResult::Done);
        const bool result = setup.store.games()[0].options.antiCheatAccepted;
        setup.store.remove(to);
        return result;
    };
    CHECK(accepted(L"D:\\A\\bin\\game.exe"));
    CHECK_FALSE(accepted(L"D:\\B\\game.exe"));
}

// Else a program without rights could have an administrator delete files elsewhere.
TEST_CASE("picture of a game: a folder that leads elsewhere is not used") {
    namespace fs = std::filesystem;
    Setup setup;
    const fs::path real = setup.dir.path() / L"elsewhere";
    const fs::path folder = setup.dir.path() / L"pictures";
    fs::create_directory(real);
    std::ofstream(real / L"logo.png") << "x";
    REQUIRE(_wsystem((L"mklink /J \"" + folder.native() + L"\" \"" + real.native() + L"\" >nul").c_str()) == 0);
    REQUIRE(setup.store.upsert({.exePath = kExe, .name = L"Alpha", .picture = L"logo.png"}));
    CHECK(gz::dropPicture(setup.store, kExe, folder));
    CHECK(fs::exists(real / L"logo.png"));
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    CHECK_FALSE(gz::choosePicture(setup.store, kExe, folder, std::wstring(system) + L"\\cmd.exe"));
    CHECK(std::distance(fs::directory_iterator(real), {}) == 1);
    fs::remove(folder);
}
