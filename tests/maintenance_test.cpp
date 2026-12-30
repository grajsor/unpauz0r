#include "app/maintenance.h"
#include "core/store.h"
#include "temp_dir.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <string>

using namespace gz;
namespace fs = std::filesystem;

namespace {

struct TestKey {
    ~TestKey() { RegDeleteTreeW(HKEY_CURRENT_USER, name.c_str()); }
    const std::wstring name =
        L"Software\\unpauz0r-test-maintenance-" + std::to_wstring(GetCurrentProcessId());
};

void touch(const fs::path& file) {
    std::ofstream(file) << "x";
    REQUIRE(fs::exists(file));
}

}  // namespace

TEST_CASE("maintenance: an installed unpauz0r has its log in the data folder") {
    const std::vector<fs::path> programs{L"C:\\Program Files", L"C:\\Program Files (x86)"};
    const fs::path data = L"C:\\Users\\Å\\AppData\\Local\\unpauz0r";
    CHECK(logFolder(L"C:\\Program Files\\unpauz0r\\unpauz0r.exe", programs, data) == data);
    CHECK(logFolder(L"c:\\PROGRAM FILES\\unpauz0r\\unpauz0r.exe", programs, data) == data);
    CHECK(logFolder(L"C:\\Program Files (x86)\\a\\b\\unpauz0r.exe", programs, data) == data);
    CHECK(logFolder(L"D:\\Tools\\unpauz0r.exe", programs, data) == L"D:\\Tools");
    CHECK(logFolder(L"C:\\Program Files Not\\unpauz0r.exe", programs, data) ==
          L"C:\\Program Files Not");
    CHECK(logFolder(L"D:\\Tools\\unpauz0r.exe", {}, data) == L"D:\\Tools");

    const std::vector<fs::path> real = programFolders();
    REQUIRE_FALSE(real.empty());
    for (const fs::path& folder : real) {
        CHECK(fs::is_directory(folder));
    }
}

TEST_CASE("maintenance: the start entry goes only if it is for this exe") {
    const TestKey key;
    // The name is that of no scheduled task, and none is made here.
    AutostartEntry entry(key.name, key.name, L"--tray");
    REQUIRE(entry.apply(Autostart::RunKey, L"D:\\Other\\unpauz0r.exe") == 0);
    CHECK(removeAutostart(entry, L"C:\\Here\\unpauz0r.exe") == 0);
    CHECK(entry.current(L"D:\\Other\\unpauz0r.exe") == Autostart::RunKey);
    CHECK(removeAutostart(entry, L"D:\\Other\\unpauz0r.exe") == 0);
    CHECK(entry.current(L"D:\\Other\\unpauz0r.exe") == Autostart::Off);
    CHECK(removeAutostart(entry, L"D:\\Other\\unpauz0r.exe") == 0);
}

