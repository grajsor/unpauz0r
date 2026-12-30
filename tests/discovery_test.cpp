#include "core/discovery.h"

#include "core/game_path.h"
#include "temp_dir.h"

#include <doctest/doctest.h>
#include <dwmapi.h>
#include <sddl.h>
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using gz::Decision;
using gz::Discovery;
using gz::Engine;
using gz::enumerateAppWindows;
using gz::GameProfile;
using gz::Reason;
using gz::RunningGame;
using gz::SkipReason;
using gz::WindowInfo;

namespace fs = std::filesystem;

namespace {

// Written out here rather than taken from the app, so that a fault there cannot hide itself.
std::wstring ownExe() {
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    REQUIRE(!path.empty());
    return path;
}

std::wstring windowsFolder() {
    wchar_t folder[MAX_PATH] = {};
    REQUIRE(GetSystemWindowsDirectoryW(folder, MAX_PATH) > 0);
    return folder;
}

WindowInfo makeWindow(std::wstring exePath, uintptr_t handle = 1, DWORD pid = 100) {
    return {reinterpret_cast<HWND>(handle), pid, std::move(exePath), L"Title"};
}

GameProfile makeSaved(std::wstring exePath) {
    return {std::move(exePath), L"Saved name", Engine::Unknown, std::nullopt};
}

std::wstring makeFile(const fs::path& path) {
    fs::create_directories(longPath(path.parent_path()));
    std::ofstream out(longPath(path), std::ios::binary);
    out << "fake";
    REQUIRE(out.good());
    return path.native();
}

std::wstring makePath400(std::wstring path) {
    while (path.size() < 300) {
        path += L"\\" + std::wstring(50, L'd');
    }
    path += L"\\";
    path += std::wstring(400 - path.size() - 4, L'g') + L".exe";
    return path;
}

// A file with a FileDescription, see add_described() in CMakeLists.txt.
std::wstring makeDescribedExe(const fs::path& path, const wchar_t* name) {
    const fs::path described =
        fs::path(ownExe()).parent_path() / L"described" / (std::wstring(name) + L".dll");
    fs::copy_file(described, path, fs::copy_options::overwrite_existing);
    return path.native();
}

class TestWindow {
public:
    explicit TestWindow(const wchar_t* title, DWORD exStyle = 0, HWND owner = nullptr,
                        bool visible = true)
        : hwnd_(CreateWindowExW(exStyle | WS_EX_NOACTIVATE, L"STATIC", title, WS_POPUP, -32000,
                                -32000, 10, 10, owner, nullptr, nullptr, nullptr)) {
        REQUIRE(hwnd_ != nullptr);
        if (visible) {
            ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
        }
    }
    ~TestWindow() { DestroyWindow(hwnd_); }
    TestWindow(const TestWindow&) = delete;
    TestWindow& operator=(const TestWindow&) = delete;

    HWND get() const { return hwnd_; }

private:
    HWND hwnd_;
};

bool isListed(const std::vector<WindowInfo>& windows, const TestWindow& window) {
    return std::ranges::any_of(
        windows, [&](const WindowInfo& info) { return info.hwnd == window.get(); });
}

// This test program, started again from `exe` to run only the "helper process" case below.
class HelperProcess {
public:
    explicit HelperProcess(const std::wstring& exe, SECURITY_ATTRIBUTES* security = nullptr) {
        std::wstring command = L"helper --no-skip --test-case=\"helper process\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        REQUIRE(CreateProcessW(exe.c_str(), command.data(), security, nullptr, FALSE,
                               CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info_));
    }
    ~HelperProcess() {
        TerminateProcess(info_.hProcess, 0);
        WaitForSingleObject(info_.hProcess, 10000);
        CloseHandle(info_.hThread);
        CloseHandle(info_.hProcess);
    }
    HelperProcess(const HelperProcess&) = delete;
    HelperProcess& operator=(const HelperProcess&) = delete;

    DWORD pid() const { return info_.dwProcessId; }

