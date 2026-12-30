#include "core/journal.h"

#include "temp_dir.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

using gz::Journal;
using gz::JournalData;
using gz::JournalWindow;

namespace fs = std::filesystem;

namespace {

JournalWindow makeWindow() {
    JournalWindow window;
    window.exePath = L"D:\\Spel\\Åäö\\game.exe";
    window.process = {4242, 0x01DA77AA12345678ULL};
    window.hwnd = 0xFFFFFFFF80010203ULL;
    window.original.style = static_cast<LONG_PTR>(0x970B0000);
    window.original.exStyle = 0x40110;
    window.original.placement = {sizeof(WINDOWPLACEMENT), WPF_RESTORETOMAXIMIZED,
                                 SW_SHOWMAXIMIZED, {-1, -2}, {-3, 4}, {-1928, 5, 6, 7}};
    window.original.bounds = {-8, -31, 1928, 1088};
    return window;
}

std::string readBytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void writeBytes(const fs::path& path, const std::string& bytes) {
    std::ofstream(path, std::ios::binary) << bytes;
}

}  // namespace

TEST_CASE("journal: every field comes back") {
    const TempDir dir;
    const fs::path data = dir.path() / L"new folder";
    JournalData saved;
    saved.windows = {makeWindow(), {}};
    SUBCASE("controller") { saved.controller = true; }
    SUBCASE("mouse") { saved.mouse = true; }
    REQUIRE(Journal(data).save(saved));

    const JournalData loaded = Journal(data).load();
    CHECK(loaded.controller == saved.controller);
    CHECK(loaded.mouse == saved.mouse);
    REQUIRE(loaded.windows.size() == 2);
    const JournalWindow& a = loaded.windows[0];
    const JournalWindow b = makeWindow();
    CHECK(a.exePath == b.exePath);
    CHECK(a.process == b.process);
    CHECK(a.hwnd == b.hwnd);
    CHECK(a.original.style == b.original.style);
    CHECK(a.original.exStyle == b.original.exStyle);
    CHECK(EqualRect(&a.original.bounds, &b.original.bounds));
    const WINDOWPLACEMENT& p = a.original.placement;
    CHECK(p.length == sizeof(WINDOWPLACEMENT));
    CHECK(p.flags == WPF_RESTORETOMAXIMIZED);
    CHECK(p.showCmd == SW_SHOWMAXIMIZED);
    CHECK(p.ptMinPosition.x == -1);
    CHECK(p.ptMinPosition.y == -2);
    CHECK(p.ptMaxPosition.x == -3);
    CHECK(p.ptMaxPosition.y == 4);
    CHECK(EqualRect(&p.rcNormalPosition, &b.original.placement.rcNormalPosition));
}

TEST_CASE("journal: no file without anything to undo") {
    const TempDir dir;
    const fs::path file = dir.path() / L"restore.json";
    Journal journal(dir.path());
    CHECK(journal.load().empty());
    CHECK(journal.save({}));
    CHECK_FALSE(fs::exists(file));
    CHECK(journal.save({.controller = true}));
    CHECK(fs::exists(file));
    CHECK(journal.save({}));
    CHECK_FALSE(fs::exists(file));
    CHECK(fs::is_empty(dir.path()));
}

TEST_CASE("journal: a damaged file is set aside") {
    const std::string bad[] = {
        "", "{oops", "[]", R"({"version":1})", R"({"version":2,"windows":[]})",
        R"({"version":1,"controller":true,"mouse":false,"windows":[{}]})",
        R"({"version":1,"controller":1,"mouse":false,"windows":[]})",
    };
    for (const std::string& text : bad) {
        CAPTURE(text);
        const TempDir dir;
        const fs::path file = dir.path() / L"restore.json";
        writeBytes(file, text);
        Journal journal(dir.path());
        CHECK(journal.load().empty());
        CHECK_FALSE(fs::exists(file));
        const fs::directory_iterator files(dir.path());
        REQUIRE(std::distance(files, {}) == 1);
        CHECK(readBytes(fs::directory_iterator(dir.path())->path()) == text);
        CHECK(journal.save({.mouse = true}));
        CHECK(journal.load().mouse);
    }
}

TEST_CASE("journal: numbers that do not fit are damage") {
    const TempDir dir;
    const fs::path file = dir.path() / L"restore.json";
    REQUIRE(Journal(dir.path()).save({.windows = {makeWindow()}}));
    std::string text = readBytes(file);
    const size_t at = text.find("-1928");
    REQUIRE(at != std::string::npos);
    writeBytes(file, text.replace(at, 5, "-99999999999"));
    CHECK(Journal(dir.path()).load().empty());
}

TEST_CASE("journal: a write that fails is told and changes nothing") {
    const TempDir dir;
    Journal journal(dir.path());
    REQUIRE(journal.save({.controller = true}));
    const fs::path blocker = dir.path() / L"restore.json.tmp";
    fs::create_directory(blocker);
    CHECK_FALSE(journal.save({.mouse = true}));
    CHECK(journal.load().controller);
    // It is not taken for saved, either.
    fs::remove(blocker);
    CHECK(journal.save({.mouse = true}));
    CHECK(journal.load().mouse);
}

TEST_CASE("journal: sound") {
    const TempDir dir;
    gz::JournalData data;
    data.sound = {{L"C:\\Åäö\\a.exe", L"{0.0.0}.{tv}", {L"tv", L"pc"}}, {L"C:\\b.exe", L"", {L"pc"}}};
    CHECK_FALSE(data.empty());
    REQUIRE(gz::Journal(dir.path()).save(data));
    CHECK(gz::Journal(dir.path()).load().sound == data.sound);
}

TEST_CASE("journal: one from before there was sound") {
    const TempDir dir;
    std::ofstream(dir.path() / L"restore.json")
        << R"({"version":1,"controller":true,"mouse":false,"windows":[]})";
    const gz::JournalData data = gz::Journal(dir.path()).load();
    CHECK(data.controller);
    CHECK(data.sound.empty());
}

TEST_CASE("journal: sound as it was written before mute was kept for each output") {
    const TempDir dir;
    std::ofstream(dir.path() / L"restore.json")
        << R"({"version":1,"controller":false,"mouse":false,"windows":[],"sound":[)"
           R"({"exePath":"C:\\a.exe","output":"tv","muted":false},)"
           R"({"exePath":"C:\\b.exe","output":"tv","muted":true},)"
           R"({"exePath":"C:\\c.exe","output":"","muted":true}]})";
    const std::vector<gz::JournalSound> expected{
        {L"C:\\a.exe", L"tv", {}}, {L"C:\\b.exe", L"tv", {L"tv"}}, {L"C:\\c.exe", L"", {}}};
    CHECK(gz::Journal(dir.path()).load().sound == expected);
}
