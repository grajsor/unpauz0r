#include "app/launcher_control.h"

#include "dummy_window.h"
#include "hidden_desktop.h"
#include "temp_dir.h"

#include <doctest/doctest.h>

#include <windows.h>
#include <wtsapi32.h>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

using namespace gz;

namespace {

constexpr wchar_t kGame[] = L"C:\\Spel\\a.exe";
constexpr wchar_t kOther[] = L"C:\\Spel\\b.exe";

// The rest of the app, with one screen and two saved games. No message is handled, so that no
// controller on this PC can get in the way. Has to be used on a desktop that is hidden.
struct App {
    explicit App(const std::filesystem::path& folder) : store(folder) {
        store.load();
        Settings settings = store.settings();
        settings.launcher = true;
        store.setSettings(settings);
        store.upsert({.exePath = kGame, .name = L"A"});
        store.upsert({.exePath = kOther, .name = L"B"});
        scan.monitors.push_back({.id = {.maker = "GSM", .product = 1}, .bounds = {0, 0, 1280, 720}});
        window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, nullptr,
                                 nullptr);
        control.create(window, nullptr);
        control.apply();
    }
    ~App() {
        control.stop();
        DestroyWindow(window);
    }

    void press(PadEvent event) {
        control.handle(LauncherControl::kPad, static_cast<WPARAM>(event), 0);
    }
    void open() {
        press(PadEvent::Toggle);
        press(PadEvent::Released);
    }

    Store store;
    ScanResult scan;
    bool hasScan = true;
    HWND window = nullptr;
    DWORD startError = 0;
    std::vector<std::wstring> started;
    std::vector<bool> covered;
    int closed = 0;
    int batteries = 0;
    LauncherControl control{store,
                            {.scan = [this] { return hasScan ? &scan : nullptr; },
                             .isStarting = [](const std::wstring&) { return false; },
                             .pictureOf = [](const GameRow&) { return std::wstring(); },
                             .start =
                                 [this](const std::wstring& exe) {
                                     started.push_back(exe);
                                     return startError;
                                 },
                             .setCovered = [this](bool is) { covered.push_back(is); },
                             .gameStarted = [] {},
                             .gameClosed = [this] { ++closed; },
                             .batteriesChanged = [this] { ++batteries; }}};
};

// Without REQUIRE in `work`: it throws, and on the thread of the other desktop nothing catches that.
void withApp(const std::function<void(App&)>& work) {
    const TempDir folder;
    onHiddenDesktop([&] {
        App app(folder.path());
        work(app);
    });
}

using Covered = std::vector<bool>;

}  // namespace

TEST_CASE("launcher control: opens and closes, and covers the games meanwhile") {
    withApp([](App& app) {
        app.press(PadEvent::A);
        CHECK_FALSE(app.control.isOpen());
        app.open();
        CHECK(app.control.isOpen());
        CHECK(app.covered == Covered{true});
        app.press(PadEvent::B);
        CHECK(app.control.isOpen());  // B is still down.
        app.press(PadEvent::Released);
        CHECK_FALSE(app.control.isOpen());
        CHECK(app.covered == Covered{true, false});
        CHECK(app.started.empty());
    });
}

TEST_CASE("launcher control: not before the first scan, nor without the setting") {
    withApp([](App& app) {
        app.hasScan = false;
        app.open();
        CHECK_FALSE(app.control.isOpen());
        app.hasScan = true;
        Settings settings = app.store.settings();
        settings.launcher = false;
        CHECK(app.store.setSettings(settings));
        app.control.apply();
        app.open();
        CHECK_FALSE(app.control.isOpen());
        CHECK(app.covered.empty());
    });
}

TEST_CASE("launcher control: tells of the batteries, also without the launcher") {
    withApp([](App& app) {
        app.press(PadEvent::Devices);
        CHECK(app.batteries == 1);
        Settings settings = app.store.settings();
        settings.launcher = false;
        app.store.setSettings(settings);
        app.control.apply();
        app.press(PadEvent::Devices);
        CHECK(app.batteries == 2);
        app.open();
        CHECK_FALSE(app.control.isOpen());
        settings.launcher = true;
        app.store.setSettings(settings);
        app.control.apply();
        app.open();
        CHECK(app.control.isOpen());
    });
}

TEST_CASE("launcher control: turned off or stopped while it is open") {
    withApp([](App& app) {
        app.open();
        SUBCASE("turned off") {
            Settings settings = app.store.settings();
            settings.launcher = false;
            CHECK(app.store.setSettings(settings));
            app.control.apply();
        }
        SUBCASE("stopped") { app.control.stop(); }
        CHECK_FALSE(app.control.isOpen());
        CHECK(app.covered == Covered{true, false});
        app.open();
        CHECK_FALSE(app.control.isOpen());
    });
}