private:
    PROCESS_INFORMATION info_{};
};

}  // namespace

TEST_CASE("select: Steam game is kept and named after its folder") {
    const std::vector<RunningGame> games = Discovery().select(
        {makeWindow(L"D:\\SteamLibrary\\steamapps\\common\\My Game\\bin\\win64\\g.exe", 7, 42)}, {},
        false);
    REQUIRE(games.size() == 1);
    CHECK(games[0].exePath == L"D:\\SteamLibrary\\steamapps\\common\\My Game\\bin\\win64\\g.exe");
    CHECK(games[0].name == L"My Game");
    CHECK(games[0].engine == Engine::Unknown);
    CHECK(games[0].pid == 42);
    CHECK(games[0].hwnd == reinterpret_cast<HWND>(7));
}

TEST_CASE("select: store folders") {
    const std::wstring kept[] = {
        L"C:\\Steam\\steamapps\\common\\A\\game.exe", L"C:\\Program Files\\Epic Games\\A\\game.exe",
        L"C:\\GOG Games\\A\\game.exe",                L"C:\\XboxGames\\A\\Content\\game.exe",
        L"c:/steam/STEAMAPPS/Common/A/game.exe",      L"\\\\?\\C:\\epic games\\A\\game.exe",
    };
    for (const std::wstring& path : kept) {
        CAPTURE(path);
        CHECK(Discovery().select({makeWindow(path)}, {}, false).size() == 1);
    }
    const std::wstring dropped[] = {
        L"C:\\My Epic Games\\A\\game.exe",
        L"C:\\GOG Games 2\\A\\game.exe",
        L"C:\\XboxGames.exe",
        L"C:\\steamapps\\commonly\\A\\game.exe",
        L"C:\\XboxGames\\..\\A\\game.exe",
    };
    for (const std::wstring& path : dropped) {
        CAPTURE(path);
        CHECK(Discovery().select({makeWindow(path)}, {}, false).empty());
    }
}

TEST_CASE("select: the Epic launcher needs showAll or to be saved") {
    const TempDir dir;
    const std::wstring launcher =
        L"C:\\Program Files (x86)\\Epic Games\\Launcher\\Portal\\Binaries\\Win64\\E.exe";
    // The launcher is made with a game engine itself.
    makeFile(dir.path() / L"epic games\\LAUNCHER\\UnityPlayer.dll");
    const std::wstring withEngine = makeFile(dir.path() / L"epic games\\LAUNCHER\\E.exe");
    for (const std::wstring& path : {launcher, withEngine}) {
        CAPTURE(path);
        CHECK(Discovery().select({makeWindow(path)}, {}, false).empty());
        CHECK(Discovery().select({makeWindow(path)}, {makeSaved(path)}, false).size() == 1);
        CHECK(Discovery().select({makeWindow(path)}, {}, true).size() == 1);
    }
    CHECK(Discovery()
              .select({makeWindow(L"C:\\Epic Games\\Launcher Game\\game.exe")}, {}, false)
              .size() == 1);
}

TEST_CASE("select: exe directly in steamapps\\common is named after its file") {
    const std::vector<RunningGame> games =
        Discovery().select({makeWindow(L"C:\\steamapps\\common\\Loose.exe")}, {}, false);
    REQUIRE(games.size() == 1);
    CHECK(games[0].name == L"Loose");
}

TEST_CASE("select: the Windows folder is always dropped") {
    const std::wstring notepad = windowsFolder() + L"\\System32\\notepad.exe";
    std::wstring upper = notepad;
    CharUpperW(upper.data());
    std::wstring slashes = notepad;
    std::ranges::replace(slashes, L'\\', L'/');
    for (const std::wstring& path : {notepad, upper, slashes, L"\\\\?\\" + notepad,
                                     windowsFolder() + L"\\explorer.exe"}) {
        CAPTURE(path);
        CHECK(Discovery().select({makeWindow(path)}, {makeSaved(path)}, true).empty());
    }
}

