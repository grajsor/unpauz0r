#include "app/game_files.h"

#include "temp_dir.h"

#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>

using namespace std::chrono_literals;
using gz::GameFiles;
namespace fs = std::filesystem;

namespace {

void put(const fs::path& file) {
    fs::create_directories(file.parent_path());
    std::ofstream(file) << "x";
}

}  // namespace

TEST_CASE("game files: a game that has moved is noticed, but the disk is mostly left alone") {
    const TempDir dir;
    const fs::path old = dir.path() / L"Old" / L"a.exe";
    const fs::path now = dir.path() / L"New" / L"a.exe";
    put(old);
    gz::Steam steam{fs::path()};
    GameFiles files;
    const auto start = GameFiles::Clock::now();
    const auto look = [&](std::chrono::seconds after, bool isShown,
                          const std::vector<gz::GameProfile>& saved = {}) {
        return files.look(old.native(), {}, steam, {.saved = saved, .isShown = isShown}, start + after);
    };
    CHECK_FALSE(look(0s, false).isGone);
    fs::rename(old.parent_path(), now.parent_path());
    CHECK_FALSE(look(600s, false).isGone);  // Not looked at, or the drive would never sleep.
    CHECK(look(600s, true).isGone);
    CHECK(look(601s, true).movedTo == now.native());
    CHECK(look(620s, true, {{.exePath = now.native()}}).movedTo.empty());
    fs::rename(now.parent_path(), old.parent_path());
    CHECK_FALSE(look(640s, false).isGone);  // It is back, which is looked for.
    CHECK(look(640s, false).movedTo.empty());
}

TEST_CASE("game files: one that runs is there") {
    gz::Steam steam{fs::path()};
    GameFiles files;
    const auto now = GameFiles::Clock::now();
    CHECK(files.look(L"C:\\no\\a.exe", {}, steam, {}, now).isGone);
    CHECK_FALSE(files.look(L"C:\\no\\a.exe", {}, steam, {.isRunning = true}, now).isGone);
}

TEST_CASE("game files: the cover of Steam, also if it comes later") {
    const TempDir dir;
    gz::Steam steam(dir.path());
    GameFiles files;
    const auto now = GameFiles::Clock::now();
    const gz::SteamLookup game{.match = gz::SteamMatch::Found, .appId = 7};
    const auto cover = [&](std::chrono::seconds after) {
        return files.look(L"C:\\a.exe", game, steam, {.isRunning = true}, now + after).cover;
    };
    CHECK(cover(0s).empty());
    const fs::path file = dir.path() / L"appcache" / L"librarycache" / L"7" / L"library_600x900.jpg";
    put(file);
    CHECK(cover(5s).empty());
    const std::wstring first = cover(61s);
    CHECK(first.starts_with(file.native() + L"?"));
    fs::last_write_time(file, fs::last_write_time(file) + 5s);
    CHECK(cover(100s) == first);
    CHECK(cover(130s) != first);  // Another picture under the same name.
}

TEST_CASE("game files: a lost game is only searched for while the user looks at it") {
    const TempDir dir;
    const fs::path now = dir.path() / L"New" / L"a.exe";
    put(now);
    gz::Steam steam{fs::path()};
    GameFiles files;
    const auto start = GameFiles::Clock::now();
    const auto look = [&](std::chrono::seconds after, bool isShown) {
        return files.look((dir.path() / L"Old" / L"a.exe").native(), {}, steam, {.isShown = isShown},
                          start + after);
    };
    CHECK(look(0s, false).isGone);
    CHECK(look(20s, false).movedTo.empty());
    CHECK(look(21s, true).movedTo == now.native());
}