TEST_CASE("maintenance: forgets all that is unpauz0r's, and nothing else") {
    const TestKey key;
    CompatFlags flags(key.name);
    const TempDir dir;
    const fs::path data = dir.path() / L"data";
    fs::create_directory(data);
    const std::wstring ours = L"C:\\Games\\ours.exe";
    const std::wstring theirs = L"C:\\Games\\theirs.exe";
    {
        Store store(data);
        store.load();
        GameProfile game;
        game.exePath = ours;
        game.options.scalingFlagAdded = true;
        REQUIRE(store.upsert(game));
        game.exePath = theirs;
        game.options.scalingFlagAdded = false;
        REQUIRE(store.upsert(game));
        REQUIRE(store.setSettings({}));
    }
    REQUIRE(flags.add(ours) == 0);
    REQUIRE(flags.add(theirs) == 0);
    for (const wchar_t* name : {L"restore.json", L"debug.log", L"debug.old.log", L"games.json.tmp",
                                L"games.json.corrupt-20261227-120000"}) {
        touch(data / name);
    }
    fs::create_directory(data / L"pictures");
    touch(data / L"pictures" / L"1a.png");
    touch(data / L"pictures" / L"2b.png");
    {
        gz::Store store(data);
        store.load();
        REQUIRE(store.upsert({.exePath = L"C:\\with picture.exe", .picture = L"1a.png"}));
    }
    SUBCASE("with the folder") {
        CHECK(forgetEverything(data, flags));
        CHECK_FALSE(fs::exists(data));
    }
    SUBCASE("without what the user has put there") {
        touch(data / L"my notes.txt");
        CHECK(forgetEverything(data, flags));
        CHECK(std::distance(fs::directory_iterator(data), {}) == 1);
        CHECK(fs::exists(data / L"my notes.txt"));
    }
    SUBCASE("and tells if something is in use") {
        std::ofstream log(data / L"debug.log");
        const HANDLE held = CreateFileW((data / L"games.json").c_str(), GENERIC_READ, FILE_SHARE_READ,
                                        nullptr, OPEN_EXISTING, 0, nullptr);
        REQUIRE(held != INVALID_HANDLE_VALUE);
        CHECK_FALSE(forgetEverything(data, flags));
        CloseHandle(held);
    }
    CHECK_FALSE(flags.has(ours));
    CHECK(flags.has(theirs));
}

TEST_CASE("maintenance: nothing to forget") {
    const TestKey key;
    CompatFlags flags(key.name);
    const TempDir dir;
    CHECK(forgetEverything(dir.path() / L"never there", flags));
    CHECK(forgetEverything({}, flags));
}

TEST_CASE("maintenance: takes over the data from before the app had its name") {
    const TempDir dir;
    const fs::path old = dir.path() / L"old";
    const fs::path now = dir.path() / L"now";
    const auto write = [](const fs::path& file, const char* text) {
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    };
    const auto read = [](const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    SUBCASE("nothing to take over") {
        CHECK(gz::adoptOldData(old, now, false) == now);
        CHECK_FALSE(fs::exists(now));
    }
    SUBCASE("moves all of it") {
        write(old / L"games.json", "games");
        write(old / L"restore.json", "restore");
        CHECK(gz::adoptOldData(old, now, false) == now);
        CHECK(read(now / L"games.json") == "games");
        CHECK(read(now / L"restore.json") == "restore");
        CHECK_FALSE(fs::exists(old));
    }
    SUBCASE("never over newer data") {
        write(old / L"games.json", "old");
        write(now / L"games.json", "new");
        CHECK(gz::adoptOldData(old, now, false) == now);
        CHECK(read(now / L"games.json") == "new");
        CHECK(read(old / L"games.json") == "old");
    }
    SUBCASE("not while the old app runs") {
        write(old / L"games.json", "old");
        CHECK(gz::adoptOldData(old, now, true) == old);
        CHECK_FALSE(fs::exists(now));
        CHECK(gz::adoptOldData(old, now, false) == now);
    }
    SUBCASE("not while something has a file open") {
        write(old / L"games.json", "old");
        const HANDLE open = CreateFileW((old / L"games.json").c_str(), GENERIC_READ, FILE_SHARE_READ,
                                        nullptr, OPEN_EXISTING, 0, nullptr);
        REQUIRE(open != INVALID_HANDLE_VALUE);
        CHECK(gz::adoptOldData(old, now, false) == old);
        CHECK(read(old / L"games.json") == "old");
        CloseHandle(open);
        CHECK(gz::adoptOldData(old, now, false) == now);
    }
    SUBCASE("an empty folder is no newer data") {
        write(old / L"games.json", "old");
        fs::create_directories(now);
        CHECK(gz::adoptOldData(old, now, false) == now);
        CHECK(read(now / L"games.json") == "old");
    }
    SUBCASE("Windows cannot tell where") { CHECK(gz::adoptOldData({}, {}, false).empty()); }
}