TEST_CASE("select: a folder whose name starts like the Windows folder is not dropped") {
    const std::wstring path = windowsFolder() + L"Games\\game.exe";
    CHECK(Discovery().select({makeWindow(path)}, {}, true).size() == 1);
}

TEST_CASE("select: this app is always dropped") {
    std::wstring own = ownExe();
    CHECK(Discovery().select({makeWindow(own)}, {makeSaved(own)}, true).empty());
    CharUpperW(own.data());
    CHECK(Discovery().select({makeWindow(own)}, {makeSaved(own)}, true).empty());
}

TEST_CASE("select: unknown app needs showAll or to be saved") {
    const TempDir dir;
    const std::wstring exe = makeFile(dir.path() / L"Some App.exe");
    std::wstring otherForm = L"\\\\?\\" + exe;
    CharUpperW(otherForm.data());

    Discovery discovery;
    CHECK(discovery.select({makeWindow(exe)}, {}, false).empty());
    CHECK(discovery.select({makeWindow(exe)}, {makeSaved(L"C:\\Other.exe")}, false).empty());
    const std::vector<RunningGame> shown = discovery.select({makeWindow(exe)}, {}, true);
    REQUIRE(shown.size() == 1);
    CHECK(shown[0].name == L"Some App");
    CHECK(shown[0].engine == Engine::Unknown);
    CHECK(discovery.select({makeWindow(exe)}, {makeSaved(otherForm)}, false).size() == 1);
}

TEST_CASE("select: known engine is enough") {
    const TempDir dir;
    makeFile(dir.path() / L"UnityPlayer.dll");
    const std::vector<RunningGame> games =
        Discovery().select({makeWindow(makeFile(dir.path() / L"Game.exe"))}, {}, false);
    REQUIRE(games.size() == 1);
    CHECK(games[0].engine == Engine::Unity);
    CHECK(games[0].name == L"Game");
}

TEST_CASE("select: SDL2 alone is not enough") {
    const TempDir dir;
    makeFile(dir.path() / L"SDL2.dll");
    const std::wstring exe = makeFile(dir.path() / L"app.exe");
    makeFile(dir.path() / L"GOG Games\\SDL2.dll");
    const std::wstring inStore = makeFile(dir.path() / L"GOG Games\\app.exe");

    Discovery discovery;
    CHECK(discovery.select({makeWindow(exe)}, {}, false).empty());
    for (const std::vector<RunningGame>& games :
         {discovery.select({makeWindow(exe)}, {makeSaved(exe)}, false),
          discovery.select({makeWindow(exe)}, {}, true),
          discovery.select({makeWindow(inStore)}, {}, false)}) {
        REQUIRE(games.size() == 1);
        CHECK(games[0].engine == Engine::Sdl2);
    }
}

TEST_CASE("select: several windows of one exe give one entry, with the first window") {
    const std::vector<RunningGame> games = Discovery().select(
        {makeWindow(L"C:\\GOG Games\\B\\b.exe", 3, 30),
         makeWindow(L"C:\\GOG Games\\A\\a.exe", 2, 20),
         makeWindow(L"\\\\?\\c:\\gog games\\a\\A.EXE", 1, 10)},
        {}, false);
    REQUIRE(games.size() == 2);
    CHECK(games[0].hwnd == reinterpret_cast<HWND>(3));
    CHECK(games[1].hwnd == reinterpret_cast<HWND>(2));
    CHECK(games[1].pid == 20);
    CHECK(games[1].exePath == L"C:\\GOG Games\\A\\a.exe");
}