TEST_CASE("launcher control: closes when the PC is locked, and stays closed until it is not") {
    withApp([](App& app) {
        app.open();
        CHECK(app.control.handle(WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK, 0) == 0);
        CHECK_FALSE(app.control.isOpen());
        CHECK(app.covered == Covered{true, false});
        app.open();
        CHECK_FALSE(app.control.isOpen());
        app.control.handle(WM_WTSSESSION_CHANGE, WTS_SESSION_UNLOCK, 0);
        app.open();
        CHECK(app.control.isOpen());
    });
}

TEST_CASE("launcher control: starts a game, and closes once the button is up") {
    withApp([](App& app) {
        app.open();
        app.press(PadEvent::A);
        CHECK(app.started == std::vector<std::wstring>{kGame});
        CHECK(app.control.awaited() == kGame);
        CHECK(app.control.isOpen());
        app.press(PadEvent::Released);
        CHECK_FALSE(app.control.isOpen());
        CHECK(app.control.awaited() == kGame);
        app.control.awaitedIsHere();
        CHECK(app.control.awaited().empty());
    });
}

TEST_CASE("launcher control: a game that cannot be started leaves it open") {
    withApp([](App& app) {
        app.startError = ERROR_FILE_NOT_FOUND;
        app.open();
        app.press(PadEvent::A);
        app.press(PadEvent::Released);
        CHECK(app.started.size() == 1);
        CHECK(app.control.isOpen());
        CHECK(app.control.awaited().empty());
    });
}

TEST_CASE("launcher control: closes with its screen") {
    withApp([](App& app) {
        app.open();
        app.control.scanned();
        CHECK(app.control.isOpen());
        app.scan.monitors.clear();
        app.control.scanned();
        CHECK_FALSE(app.control.isOpen());
        CHECK(app.covered == Covered{true, false});
    });
}

TEST_CASE("launcher control: remembers when a saved game ran, once for each run") {
    withApp([](App& app) {
        const auto played = [&](const wchar_t* exe) { return findGame(app.store.games(), exe)->played; };
        app.control.notePlayed();
        CHECK(played(kGame) == 0);
        app.scan.games.push_back({.exePath = L"c:\\spel\\A.exe", .name = L"A"});
        app.control.notePlayed();
        CHECK(played(kGame) != 0);
        CHECK(played(kOther) == 0);
        GameProfile game = *findGame(app.store.games(), kGame);
        game.played = 5;
        CHECK(app.store.upsert(game));
        app.control.notePlayed();
        CHECK(played(kGame) == 5);
        app.scan.games.clear();
        app.control.notePlayed();
        app.scan.games.push_back({.exePath = kGame, .name = L"A"});
        app.control.notePlayed();
        CHECK(played(kGame) > 5);
    });
}

TEST_CASE("launcher control: one game closes before the other one starts") {
    const DummyGame game;
    withApp([&](App& app) {
        // Only a window of the same desktop can be asked to close.
        const HWND window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr,
                                            nullptr, nullptr);
        app.scan.games.push_back(
            {.exePath = kGame, .name = L"A", .pid = game.pid(), .hwnd = window});
        const auto look = [&] { app.control.handle(WM_TIMER, 3, 0); };
        app.open();
        app.press(PadEvent::Down);
        app.press(PadEvent::A);
        app.press(PadEvent::Right);
        MSG message{};
        CHECK_FALSE(PeekMessageW(&message, window, WM_CLOSE, WM_CLOSE, PM_REMOVE));
        app.press(PadEvent::A);
        app.press(PadEvent::Released);
        CHECK(PeekMessageW(&message, window, WM_CLOSE, WM_CLOSE, PM_REMOVE));
        look();
        CHECK(app.started.empty());
        CHECK(app.control.isOpen());
        app.scan.games.clear();
        const HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, game.pid());
        CHECK(TerminateProcess(process, 0));
        CHECK(WaitForSingleObject(process, 5000) == WAIT_OBJECT_0);
        CloseHandle(process);
        look();
        CHECK(app.started == std::vector<std::wstring>{kOther});
        CHECK(app.closed == 1);
        CHECK_FALSE(app.control.isOpen());
        DestroyWindow(window);
    });
}

TEST_CASE("launcher control: leaves the messages of others alone") {
    withApp([](App& app) {
        CHECK_FALSE(app.control.handle(WM_TIMER, 1, 0).has_value());
        CHECK_FALSE(app.control.handle(WM_DEVICECHANGE, 0, 0).has_value());
        CHECK_FALSE(app.control.handle(WM_PAINT, 0, 0).has_value());
    });
}