TEST_CASE("select: vanished and odd paths do not throw") {
    const TempDir dir;
    Discovery discovery;
    std::vector<RunningGame> games;
    const std::wstring gone = dir.path() / L"gone" / L"Gone.exe";
    CHECK_NOTHROW(games = discovery.select({makeWindow(gone)}, {}, true));
    REQUIRE(games.size() == 1);
    CHECK(games[0].name == L"Gone");
    CHECK(games[0].engine == Engine::Unknown);

    CHECK_NOTHROW(games = discovery.select({makeWindow(L"")}, {makeSaved(L"")}, true));
    CHECK(games.empty());
    CHECK_NOTHROW(discovery.select({makeWindow(L"C:\\bad<>|?*\\\xD800.exe"), makeWindow(L"C:\\")},
                                   {}, true));
}

TEST_CASE("select: 400-character path is kept") {
    const TempDir dir;
    const std::wstring exe = makePath400(dir.path().native());
    REQUIRE(exe.size() == 400);
    makeFile(exe);
    makeFile(fs::path(exe).parent_path() / L"UnityPlayer.dll");
    const std::vector<RunningGame> games = Discovery().select({makeWindow(exe)}, {}, false);
    REQUIRE(games.size() == 1);
    CHECK(games[0].exePath == exe);
    CHECK(games[0].engine == Engine::Unity);
}

TEST_CASE("select: the engine is remembered") {
    const TempDir dir;
    const fs::path marker = makeFile(dir.path() / L"UnityPlayer.dll");
    const std::wstring exe = makeFile(dir.path() / L"Game.exe");
    Discovery discovery;
    REQUIRE(discovery.select({makeWindow(exe)}, {}, false).size() == 1);
    REQUIRE(fs::remove(marker));
    CHECK(discovery.select({makeWindow(exe)}, {}, false).size() == 1);
    CHECK(Discovery().select({makeWindow(exe)}, {}, false).empty());
}

TEST_CASE("select: the name is remembered") {
    const TempDir dir;
    const std::wstring exe = makeDescribedExe(dir.path() / L"Game.exe", L"first");
    Discovery discovery;
    const std::vector<RunningGame> before = discovery.select({makeWindow(exe)}, {}, true);
    REQUIRE(before.size() == 1);
    REQUIRE(before[0].name == L"First Name");

    makeFile(exe);
    const std::vector<RunningGame> after = discovery.select({makeWindow(exe)}, {}, true);
    REQUIRE(after.size() == 1);
    CHECK(after[0].name == L"First Name");
    const std::vector<RunningGame> fresh = Discovery().select({makeWindow(exe)}, {}, true);
    REQUIRE(fresh.size() == 1);
    CHECK(fresh[0].name == L"Game");
}

TEST_CASE("select: an exe that was missing is looked at again") {
    const TempDir dir;
    makeFile(dir.path() / L"UnityPlayer.dll");
    const fs::path exe = dir.path() / L"Game.exe";
    Discovery discovery;
    const std::vector<RunningGame> before = discovery.select({makeWindow(exe)}, {}, true);
    REQUIRE(before.size() == 1);
    CHECK(before[0].engine == Engine::Unknown);
    CHECK(before[0].name == L"Game");

    makeDescribedExe(exe, L"real");
    const std::vector<RunningGame> after = discovery.select({makeWindow(exe)}, {}, true);
    REQUIRE(after.size() == 1);
    CHECK(after[0].engine == Engine::Unity);
    CHECK(after[0].name == L"Real Name");
}

TEST_CASE("select: named after FileDescription unless it is blank") {
    const TempDir dir;
    const std::wstring described = makeDescribedExe(dir.path() / L"a.exe", L"swedish");
    const std::wstring longExe = makePath400(dir.path().native());
    fs::create_directories(longPath(fs::path(longExe).parent_path()));
    fs::copy_file(described, longPath(longExe));
    const std::wstring steam = dir.path() / L"steamapps" / L"common" / L"Folder" / L"a.exe";
    fs::create_directories(fs::path(steam).parent_path());
    fs::copy_file(described, steam);

    const std::vector<RunningGame> games = Discovery().select(
        {makeWindow(described), makeWindow(longExe),
         makeWindow(makeDescribedExe(dir.path() / L"Empty.v1.exe", L"empty")),
         makeWindow(makeDescribedExe(dir.path() / L"Blank.exe", L"blank")), makeWindow(steam)},
        {}, true);
    REQUIRE(games.size() == 5);
    CHECK(games[0].name == L"Åäö: The Game");
    CHECK(games[1].name == L"Åäö: The Game");
    CHECK(games[2].name == L"Empty.v1");
    CHECK(games[3].name == L"Blank");
    CHECK(games[4].name == L"Folder");
}

TEST_CASE("select: English FileDescription is found without a correct language list") {
    const TempDir dir;
    const std::vector<RunningGame> games = Discovery().select(
        {makeWindow(makeDescribedExe(dir.path() / L"a.exe", L"missing")),
         makeWindow(makeDescribedExe(dir.path() / L"b.exe", L"wrong")),
         makeWindow(makeDescribedExe(dir.path() / L"c.exe", L"missing_1252"))},
        {}, true);
    REQUIRE(games.size() == 3);
    CHECK(games[0].name == L"Missing");
    CHECK(games[1].name == L"Wrong");
    CHECK(games[2].name == L"Missing 1252");
}

TEST_CASE("decisions: why an app is listed or not") {
    const TempDir dir;
    const auto decide = [](const std::wstring& exe, bool saved, bool showAll) {
        Discovery discovery;
        std::vector<GameProfile> games;
        if (saved) {
            games.push_back(makeSaved(exe));
        }
        const bool listed = !discovery.select({makeWindow(exe)}, games, showAll).empty();
        REQUIRE(discovery.decisions().size() == 1);
        CHECK(discovery.decisions()[0].exePath == exe);
        CHECK(discovery.decisions()[0].listed() == listed);
        return discovery.decisions()[0].reason;
    };
    const std::wstring app = makeFile(dir.path() / L"app" / L"app.exe");
    const std::wstring sdl = makeFile(dir.path() / L"sdl" / L"app.exe");
    makeFile(dir.path() / L"sdl" / L"SDL2.dll");
    const std::wstring unity = makeFile(dir.path() / L"GOG Games" / L"unity" / L"game.exe");
    makeFile(dir.path() / L"GOG Games" / L"unity" / L"UnityPlayer.dll");
    const std::wstring launcher =
        makeFile(dir.path() / L"Epic Games" / L"Launcher" / L"launcher.exe");

    CHECK(decide(unity, true, true) == Reason::GameEngine);
    CHECK(decide(L"C:\\GOG Games\\Game\\game.exe", true, true) == Reason::StoreFolder);
    CHECK(decide(app, true, true) == Reason::Saved);
    CHECK(decide(app, false, true) == Reason::ShowAll);
    CHECK(decide(app, false, false) == Reason::NoSignOfGame);
    CHECK(decide(sdl, false, false) == Reason::NoSignOfGame);
    CHECK(decide(launcher, false, false) == Reason::EpicLauncher);
    CHECK(decide(launcher, false, true) == Reason::ShowAll);
    CHECK(decide(windowsFolder() + L"\\explorer.exe", true, true) == Reason::WindowsFolder);
    CHECK(decide(ownExe(), true, true) == Reason::ThisApp);
}

TEST_CASE("decisions: what runs from a folder with games of the user is a game") {
    const TempDir dir;
    const std::wstring folder = (dir.path() / L"My Games").native();
    const std::wstring game = makeFile(dir.path() / L"My Games" / L"Balatro" / L"Balatro.exe");
    makeFile(dir.path() / L"My Games" / L"Balatro" / L"SDL2.dll");
    const std::wstring setup = makeFile(dir.path() / L"My Games" / L"Balatro" / L"unins000.exe");
    const std::wstring app = makeFile(dir.path() / L"My Games too" / L"app.exe");
    Discovery discovery;
    const std::vector<WindowInfo> windows{makeWindow(game), makeWindow(setup), makeWindow(app)};
    CHECK(discovery.select(windows, {}, false).empty());
    const std::vector<RunningGame> games = discovery.select(windows, {}, false, {L"X:\\None", folder});
    REQUIRE(games.size() == 1);
    CHECK(games[0].exePath == game);
    CHECK(discovery.decisions()[0].reason == Reason::GamesFolder);
    CHECK(discovery.decisions()[1].reason == Reason::NoSignOfGame);  // It only removes the game.
}

TEST_CASE("decisions: one for each exe, with all its processes, for the last scan only") {
    const TempDir dir;
    const std::wstring app = makeFile(dir.path() / L"app.exe");
    const std::wstring gone = dir.path() / L"gone.exe";
    std::wstring upper = app;
    CharUpperW(upper.data());

    Discovery discovery;
    discovery.select({makeWindow(app, 1, 30), makeWindow(gone, 2, 5), makeWindow(upper, 3, 20),
                      makeWindow(app, 4, 30)},
                     {}, false);
    REQUIRE(discovery.decisions().size() == 2);
    CHECK(discovery.decisions()[0].exePath == app);
    CHECK(discovery.decisions()[0].pids == std::vector<DWORD>{20, 30});
    CHECK(discovery.decisions()[0].engine == Engine::Unknown);
    CHECK_FALSE(discovery.decisions()[1].engine);  // There is no file to look at.
    discovery.select({}, {}, false);
    CHECK(discovery.decisions().empty());
}

TEST_CASE("live: a window of this process is listed") {
    const TestWindow window(L"unpauz0r test Åäö");
    const std::vector<WindowInfo> windows = enumerateAppWindows();
    const auto found = std::ranges::find(windows, window.get(), &WindowInfo::hwnd);
    REQUIRE(found != windows.end());
    CHECK(gz::sameGame(found->exePath, ownExe()));
    CHECK(found->title == L"unpauz0r test Åäö");
    CHECK(found->pid == GetCurrentProcessId());
}

TEST_CASE("live: a long title is listed in full") {
    std::wstring title;
    for (int i = 0; title.size() < 1000; ++i) {
        title += std::to_wstring(i) + L" ";
    }
    title += L"end";
    const TestWindow window(title.c_str());
    const std::vector<WindowInfo> windows = enumerateAppWindows();
    const auto found = std::ranges::find(windows, window.get(), &WindowInfo::hwnd);
    REQUIRE(found != windows.end());
    CHECK(found->title == title);
}

TEST_CASE("live: other kinds of windows are not listed") {
    const TestWindow normal(L"normal");
    const TestWindow hidden(L"hidden", 0, nullptr, false);
    const TestWindow untitled(L"");
    const TestWindow tool(L"tool", WS_EX_TOOLWINDOW);
    const TestWindow owned(L"owned", 0, normal.get());
    const TestWindow cloaked(L"cloaked");
    const BOOL on = TRUE;
    REQUIRE(SUCCEEDED(DwmSetWindowAttribute(cloaked.get(), DWMWA_CLOAK, &on, sizeof(on))));

    const std::vector<WindowInfo> windows = enumerateAppWindows();
    CHECK(isListed(windows, normal));
    CHECK_FALSE(isListed(windows, hidden));
    CHECK_FALSE(isListed(windows, untitled));
    CHECK_FALSE(isListed(windows, tool));
    CHECK_FALSE(isListed(windows, owned));
    CHECK_FALSE(isListed(windows, cloaked));
}

TEST_CASE("live: visible windows that are left out are told, with the reason") {
    const TestWindow owner(L"unpauz0r test: owner");
    const TestWindow hidden(L"unpauz0r test: hidden", 0, nullptr, false);
    const auto count = [](SkipReason reason) {
        const std::vector<gz::SkippedWindow> skipped = gz::scanWindows().skipped;
        return std::ranges::count_if(skipped, [&](const gz::SkippedWindow& window) {
            return window.pid == GetCurrentProcessId() && window.reason == reason &&
                   window.exePath == ownExe() && window.error == 0;
        });
    };
    CHECK(count(SkipReason::NoTitle) == 0);
    const TestWindow untitled(L"");
    const TestWindow tool(L"unpauz0r test: tool", WS_EX_TOOLWINDOW);
    const TestWindow owned(L"unpauz0r test: owned", 0, owner.get());
    const TestWindow cloaked(L"unpauz0r test: cloaked");
    const BOOL on = TRUE;
    REQUIRE(SUCCEEDED(DwmSetWindowAttribute(cloaked.get(), DWMWA_CLOAK, &on, sizeof(on))));
    CHECK(count(SkipReason::NoTitle) == 1);
    CHECK(count(SkipReason::Cloaked) == 1);
    CHECK(count(SkipReason::ToolWindow) == 1);
    CHECK(count(SkipReason::Owned) == 1);
}

TEST_CASE("live: a process that cannot be opened is told, with the Windows error") {
    // Only Windows itself may open the helper. The handle from starting it still ends it.
    SECURITY_ATTRIBUTES security{sizeof(security)};
    REQUIRE(ConvertStringSecurityDescriptorToSecurityDescriptorW(
        L"D:P(A;;GA;;;SY)", SDDL_REVISION_1, &security.lpSecurityDescriptor, nullptr));
    const HelperProcess helper(ownExe(), &security);
    LocalFree(security.lpSecurityDescriptor);

    const ULONGLONG start = GetTickCount64();
    for (;;) {
        const gz::WindowScan scan = gz::scanWindows();
        CHECK(std::ranges::find(scan.windows, helper.pid(), &WindowInfo::pid) ==
              scan.windows.end());
        const auto found =
            std::ranges::find(scan.skipped, helper.pid(), &gz::SkippedWindow::pid);
        if (found != scan.skipped.end()) {
            CHECK(found->reason == SkipReason::NoProcess);
            CHECK(found->error == ERROR_ACCESS_DENIED);
            CHECK(found->exePath.empty());
            break;
        }
        REQUIRE(GetTickCount64() - start < 20000);
        Sleep(50);
    }
}

TEST_CASE("live: a hung app in a 400-character path is listed without delay") {
    const TempDir dir;
    const std::wstring exe = makePath400(dir.path().native());
    fs::create_directories(longPath(fs::path(exe).parent_path()));
    fs::copy_file(ownExe(), longPath(exe));
    const HelperProcess helper(longPath(exe));

    const ULONGLONG start = GetTickCount64();
    for (;;) {
        const ULONGLONG scanStart = GetTickCount64();
        const std::vector<WindowInfo> windows = enumerateAppWindows();
        CHECK(GetTickCount64() - scanStart < 2000);
        const auto found = std::ranges::find(windows, helper.pid(), &WindowInfo::pid);
        if (found != windows.end()) {
            CHECK(gz::normalizeExePath(found->exePath) == exe);
            CHECK(found->title == L"hung window");
            break;
        }
        REQUIRE(GetTickCount64() - start < 20000);
        Sleep(50);
    }
}

// Not a test: HelperProcess runs it, and ends it. It never handles messages.
TEST_CASE("helper process" * doctest::skip()) {
    const TestWindow window(L"hung window");
    Sleep(30000);
}

TEST_CASE("find running: in any letter case, or none") {
    const std::vector<gz::RunningGame> games{{.exePath = L"C:\\Spel\\a.exe", .name = L"A", .pid = 7}};
    CHECK(gz::findRunning(games, L"c:\\spel\\A.exe") == &games[0]);
    CHECK(gz::findRunning(games, L"C:\\Spel\\b.exe") == nullptr);
}
