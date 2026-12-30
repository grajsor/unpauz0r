#include "app/keeper.h"

#include "core/focus.h"
#include "core/game_window.h"
#include "core/log.h"
#include "dummy_window.h"
#include "temp_dir.h"

#include <doctest/doctest.h>
#include <windows.h>
#include <wtsapi32.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <utility>
#include <system_error>
#include <vector>

using gz::GameOptions;
using gz::GameProfile;
using gz::GameState;
using gz::GameStatus;
using gz::Keeper;
using gz::HelperState;
using gz::KeeperInput;
using gz::KeeperNotice;
using gz::Monitor;
using gz::readWindow;
using gz::SoundState;
using gz::WindowState;

namespace fs = std::filesystem;

namespace {

// All off every screen.
constexpr RECT kFirst{-24000, -24000, -22080, -22920};
constexpr RECT kSecond{-28000, -28000, -26720, -27280};
constexpr RECT kDesktop{0, 0, 5760, 1080};
const HWND kBrowser = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(0x10));  // No real window.

constexpr GameOptions kBorderless{.borderless = true};
constexpr GameOptions kKeepRunning{.keepRunning = true, .controller = false};

// What the user would notice, kept here instead.
struct Desktop {
    std::mutex mutex;
    HWND front = kBrowser;
    HWND broughtToFront = nullptr;
    RECT clip = kDesktop;
    bool hotkeyFree = true;
    gz::Shortcut hotkey;
    gz::Shortcut muteHotkey;
    std::vector<gz::SoundOutput> outputs{{L"first", "TST", 1}, {L"second", "TST", 2}};
    int outputLooks = 0;
    bool tellsOfOutputs = true;  // As Windows does.
    std::map<DWORD, std::wstring> chosen;  // As Windows remembers it, here for each pid.
    std::vector<std::wstring> choices;
    DWORD soundError = 0;
    std::function<void()> whileUnmuting;
    std::set<DWORD> silent;
    std::map<DWORD, std::wstring> playing;
    int playLooks = 0;
    std::set<std::pair<DWORD, std::wstring>> muted;  // Windows keeps it for each output.
    std::set<std::wstring> scalingFlags;
    std::set<DWORD> elevated;
    std::vector<std::wstring> starters{L"steam.exe"};
    bool antiCheat = false;
    HWND exclusive = nullptr;
    bool usualResolution = true;
    int lockRefusals = 0;  // How often Windows still refuses to tell about locking.
    int lockTries = 0;
    std::map<std::wstring, uint32_t> steamGames;
    std::optional<DWORD> steamPid = 1;
    std::vector<uint32_t> controller;
    DWORD steamDelay = 0;              // Until it is told, in milliseconds.
    int steamBusy = 0;                 // How often it is busy with another message.
};

class TestSystem : public gz::KeeperSystem {
public:
    explicit TestSystem(std::shared_ptr<Desktop> desktop) : desktop_(std::move(desktop)) {}
    ~TestSystem() override {
        const std::scoped_lock lock(desktop_->mutex);
        desktop_->muteHotkey = {};
        desktop_->hotkey = {};  // As Windows does once the window of the keeper is gone.
    }
    HWND foreground() override { return with(&Desktop::front); }
    void bringToFront(HWND window) override {
        const std::scoped_lock lock(desktop_->mutex);
        desktop_->broughtToFront = window;
        desktop_->front = window;
    }
    std::optional<RECT> mouseClip() override { return with(&Desktop::clip); }
    void clipMouse(const RECT* area) override {
        const std::scoped_lock lock(desktop_->mutex);
        desktop_->clip = area != nullptr ? *area : kDesktop;
    }
    bool registerHotkey(HWND, int id, const gz::Shortcut& shortcut) override {
        const std::scoped_lock lock(desktop_->mutex);
        CHECK(hotkey(id).isNone());  // Windows refuses a second one with the same id.
        if (desktop_->hotkeyFree) {
            hotkey(id) = shortcut;
        }
        return desktop_->hotkeyFree;
    }
    void unregisterHotkey(HWND, int id) override {
        const std::scoped_lock lock(desktop_->mutex);
        hotkey(id) = {};
    }
    DWORD watchLock(HWND) override {
        const std::scoped_lock lock(desktop_->mutex);
        ++desktop_->lockTries;
        return desktop_->lockRefusals-- > 0 ? RPC_S_INVALID_BINDING : 0;
    }
    bool hasScalingFlag(const std::wstring& exe) override {
        return with(&Desktop::scalingFlags).contains(exe);
    }
    bool isElevated(DWORD pid) override { return with(&Desktop::elevated).contains(pid); }
    std::vector<std::wstring> startersOf(DWORD) override { return with(&Desktop::starters); }
    bool isOnScreen(const RECT&) override { return true; }
    bool antiCheatRuns(const std::optional<std::wstring>&) override {
        return with(&Desktop::antiCheat);
    }
    bool isExclusiveFullscreen(HWND window) override {
        return with(&Desktop::exclusive) == window;
    }
    bool hasUsualResolution(HWND) override { return with(&Desktop::usualResolution); }
    gz::KeeperTiming timing() const override {
        using std::chrono::milliseconds;
        return {.tick = milliseconds(15),
                .settle = milliseconds(45),
                .sound = milliseconds(15),
                .soundSettle = milliseconds(100),
                .soundRecheck = milliseconds(400),
                .soundFollow = milliseconds(100),
                .antiCheat = milliseconds(15)};
    }

private:
    gz::Shortcut& hotkey(int id) {
        return id == static_cast<int>(gz::ShortcutId::Mute) ? desktop_->muteHotkey
                                                            : desktop_->hotkey;
    }
    template <typename T>
    T with(T Desktop::*member) {
        const std::scoped_lock lock(desktop_->mutex);
        return (*desktop_).*member;
    }
    std::shared_ptr<Desktop> desktop_;
};

class TestSteam : public gz::Steam {
public:
    explicit TestSteam(std::shared_ptr<Desktop> desktop)
        : Steam(fs::path()), desktop_(std::move(desktop)) {}
    gz::SteamLookup find(const std::wstring& exe) override {
        const std::scoped_lock lock(desktop_->mutex);
        const auto found = desktop_->steamGames.find(exe);
        return found == desktop_->steamGames.end()
                   ? gz::SteamLookup{}
                   : gz::SteamLookup{gz::SteamMatch::Found, found->second, true};
    }
    std::optional<DWORD> runningPid() const override {
        const std::scoped_lock lock(desktop_->mutex);
        return desktop_->steamPid;
    }
    bool runsGame() const override { return false; }
    DWORD setController(uint32_t appId, std::chrono::milliseconds) override {
        DWORD delay = 0;
        {
            const std::scoped_lock lock(desktop_->mutex);
            delay = desktop_->steamDelay;
        }
        Sleep(delay);
        const std::scoped_lock lock(desktop_->mutex);
        if (desktop_->steamBusy > 0) {
            --desktop_->steamBusy;
            return ERROR_BUSY;
        }
        desktop_->controller.push_back(appId);
        return 0;
    }

private:
    std::shared_ptr<Desktop> desktop_;
};

class TestSound : public gz::Sound {
public:
    explicit TestSound(std::shared_ptr<Desktop> desktop) : desktop_(std::move(desktop)) {}
    std::vector<gz::SoundOutput> outputs() override {
        const std::scoped_lock lock(desktop_->mutex);
        ++desktop_->outputLooks;
        return desktop_->outputs;
    }
    bool outputsChanged() override {
        const std::scoped_lock lock(desktop_->mutex);
        std::vector<std::wstring> now;
        for (const gz::SoundOutput& output : desktop_->outputs) {
            now.push_back(output.id);
        }
        const bool changed = !told_ || (desktop_->tellsOfOutputs && *told_ != now);
        told_ = std::move(now);
        return changed;
    }
    std::optional<std::wstring> chosen(DWORD pid) override {
        const std::scoped_lock lock(desktop_->mutex);
        if (desktop_->silent.contains(pid)) {
            return std::nullopt;
        }
        const std::wstring id = desktop_->chosen[pid];
        // Windows calls it the default while the output is gone, but still remembers it.
        const bool gone = (id == L"first" || id == L"second" || id == L"phones") &&
                          std::ranges::find(desktop_->outputs, id, &gz::SoundOutput::id) ==
                              desktop_->outputs.end();
        return gone ? std::wstring() : id;
    }
    DWORD choose(DWORD pid, const std::wstring& id) override {
        const std::scoped_lock lock(desktop_->mutex);
        if (desktop_->silent.contains(pid)) {
            return ERROR_NOT_READY;
        }
        if (desktop_->soundError == 0) {
            desktop_->chosen[pid] = id;
            desktop_->choices.push_back(id);
        }
        return desktop_->soundError;
    }
    std::vector<std::wstring> playsOn(DWORD pid) override {
        const std::scoped_lock lock(desktop_->mutex);
        ++desktop_->playLooks;
        const auto playing = desktop_->playing.find(pid);
        return playing == desktop_->playing.end() ? std::vector<std::wstring>{}
                                                  : std::vector{playing->second};
    }
    std::vector<std::wstring> mute(DWORD pid) override {
        const std::scoped_lock lock(desktop_->mutex);
        const auto playing = desktop_->playing.find(pid);
        if (playing == desktop_->playing.end()) {
            return {};
        }
        desktop_->muted.insert(*playing);
        return {playing->second};
    }
    std::vector<std::wstring> unmute(DWORD pid, const std::vector<std::wstring>& outputs) override {
        const std::scoped_lock lock(desktop_->mutex);
        const auto playing = desktop_->playing.find(pid);
        if (playing == desktop_->playing.end() ||
            std::ranges::find(outputs, playing->second) == outputs.end()) {
            return {};
        }
        desktop_->muted.erase(*playing);
        if (desktop_->whileUnmuting) {
            desktop_->whileUnmuting();
        }
        return {playing->second};
    }
    void forget(DWORD) override {}

private:
    std::shared_ptr<Desktop> desktop_;
    std::optional<std::vector<std::wstring>> told_;  // The outputs at the last call.
};

// The two monitors of the tests are different models.
Monitor monitorAt(const RECT& bounds, uint32_t targetId) {
    return {{"TST", static_cast<uint16_t>(targetId), 5, targetId, L"Test"},
            MonitorFromRect(&bounds, MONITOR_DEFAULTTONEAREST),
            bounds,
            false};
}

class Setup {
public:
    Setup() {
        input.monitors = {monitorAt(kFirst, 1), monitorAt(kSecond, 2)};
        start();
    }

    void start() {
        keeper = std::make_unique<Keeper>(
            dir.path(), std::make_unique<TestSteam>(desktop), [] {},
            std::make_unique<TestSystem>(desktop), std::make_unique<TestSound>(desktop));
    }

    void add(const DummyGame& game, const std::wstring& exe, const GameOptions& options,
             uint32_t monitor = 1) {
        GameProfile profile;
        profile.exePath = exe;
        profile.name = L"Game";
        profile.monitor = monitorAt({}, monitor).id;
        profile.options = options;
        input.saved.push_back(profile);
        run(game, exe);
    }

    void run(const DummyGame& game, const std::wstring& exe) {
        input.running.push_back({exe, L"Game", gz::Engine::Unknown, game.pid(), game.window()});
        keeper->update(input);
    }

    void setOptions(size_t index, const GameOptions& options) {
        input.saved[index].options = options;
        keeper->update(input);
    }

    void setFront(HWND window) {
        const std::scoped_lock lock(desktop->mutex);
        desktop->front = window;
    }

    template <typename T>
    T look(T Desktop::*member) {
        const std::scoped_lock lock(desktop->mutex);
        return (*desktop).*member;
    }

    template <typename T>
    void set(T Desktop::*member, T value) {
        const std::scoped_lock lock(desktop->mutex);
        (*desktop).*member = value;
    }

    // Without a path if there is none.
    GameStatus statusOf(const std::wstring& exe) const {
        for (GameStatus& status : keeper->status()) {
            if (status.exePath == exe) {
                return status;
            }
        }
        return {};
    }

    bool reaches(const std::wstring& exe, GameState state) const {
        return eventually([&] {
            const GameStatus status = statusOf(exe);
            return status.exePath == exe && status.state == state;
        });
    }

    void post(UINT message, WPARAM wParam) const {
        REQUIRE(PostMessageW(keeperWindow(), message, wParam, 0));
    }
    HWND keeperWindow() const {
        HWND window = nullptr;
        DWORD pid = 0;
        do {
            window = FindWindowExW(HWND_MESSAGE, window, L"unpauz0r-keeper", nullptr);
            GetWindowThreadProcessId(window, &pid);
        } while (window != nullptr && pid != GetCurrentProcessId());
        return window;
    }
    void pressHotkey() const { post(WM_HOTKEY, 1); }
    void pressMute() const { post(WM_HOTKEY, 2); }

    std::wstring outputOf(const DummyGame& game) { return look(&Desktop::chosen)[game.pid()]; }
    bool isMuted(const DummyGame& game, const std::wstring& output = L"pc") {
        return look(&Desktop::muted).contains({game.pid(), output});
    }

    fs::path journal() const { return dir.path() / L"restore.json"; }
    // Windows denies access to a file that is just being deleted.
    bool hasJournal() const {
        std::error_code error;
        return fs::exists(journal(), error) || error;
    }

    const PerMonitorDpi dpi;
    const TempDir dir;
    const std::shared_ptr<Desktop> desktop = std::make_shared<Desktop>();
    KeeperInput input;
    std::unique_ptr<Keeper> keeper;
};

RECT boundsOf(HWND window) {
    RECT bounds{};
    GetWindowRect(window, &bounds);
    return bounds;
}

bool isAt(HWND window, const RECT& bounds) {
    const RECT now = boundsOf(window);
    return EqualRect(&now, &bounds) != 0;
}

bool isAsBefore(HWND window, const WindowState& before) {
    const auto now = readWindow(window);
    return now && now->style == before.style && now->exStyle == before.exStyle &&
           EqualRect(&now->bounds, &before.bounds);
}

std::vector<UINT> idsOf(const std::vector<DummyGame::Message>& messages) {
    std::vector<UINT> ids;
    for (const auto& message : messages) {
        ids.push_back(message.id);
    }
    return ids;
}

const std::vector<UINT> kActive{WM_NCACTIVATE, WM_ACTIVATE, WM_ACTIVATEAPP, WM_SETFOCUS};
const std::vector<UINT> kInactive{WM_NCACTIVATE, WM_ACTIVATE, WM_ACTIVATEAPP, WM_KILLFOCUS};

// Long enough for the keeper to do what it should not.
void giveTime() { Sleep(200); }

const std::wstring kExe = L"Q:\\Games\\A\\a.exe";
const std::wstring kOtherExe = L"Q:\\Games\\A\\a other.exe";
const std::wstring kOther = L"Q:\\Games\\B\\b.exe";

}  // namespace

TEST_CASE("keeper: a saved game is fitted, and stop() undoes it") {
    Setup setup;
    const DummyGame game;
    const WindowState before = readWindow(game.window()).value();
    setup.add(game, kExe, kBorderless);
    CHECK(setup.reaches(kExe, GameState::Fitted));
    CHECK(gz::isFitted(game.window(), kFirst));
    CHECK(setup.hasJournal());
    CHECK(setup.keeper->stop(std::chrono::seconds(3)));
    CHECK(isAsBefore(game.window(), before));
    CHECK_FALSE(setup.hasJournal());
}

TEST_CASE("keeper: a game without options is left alone") {
    Setup setup;
    const DummyGame game;
    const WindowState before = readWindow(game.window()).value();
    setup.add(game, kExe, {});
    CHECK(setup.reaches(kExe, GameState::Idle));
    giveTime();
    CHECK(isAsBefore(game.window(), before));
    CHECK_FALSE(setup.hasJournal());
}

TEST_CASE("keeper: a change of options applies to the running game") {
    Setup setup;
    const DummyGame game;
    const WindowState before = readWindow(game.window()).value();
    setup.add(game, kExe, kBorderless);
    REQUIRE(setup.reaches(kExe, GameState::Fitted));

    setup.setOptions(0, {.borderless = true, .keepAbove = true});
    CHECK(eventually([&] {
        return (GetWindowLongPtrW(game.window(), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    }));
    setup.input.saved[0].monitor = monitorAt({}, 2).id;
    setup.setOptions(0, kBorderless);
    CHECK(eventually([&] { return gz::isFitted(game.window(), kSecond); }));
    CHECK(eventually([&] {
        return (GetWindowLongPtrW(game.window(), GWL_EXSTYLE) & WS_EX_TOPMOST) == 0;
    }));

    setup.setOptions(0, {});
    CHECK(eventually([&] { return isAsBefore(game.window(), before); }));
    CHECK(setup.reaches(kExe, GameState::Idle));
    CHECK(eventually([&] { return !setup.hasJournal(); }));
}

TEST_CASE("keeper: a game that loses its place above others gets it back") {
    Setup setup;
    const DummyGame game;
    const auto isAbove = [&] {
        return (GetWindowLongPtrW(game.window(), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    };
    setup.add(game, kExe, {.borderless = true, .keepAbove = true});
    REQUIRE(eventually(isAbove));
    SetWindowPos(game.window(), HWND_NOTOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    CHECK(eventually(isAbove));
}

TEST_CASE("keeper: removing a saved game undoes it") {
    Setup setup;
    const DummyGame game;
    const WindowState before = readWindow(game.window()).value();
    setup.add(game, kExe, kBorderless);
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    setup.input.saved.clear();
    setup.keeper->update(setup.input);
    CHECK(eventually([&] { return isAsBefore(game.window(), before); }));
}

TEST_CASE("keeper: a new window of the game is fitted too") {
    Setup setup;
    DummyGame game;
    setup.add(game, kExe, kBorderless);
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    game.recreate();
    CHECK(eventually([&] { return gz::isFitted(game.window(), kFirst); }));
}

TEST_CASE("keeper: a game that is not listed for a moment is still looked after") {
    Setup setup;
    const DummyGame game;
    setup.add(game, kExe, kBorderless);
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    setup.input.running.clear();
    setup.keeper->update(setup.input);
    giveTime();
    CHECK(gz::isFitted(game.window(), kFirst));
}

TEST_CASE("keeper: a game that moves is put back") {
    Setup setup;
    const DummyGame game;
    setup.add(game, kExe, kBorderless);
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    SetWindowPos(game.window(), nullptr, -20000, -20000, 640, 480, SWP_NOZORDER | SWP_NOACTIVATE);
    CHECK(eventually([&] { return gz::isFitted(game.window(), kFirst); }));
}

TEST_CASE("keeper: a game that does not let itself be placed gets its window back") {
    Setup setup;
    DummyGame::Options options;
    options.insistsOnPlace = true;
    const DummyGame game(options);
    const WindowState before = readWindow(game.window()).value();
    setup.add(game, kExe, kBorderless);
    CHECK(setup.reaches(kExe, GameState::GaveUp));
    CHECK(eventually([&] { return isAsBefore(game.window(), before); }));
    giveTime();
    CHECK(setup.statusOf(kExe).state == GameState::GaveUp);
    CHECK(isAsBefore(game.window(), before));
    CHECK_FALSE(setup.hasJournal());
}

TEST_CASE("keeper: a game that only insists on its frame may keep it") {
    // As Dome Keeper does with a part of it.
    Setup setup;
    DummyGame::Options options;
    options.insistsOnFrame = true;
    const DummyGame game(options);
    setup.add(game, kExe, kBorderless);
    CHECK(setup.reaches(kExe, GameState::Fitted));
    giveTime();
    CHECK(setup.statusOf(kExe).state == GameState::Fitted);
    CHECK(isAt(game.window(), kFirst));
}

TEST_CASE("keeper: a game that minimises because of the change is left alone") {
    Setup setup;
    const DummyGame game;
    setup.add(game, kExe, kBorderless);
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    ShowWindow(game.window(), SW_SHOWMINNOACTIVE);
    CHECK(setup.reaches(kExe, GameState::GaveUp));
}

TEST_CASE("keeper: exclusive fullscreen with a resolution of its own is not touched") {
    Setup setup;
    const DummyGame game;
    const WindowState before = readWindow(game.window()).value();
    setup.desktop->exclusive = game.window();
    setup.desktop->usualResolution = false;
    setup.add(game, kExe, kBorderless);
    CHECK(setup.reaches(kExe, GameState::ExclusiveFullscreen));
    giveTime();
    CHECK(isAsBefore(game.window(), before));
}

// A borderless game can still have the screen to itself while it is in front.
TEST_CASE("keeper: exclusive fullscreen with the usual resolution is moved") {
    Setup setup;
    const DummyGame game;
    setup.desktop->exclusive = game.window();
    setup.setFront(game.window());
    setup.add(game, kExe, kBorderless);
    CHECK(setup.reaches(kExe, GameState::Fitted));
    CHECK(eventually([&] { return gz::isFitted(game.window(), kFirst); }));
}

TEST_CASE("keeper: exclusive fullscreen that cannot be moved gets its window back") {
    Setup setup;
    DummyGame::Options options;
    options.insistsOnPlace = true;
    const DummyGame game(options);
    const WindowState before = readWindow(game.window()).value();
    setup.desktop->exclusive = game.window();
    setup.setFront(game.window());
    setup.add(game, kExe, kBorderless);
    CHECK(setup.reaches(kExe, GameState::GaveUp));
    CHECK(eventually([&] { return isAsBefore(game.window(), before); }));
}

TEST_CASE("keeper: exclusive fullscreen that fills the chosen monitor already is not touched") {
    Setup setup;
    DummyGame::Options options;
    options.bounds = kFirst;
    const DummyGame game(options);
    const WindowState before = readWindow(game.window()).value();
    setup.desktop->exclusive = game.window();
    setup.add(game, kExe, kBorderless);
    CHECK(setup.reaches(kExe, GameState::ExclusiveFullscreen));
    giveTime();
    CHECK(isAsBefore(game.window(), before));
}

// Windows also calls a borderless window that fills the main monitor so.
TEST_CASE("keeper: a game that it has fitted itself is not in exclusive fullscreen") {
    Setup setup;
    const DummyGame game;
    const WindowState before = readWindow(game.window()).value();
    const auto setExclusive = [&] {
        const std::scoped_lock lock(setup.desktop->mutex);
        setup.desktop->exclusive = game.window();
    };
    setup.setFront(game.window());
    SUBCASE("set up by the user") {
        setup.add(game, kExe, kBorderless);
        REQUIRE(setup.reaches(kExe, GameState::Fitted));
        setExclusive();
        giveTime();
        CHECK(setup.statusOf(kExe).state == GameState::Fitted);
        setup.setOptions(0, {});
    }
    SUBCASE("with the shortcut") {
        setup.run(game, kExe);
        giveTime();
        setup.pressHotkey();
        REQUIRE(setup.reaches(kExe, GameState::Fitted));
        setExclusive();
        giveTime();
        CHECK(setup.statusOf(kExe).state == GameState::Fitted);
        setup.pressHotkey();
    }
    CHECK(eventually([&] { return isAsBefore(game.window(), before); }));
}

TEST_CASE("keeper: asks again until Windows tells about locking") {
    Setup setup;
    setup.keeper.reset();
    {
        const std::scoped_lock lock(setup.desktop->mutex);
        setup.desktop->lockRefusals = 3;
        setup.desktop->lockTries = 0;
    }
    setup.start();
    const DummyGame game;
    setup.add(game, kExe, kKeepRunning);
    CHECK(eventually([&] { return setup.look(&Desktop::lockTries) == 4; }));
    giveTime();
    CHECK(setup.look(&Desktop::lockTries) == 4);
}

TEST_CASE("keeper: the log tells about locking and which game is in front") {
    Setup setup;
    const DummyGame game;
    setup.add(game, kExe, kKeepRunning);
    giveTime();
    REQUIRE(gz::log::file().open(setup.dir.path(), setup.dir.path()));
    setup.setFront(game.window());
    giveTime();
    setup.setFront(kBrowser);
    giveTime();
    setup.post(WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK);
    giveTime();
    setup.post(WM_WTSSESSION_CHANGE, WTS_SESSION_UNLOCK);
    giveTime();
    gz::log::file().close();
    std::ifstream file(setup.dir.path() / L"debug.log");
    const std::string log(std::istreambuf_iterator<char>(file), {});
    size_t at = 0;
    for (const char* const part : {"a.exe\" is in front", "another app is in front",
                                   "Windows is locked", "Windows is unlocked"}) {
        CAPTURE(part);
        at = log.find(part, at);
        REQUIRE(at != std::string::npos);
    }
}

TEST_CASE("keeper: a monitor that comes and goes") {
    Setup setup;
    const DummyGame game;
    const WindowState before = readWindow(game.window()).value();
    const std::vector<Monitor> both = setup.input.monitors;
    setup.input.monitors = {both[1]};
    setup.add(game, kExe, kBorderless);
    CHECK(setup.reaches(kExe, GameState::WaitingForMonitor));
    CHECK(isAsBefore(game.window(), before));
    for (int round = 0; round < 2; ++round) {
        setup.input.monitors = both;
        setup.keeper->update(setup.input);
        CHECK(setup.reaches(kExe, GameState::Fitted));
        CHECK(gz::isFitted(game.window(), kFirst));
        setup.input.monitors.clear();
        setup.keeper->update(setup.input);
        giveTime();
        CHECK(gz::isFitted(game.window(), kFirst));

        setup.input.monitors = {both[1]};
        setup.keeper->update(setup.input);
        CHECK(setup.reaches(kExe, GameState::WaitingForMonitor));
        CHECK(isAsBefore(game.window(), before));
    }
}

TEST_CASE("keeper: a monitor that changes its place takes the game along") {
    Setup setup;
    const DummyGame game;
    setup.add(game, kExe, kBorderless);
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    constexpr RECT moved{-24000, -20000, -22080, -18920};
    setup.input.monitors[0] = monitorAt(moved, 1);
    setup.keeper->update(setup.input);
    CHECK(eventually([&] { return gz::isFitted(game.window(), moved); }));
}

TEST_CASE("keeper: after a crash the first window is still known") {
    Setup setup;
    const DummyGame game;
    const WindowState before = readWindow(game.window()).value();
    setup.desktop->steamGames[kExe] = 77;
    setup.add(game, kExe, {.borderless = true, .keepRunning = true});
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    REQUIRE(eventually([&] { return !setup.look(&Desktop::controller).empty(); }));

    // What a crash leaves behind: the file, a fitted window and the controller with the game.
    const fs::path copy = setup.dir.path() / L"copy";
    fs::copy_file(setup.journal(), copy);
    setup.keeper->stop(std::chrono::seconds(3));
    REQUIRE(gz::fitWindow(game.window(), before, kFirst, false) == 0);
    fs::rename(copy, setup.journal());
    setup.desktop->controller.clear();

    SUBCASE("the option is still on") {
        setup.start();
        setup.keeper->update(setup.input);
        CHECK(setup.reaches(kExe, GameState::Fitted));
        setup.keeper->stop(std::chrono::seconds(3));
        CHECK(isAsBefore(game.window(), before));
    }
    SUBCASE("the game is not saved any more") {
        setup.input.saved.clear();
        setup.start();
        setup.keeper->update(setup.input);
        CHECK(eventually([&] { return isAsBefore(game.window(), before); }));
        CHECK(eventually([&] { return !setup.hasJournal(); }));
    }
    CHECK(eventually([&] {
        const auto told = setup.look(&Desktop::controller);
        return !told.empty() && told.back() == 0;
    }));
}

TEST_CASE("keeper: a window of another process is never touched") {
    Setup setup;
    const DummyGame game;
    const WindowState before = readWindow(game.window()).value();
    setup.add(game, kExe, kBorderless);
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    std::ifstream in(setup.journal(), std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    in.close();
    setup.keeper->stop(std::chrono::seconds(3));

    // The same window and pid, but an earlier process.
    const size_t at = text.find("\"startTime\": ") + 13;
    REQUIRE(at > 13);
    text[at] = '9';
    std::ofstream(setup.journal(), std::ios::binary) << text;
    REQUIRE(gz::fitWindow(game.window(), before, kSecond, false) == 0);
    setup.input.saved.clear();
    setup.start();
    setup.keeper->update(setup.input);
    giveTime();
    CHECK(isAt(game.window(), kSecond));
    CHECK_FALSE(setup.hasJournal());
}

TEST_CASE("keeper: two games, each on its monitor") {
    Setup setup;
    const DummyGame first;
    const DummyGame second;
    setup.add(first, kExe, kBorderless, 1);
    setup.add(second, kOther, kBorderless, 2);
    CHECK(setup.reaches(kExe, GameState::Fitted));
    CHECK(setup.reaches(kOther, GameState::Fitted));
    CHECK(gz::isFitted(first.window(), kFirst));
    CHECK(gz::isFitted(second.window(), kSecond));
}

TEST_CASE("keeper: a hung game does not hold up the others") {
    Setup setup;
    DummyGame hung;
    hung.hang();
    const DummyGame game;
    setup.add(hung, kExe, kBorderless, 1);
    setup.add(game, kOther, kBorderless, 2);
    const auto start = std::chrono::steady_clock::now();
    CHECK(setup.reaches(kOther, GameState::Fitted));
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(1));
    // The other game may be ready one look earlier than this one.
    CHECK(eventually([&] { return setup.statusOf(kExe).error == ERROR_TIMEOUT; }));
    // It gets its turn when it is back.
    hung.wake();
    CHECK(eventually([&] { return gz::isFitted(hung.window(), kFirst); }));
    CHECK(eventually([&] { return setup.statusOf(kExe).error == 0; }));
}

TEST_CASE("keeper: stop() does not wait for a hung game") {
    Setup setup;
    DummyGame game;
    setup.add(game, kExe, kBorderless);
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    game.hang();
    const auto start = std::chrono::steady_clock::now();
    CHECK_FALSE(setup.keeper->stop(std::chrono::seconds(3)));
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(3500));
    CHECK(setup.hasJournal());  // For the next start.
}

TEST_CASE("keeper: a game that is busy after it has moved is not given up") {
    Setup setup;
    DummyGame game;
    setup.add(game, kExe, kBorderless);
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    game.moveAndHang();
    CHECK(eventually([&] { return setup.statusOf(kExe).error == ERROR_TIMEOUT; }));
    Sleep(800);  // Many more tries than a game that fights back gets.
    CHECK(setup.statusOf(kExe).state == GameState::Fitted);
    game.wake();
    CHECK(eventually([&] { return gz::isFitted(game.window(), kFirst); }));
}

TEST_CASE("keeper: a window that is hidden for a moment is still given back") {
    Setup setup;
    const DummyGame game;
    const WindowState before = readWindow(game.window()).value();
    setup.add(game, kExe, kBorderless);
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    ShowWindow(game.window(), SW_HIDE);
    giveTime();
    ShowWindow(game.window(), SW_SHOWNA);
    giveTime();
    CHECK(gz::isFitted(game.window(), kFirst));
    CHECK(setup.keeper->stop(std::chrono::seconds(3)));
    CHECK(isAsBefore(game.window(), before));
}

TEST_CASE("keeper: a thread that is stuck is waited for only once") {
    Setup setup;
    const DummyGame game;
    setup.desktop->steamGames[kExe] = 5;
    setup.add(game, kExe, {.keepRunning = true});
    REQUIRE(eventually([&] { return setup.look(&Desktop::controller).size() == 1; }));
    {
        const std::scoped_lock lock(setup.desktop->mutex);
        setup.desktop->steamDelay = 1500;
    }
    CHECK_FALSE(setup.keeper->stop(std::chrono::milliseconds(200)));
    const auto start = std::chrono::steady_clock::now();
    setup.keeper.reset();
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::milliseconds(500));
    // It goes on by itself, and needs the folder until then.
    CHECK(eventually([&] { return setup.look(&Desktop::controller).size() == 2; }));
    CHECK(eventually([&] { return !setup.hasJournal(); }));
}

TEST_CASE("keeper: a scaled game waits for the user") {
    const PerMonitorDpi dpi;
    const OffScreen low = offScreen(false, {900, 600});
    const OffScreen high = offScreen(true, {1920, 1080});
    if (low.dpi == high.dpi) {
        MESSAGE("skipped, as all monitors have the same scaling");
        return;
    }
    Setup setup;
    setup.input.monitors = {monitorAt(high.bounds, 1)};
    DummyGame::Options options;
    options.bounds = low.bounds;
    options.dpiUnaware = true;
    const DummyGame game(options);
    const WindowState before = readWindow(game.window()).value();
    setup.add(game, kExe, kBorderless);
    CHECK(setup.reaches(kExe, GameState::NeedsScalingChoice));
    CHECK(setup.statusOf(kExe).scaled);
    CHECK_FALSE(setup.statusOf(kExe).needsRestart);
    giveTime();
    CHECK(isAsBefore(game.window(), before));

    SUBCASE("the shortcut does not get around it") {
        setup.setFront(game.window());
        giveTime();
        setup.pressHotkey();
        CHECK(eventually([&] {
            const auto notices = setup.keeper->takeNotices();
            return notices.size() == 1 &&
                   notices[0].kind == KeeperNotice::Kind::NeedsScalingChoice &&
                   notices[0].exePath == kExe;
        }));
        giveTime();
        CHECK(isAsBefore(game.window(), before));
    }
    SUBCASE("use anyway") {
        setup.setOptions(0, {.borderless = true, .scalingAccepted = true});
        CHECK(setup.reaches(kExe, GameState::Fitted));
        CHECK(gz::isFitted(game.window(), high.bounds));
    }
    SUBCASE("fixed, from the next start of the game") {
        {
            const std::scoped_lock lock(setup.desktop->mutex);
            setup.desktop->scalingFlags.insert(kExe);
        }
        setup.keeper->update(setup.input);
        CHECK(eventually([&] { return setup.statusOf(kExe).needsRestart; }));
        CHECK(setup.statusOf(kExe).state == GameState::NeedsScalingChoice);
    }
}

TEST_CASE("keeper: a game run as administrator is told about once") {
    Setup setup;
    const DummyGame game;
    const WindowState before = readWindow(game.window()).value();
    setup.desktop->elevated.insert(game.pid());
    setup.add(game, kExe, {.borderless = true, .keepRunning = true});
    CHECK(setup.reaches(kExe, GameState::NeedsAdmin));
    CHECK(setup.statusOf(kExe).needsAdmin);
    setup.setFront(game.window());
    giveTime();
    setup.setFront(kBrowser);
    giveTime();
    const auto notices = setup.keeper->takeNotices();
    REQUIRE(notices.size() == 1);
    CHECK(notices[0].kind == KeeperNotice::Kind::NeedsAdmin);
    CHECK(notices[0].exePath == kExe);
    CHECK(isAsBefore(game.window(), before));
}

TEST_CASE("keeper: a game is kept running when the user goes elsewhere") {
    Setup setup;
    DummyGame game;
    setup.add(game, kExe, kKeepRunning);
    giveTime();
    game.takeMessages();

    setup.setFront(game.window());
    giveTime();
    CHECK(game.takeMessages().empty());
    setup.setFront(kBrowser);
    giveTime();
    CHECK(idsOf(game.takeMessages()) == kActive);
    giveTime();
    CHECK(game.takeMessages().empty());

    SUBCASE("until the option is turned off") {
        setup.setOptions(0, {});
        giveTime();
        CHECK(game.takeMessages().empty());  // Until the user has been there again.
        setup.setFront(game.window());
        giveTime();
        setup.setFront(kBrowser);
        giveTime();
        CHECK(game.takeMessages().empty());
    }
    SUBCASE("also after unpauz0r has stopped") {
        setup.keeper->stop(std::chrono::seconds(3));
        CHECK(game.takeMessages().empty());
    }
    SUBCASE("also if unpauz0r stops while Windows is locked") {
        setup.post(WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK);
        giveTime();
        CHECK(idsOf(game.takeMessages()) == kInactive);
        setup.keeper->stop(std::chrono::seconds(3));
        giveTime();
        CHECK(idsOf(game.takeMessages()) == kActive);
    }
    SUBCASE("also if the user comes back to it right after unlocking") {
        setup.post(WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK);
        giveTime();
        CHECK(idsOf(game.takeMessages()) == kInactive);
        setup.setFront(game.window());
        setup.post(WM_WTSSESSION_CHANGE, WTS_SESSION_UNLOCK);
        giveTime();
        CHECK(idsOf(game.takeMessages()) == kActive);
    }
    SUBCASE("while Windows is not locked") {
        setup.post(WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK);
        giveTime();
        CHECK(idsOf(game.takeMessages()) == kInactive);
        setup.post(WM_WTSSESSION_CHANGE, WTS_SESSION_UNLOCK);
        giveTime();
        CHECK(idsOf(game.takeMessages()) == kActive);
    }
}

// The launcher is used with the controller, and a game that believes that it is active hears that too.
TEST_CASE("keeper: a game is not told that it is active while the launcher is open") {
    Setup setup;
    DummyGame game;
    setup.add(game, kExe, kKeepRunning);
    setup.setFront(game.window());
    giveTime();
    game.takeMessages();
    SUBCASE("opened over the game") {
        setup.keeper->setCovered(true);
        setup.setFront(kBrowser);  // The launcher.
        giveTime();
        CHECK(game.takeMessages().empty());
        setup.setFront(game.window());
        setup.keeper->setCovered(false);
        giveTime();
        CHECK(game.takeMessages().empty());  // Windows tells it.
        setup.setFront(kBrowser);
        giveTime();
        CHECK(idsOf(game.takeMessages()) == kActive);
    }
    SUBCASE("opened while the user is elsewhere") {
        setup.setFront(kBrowser);
        giveTime();
        CHECK(idsOf(game.takeMessages()) == kActive);
        setup.keeper->setCovered(true);
        giveTime();
        CHECK(idsOf(game.takeMessages()) == kInactive);
        setup.keeper->setCovered(false);
        giveTime();
        CHECK(idsOf(game.takeMessages()) == kActive);
    }
}

TEST_CASE("keeper: the launcher stays above a game, and may hold the mouse") {
    Setup setup;
    const DummyGame game;
    setup.add(game, kExe, {.borderless = true, .keepAbove = true, .keepRunning = true});
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    setup.setFront(game.window());
    giveTime();
    setup.keeper->setCovered(true);
    setup.setFront(kBrowser);
    giveTime();
    // Windows takes this from a game when another one is in front, and the keeper gives it back.
    SetWindowPos(game.window(), HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    {
        const std::scoped_lock lock(setup.desktop->mutex);
        setup.desktop->clip = {-19900, -19900, -19500, -19500};
    }
    const auto isAbove = [&] {
        return (GetWindowLongPtrW(game.window(), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    };
    giveTime();
    CHECK_FALSE(isAbove());
    CHECK(setup.look(&Desktop::clip).right == -19500);
    setup.keeper->setCovered(false);
    CHECK(eventually(isAbove));
}

TEST_CASE("keeper: locking pauses a game that the user has not been to, if it is newer than unpauz0r") {
    const auto lockAndUnlock = [](Setup& setup, DummyGame& game) {
        giveTime();
        game.takeMessages();
        setup.post(WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK);
        giveTime();
        const std::vector<UINT> locked = idsOf(game.takeMessages());
        setup.post(WM_WTSSESSION_CHANGE, WTS_SESSION_UNLOCK);
        giveTime();
        return std::pair(locked, idsOf(game.takeMessages()));
    };
    SUBCASE("newer") {
        Setup setup;
        DummyGame game;
        setup.add(game, kExe, kKeepRunning);
        const auto [locked, unlocked] = lockAndUnlock(setup, game);
        CHECK(locked == kInactive);
        CHECK(unlocked == kActive);
    }
    SUBCASE("older, so it may be paused already") {
        DummyGame game;
        Sleep(50);
        Setup setup;
        setup.add(game, kExe, kKeepRunning);
        const auto [locked, unlocked] = lockAndUnlock(setup, game);
        CHECK(locked.empty());
        CHECK(unlocked.empty());
    }
}

TEST_CASE("keeper: a game with anti-cheat is kept running only after the user has accepted") {
    Setup setup;
    const TempDir folder;
    fs::create_directory(folder.path() / L"BattlEye");
    const std::wstring exe = folder.path() / L"game.exe";
    DummyGame game;
    setup.add(game, exe, {.borderless = true, .keepRunning = true, .controller = false});
    CHECK(setup.reaches(exe, GameState::Fitted));
    CHECK(setup.statusOf(exe).antiCheat == std::optional<std::wstring>(L"BattlEye"));
    CHECK(setup.statusOf(exe).keepRunningPaused);
    setup.setFront(game.window());
    giveTime();
    game.takeMessages();
    setup.setFront(kBrowser);
    giveTime();
    CHECK(game.takeMessages().empty());

    setup.setOptions(0, {.borderless = true, .keepRunning = true, .controller = false,
                         .antiCheatAccepted = true});
    giveTime();
    CHECK(idsOf(game.takeMessages()) == kActive);
    CHECK_FALSE(setup.statusOf(exe).keepRunningPaused);
}

TEST_CASE("keeper: the mouse is held only while the game is in front") {
    Setup setup;
    const DummyGame game;
    setup.add(game, kExe, {.borderless = true, .lockMouse = true});
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    const auto clipIs = [&](const RECT& area) {
        return eventually([&] {
            const RECT clip = setup.look(&Desktop::clip);
            return EqualRect(&clip, &area) != 0;
        });
    };
    giveTime();
    CHECK(clipIs(kDesktop));
    setup.setFront(game.window());
    CHECK(clipIs(kFirst));

    {
        const std::scoped_lock lock(setup.desktop->mutex);
        setup.desktop->clip = kDesktop;
    }
    CHECK(clipIs(kFirst));
    constexpr RECT tighter{-23900, -23900, -23000, -23000};
    {
        const std::scoped_lock lock(setup.desktop->mutex);
        setup.desktop->clip = tighter;
    }
    giveTime();
    CHECK(clipIs(tighter));

    SUBCASE("another app comes in front") { setup.setFront(kBrowser); }
    SUBCASE("the option is turned off") { setup.setOptions(0, kBorderless); }
    SUBCASE("unpauz0r stops") { setup.keeper->stop(std::chrono::seconds(3)); }
    CHECK(clipIs(kDesktop));
}

TEST_CASE("keeper: a game in the background may not hold the mouse") {
    Setup setup;
    const DummyGame game;
    setup.add(game, kExe, kKeepRunning);
    setup.setFront(game.window());
    giveTime();
    setup.setFront(kBrowser);
    giveTime();
    const auto setClip = [&](const RECT& area) {
        const std::scoped_lock lock(setup.desktop->mutex);
        setup.desktop->clip = area;
    };
    setClip({-19900, -19900, -19500, -19500});
    CHECK(eventually([&] { return setup.look(&Desktop::clip).right == kDesktop.right; }));
    SUBCASE("again and again, which is told once") {
        const auto linesIn = [&] {
            std::ifstream file(setup.dir.path() / L"debug.log");
            int count = 0;
            for (std::string line; std::getline(file, line);) {
                count += line.find("held in the background") != std::string::npos ? 1 : 0;
            }
            return count;
        };
        REQUIRE(gz::log::file().open(setup.dir.path(), setup.dir.path()));
        for (int i = 0; i < 5; ++i) {
            setClip({-19900, -19900, -19500, -19500});
            CHECK(eventually([&] {
                return setup.look(&Desktop::clip).right == kDesktop.right;
            }));
        }
        gz::log::file().close();
        CHECK(linesIn() == 1);
    }
    setClip({100, 100, 500, 500});
    giveTime();
    CHECK(setup.look(&Desktop::clip).right == 500);
}

TEST_CASE("keeper: the controller stays with the game that was last in front") {
    Setup setup;
    setup.desktop->steamGames = {{kExe, 77}, {kOther, 88}};
    constexpr GameOptions options{.keepRunning = true};
    const auto told = [&](const std::vector<uint32_t>& expected) {
        return eventually([&] { return setup.look(&Desktop::controller) == expected; });
    };
    auto first = std::make_unique<DummyGame>();
    const DummyGame second;
    setup.add(*first, kExe, options);
    CHECK(told({77}));
    CHECK(setup.hasJournal());
    setup.add(second, kOther, options);
    setup.setFront(second.window());
    CHECK(told({77, 88}));
    setup.setFront(kBrowser);
    giveTime();
    setup.setFront(first->window());
    CHECK(told({77, 88, 77}));
    setup.setFront(kBrowser);
    giveTime();
    CHECK(told({77, 88, 77}));

    first.reset();
    CHECK(told({77, 88, 77, 88}));
    setup.setOptions(1, {.keepRunning = true, .controller = false});
    CHECK(told({77, 88, 77, 88, 0}));
    CHECK(eventually([&] { return !setup.hasJournal(); }));
    giveTime();
    CHECK(told({77, 88, 77, 88, 0}));
}

TEST_CASE("keeper: the controller is given back at the end") {
    Setup setup;
    setup.desktop->steamGames = {{kExe, 77}};
    const DummyGame game;
    setup.add(game, kExe, {.keepRunning = true});
    REQUIRE(eventually([&] { return setup.look(&Desktop::controller).size() == 1; }));
    setup.keeper->stop(std::chrono::seconds(3));
    CHECK(setup.look(&Desktop::controller) == std::vector<uint32_t>{77, 0});
}

// Steam loses one of two messages that come at once, and the start of the next game comes first.
TEST_CASE("keeper: a Steam that is busy is told later, also if no game runs any more") {
    Setup setup;
    SUBCASE("at once") {}
    SUBCASE("on a slow PC") {
        setup.set(&Desktop::steamDelay, DWORD{300});  // Longer than until the next try.
    }
    setup.set(&Desktop::steamGames, std::map<std::wstring, uint32_t>{{kExe, 77}});
    setup.set(&Desktop::steamPid, std::optional<DWORD>(4711));
    const auto told = [&](const std::vector<uint32_t>& expected) {
        return eventually([&] { return setup.look(&Desktop::controller) == expected; });
    };
    {
        const DummyGame game;
        setup.set(&Desktop::steamBusy, 1);
        setup.add(game, kExe, {.keepRunning = true});
        CHECK(told({77}));
        setup.set(&Desktop::steamBusy, 2);
    }
    CHECK(told({77, 0}));
}

TEST_CASE("keeper: a Steam run as administrator is not told about the controller") {
    Setup setup;
    setup.desktop->steamGames = {{kExe, 77}};
    setup.desktop->steamPid = 4711;
    setup.desktop->elevated.insert(4711);
    const DummyGame game;
    setup.add(game, kExe, {.keepRunning = true});
    CHECK(eventually([&] {
        return setup.statusOf(kExe).controllerNeedsAdmin;
    }));
    CHECK(setup.statusOf(kExe).steam.appId == 77);
    giveTime();
    CHECK(setup.look(&Desktop::controller).empty());
}

TEST_CASE("keeper: the shortcut switches the game in front, for this run only") {
    Setup setup;
    const DummyGame game;
    const WindowState before = readWindow(game.window()).value();
    setup.add(game, kExe, kBorderless);
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    setup.setFront(game.window());
    giveTime();

    setup.pressHotkey();
    CHECK(eventually([&] { return isAsBefore(game.window(), before); }));
    giveTime();
    CHECK(isAsBefore(game.window(), before));
    setup.pressHotkey();
    CHECK(eventually([&] { return gz::isFitted(game.window(), kFirst); }));
}

TEST_CASE("keeper: the shortcut from another app shows the game in its own window") {
    Setup setup;
    const DummyGame game;
    const WindowState before = readWindow(game.window()).value();
    setup.add(game, kExe, kBorderless);
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    setup.setFront(game.window());
    giveTime();
    setup.setFront(kBrowser);
    giveTime();
    setup.pressHotkey();
    CHECK(eventually([&] { return setup.look(&Desktop::broughtToFront) == game.window(); }));
    CHECK(isAsBefore(game.window(), before));

    // Filling a screen does not take the user away from the other app.
    setup.setFront(kBrowser);
    giveTime();
    {
        const std::scoped_lock lock(setup.desktop->mutex);
        setup.desktop->broughtToFront = nullptr;
    }
    setup.pressHotkey();
    CHECK(eventually([&] { return gz::isFitted(game.window(), kFirst); }));
    giveTime();
    CHECK(setup.look(&Desktop::broughtToFront) == nullptr);
}

TEST_CASE("keeper: the shortcut fits a game that is not saved to its own screen") {
    Setup setup;
    const DummyGame game;
    const WindowState before = readWindow(game.window()).value();
    // The monitor it is on, as Windows sees it.
    const Monitor on = monitorAt(before.bounds, 3);
    MONITORINFO info{sizeof(info)};
    REQUIRE(GetMonitorInfoW(on.handle, &info));
    // Not its real place, which the user would see.
    setup.input.monitors = {{on.id, on.handle, kSecond, false}};
    setup.run(game, kExe);
    setup.setFront(game.window());
    giveTime();
    CHECK(isAsBefore(game.window(), before));
    setup.pressHotkey();
    CHECK(eventually([&] { return gz::isFitted(game.window(), kSecond); }));
    setup.pressHotkey();
    CHECK(eventually([&] { return isAsBefore(game.window(), before); }));
}

TEST_CASE("keeper: the shortcut without a game does nothing") {
    Setup setup;
    setup.pressHotkey();
    giveTime();
    CHECK(setup.keeper->status().empty());
    CHECK(setup.keeper->takeNotices().empty());
}

TEST_CASE("keeper: the shortcut is held only while a game runs") {
    Setup setup;
    setup.keeper->update(setup.input);
    giveTime();
    CHECK_FALSE(setup.keeper->holdsHotkey(gz::ShortcutId::Borderless));
    CHECK(setup.look(&Desktop::hotkey) == gz::Shortcut{});
    {
        DummyGame game;
        setup.run(game, kExe);
        CHECK(eventually([&] { return setup.keeper->holdsHotkey(gz::ShortcutId::Borderless); }));
        CHECK(setup.look(&Desktop::hotkey) == gz::kDefaultShortcut);
    }
    setup.input.running.clear();
    setup.keeper->update(setup.input);
    CHECK(eventually([&] { return !setup.keeper->holdsHotkey(gz::ShortcutId::Borderless); }));
    CHECK(setup.look(&Desktop::hotkey) == gz::Shortcut{});
}

TEST_CASE("keeper: the shortcut can be changed and turned off") {
    Setup setup;
    DummyGame game;
    setup.run(game, kExe);
    REQUIRE(eventually([&] { return setup.keeper->holdsHotkey(gz::ShortcutId::Borderless); }));
    const gz::Shortcut other{MOD_CONTROL | MOD_SHIFT, VK_F9};
    setup.input.shortcut = other;
    setup.keeper->update(setup.input);
    CHECK(eventually([&] { return setup.look(&Desktop::hotkey) == other; }));
    CHECK(setup.keeper->holdsHotkey(gz::ShortcutId::Borderless));
    setup.input.shortcut = {};
    setup.keeper->update(setup.input);
    CHECK(eventually([&] { return !setup.keeper->holdsHotkey(gz::ShortcutId::Borderless); }));
    CHECK(setup.look(&Desktop::hotkey) == gz::Shortcut{});
}

TEST_CASE("keeper: a shortcut that is taken is tried again") {
    Setup setup;
    setup.set(&Desktop::hotkeyFree, false);
    DummyGame game;
    setup.run(game, kExe);
    giveTime();
    CHECK_FALSE(setup.keeper->holdsHotkey(gz::ShortcutId::Borderless));
    setup.set(&Desktop::hotkeyFree, true);
    setup.keeper->update(setup.input);
    CHECK(eventually([&] { return setup.keeper->holdsHotkey(gz::ShortcutId::Borderless); }));
}

TEST_CASE("keeper: sound goes to the monitor while the game is borderless") {
    Setup setup;
    DummyGame game;
    setup.add(game, kExe, {.borderless = true, .sound = true});
    CHECK(eventually([&] { return setup.outputOf(game) == L"first"; }));
    CHECK(setup.reaches(kExe, GameState::Fitted));
    CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::OnMonitor; }));

    SUBCASE("until it is turned off") {
        setup.setOptions(0, kBorderless);
        CHECK(eventually([&] { return setup.outputOf(game).empty(); }));
        CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::Default; }));
    }
    SUBCASE("until borderless is turned off") {
        setup.setOptions(0, {.sound = true});
        CHECK(eventually([&] { return setup.outputOf(game).empty(); }));
    }
    SUBCASE("until the shortcut gives it its own window, and again after") {
        setup.setFront(game.window());
        setup.pressHotkey();
        CHECK(eventually([&] { return setup.outputOf(game).empty(); }));
        setup.pressHotkey();
        CHECK(eventually([&] { return setup.outputOf(game) == L"first"; }));
    }
    SUBCASE("until unpauz0r quits") {
        REQUIRE(setup.keeper->stop(std::chrono::seconds(3)));
        CHECK(setup.outputOf(game).empty());
        CHECK_FALSE(setup.hasJournal());
    }
    SUBCASE("and to another monitor with the game") {
        setup.input.saved[0].monitor = monitorAt({}, 2).id;
        setup.keeper->update(setup.input);
        CHECK(eventually([&] { return setup.outputOf(game) == L"second"; }));
    }
    SUBCASE("unless the user chooses another one in Windows") {
        setup.set(&Desktop::chosen, {{game.pid(), L"headphones"}});
        giveTime();
        CHECK(setup.outputOf(game) == L"headphones");
        setup.setOptions(0, kBorderless);
        giveTime();
        CHECK(setup.outputOf(game) == L"headphones");
    }
}

namespace {

const gz::SoundOutput kPhones{L"phones", "", 0, L"Headphones", L"Arctis"};
const gz::SoundOutput kDesk{L"desk", "", 0, L"Speakers", L"Realtek(R) Audio"};

// Of a game with nothing else turned on.
void playOn(Setup& setup, const gz::SoundOutput& output) {
    gz::setSound(setup.input.saved[0], gz::SoundFrom::Fixed, gz::outputId(output));
    setup.input.saved[0].monitor.reset();
}

void addOutputs(Setup& setup) {
    std::vector<gz::SoundOutput> all = setup.look(&Desktop::outputs);
    all.push_back(kPhones);
    all.push_back(kDesk);
    setup.set(&Desktop::outputs, all);
}

}  // namespace

TEST_CASE("keeper: sound goes to a fixed output, whatever the window does") {
    Setup setup;
    DummyGame game;
    addOutputs(setup);
    SUBCASE("without a screen") {
        setup.add(game, kExe, {});
        playOn(setup, kPhones);
        setup.keeper->update(setup.input);
        REQUIRE(eventually([&] { return setup.outputOf(game) == L"phones"; }));
        CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::OnMonitor; }));

        SUBCASE("and to another one") {
            playOn(setup, kDesk);
            setup.keeper->update(setup.input);
            CHECK(eventually([&] { return setup.outputOf(game) == L"desk"; }));
        }
        SUBCASE("until it is that of Windows") {
            gz::setSound(setup.input.saved[0], gz::SoundFrom::WindowsDefault);
            setup.keeper->update(setup.input);
            CHECK(eventually([&] { return setup.outputOf(game).empty(); }));
        }
        SUBCASE("until unpauz0r quits") {
            REQUIRE(setup.keeper->stop(std::chrono::seconds(3)));
            CHECK(setup.outputOf(game).empty());
            CHECK_FALSE(setup.hasJournal());
        }
        SUBCASE("unless the user chooses another one in Windows") {
            setup.set(&Desktop::chosen, {{game.pid(), L"headset"}});
            giveTime();
            CHECK(setup.outputOf(game) == L"headset");
        }
        SUBCASE("while it is there, and again after") {
            const std::vector<gz::SoundOutput> all = setup.look(&Desktop::outputs);
            setup.set(&Desktop::outputs, {all[0], all[1], all[3]});
            CHECK(eventually([&] { return setup.outputOf(game).empty(); }));
            CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::NoOutput; }));
            setup.set(&Desktop::outputs, all);
            CHECK(eventually([&] { return setup.outputOf(game) == L"phones"; }));
        }
        SUBCASE("also if Windows gives it a new id") {
            std::vector<gz::SoundOutput> all = setup.look(&Desktop::outputs);
            all[2].id = L"phones again";
            setup.set(&Desktop::outputs, all);
            CHECK(eventually([&] { return setup.outputOf(game) == L"phones again"; }));
        }
    }
    SUBCASE("also after the shortcut has given the game its own window") {
        setup.add(game, kExe, kBorderless);
        gz::setSound(setup.input.saved[0], gz::SoundFrom::Fixed, gz::outputId(kPhones));
        setup.keeper->update(setup.input);
        REQUIRE(eventually([&] { return setup.outputOf(game) == L"phones"; }));
        REQUIRE(setup.reaches(kExe, GameState::Fitted));
        setup.setFront(game.window());
        setup.pressHotkey();
        REQUIRE(setup.reaches(kExe, GameState::Idle));
        giveTime();
        CHECK(setup.outputOf(game) == L"phones");
    }
}

TEST_CASE("keeper: a game that has to be started again for its fixed output") {
    Setup setup;
    DummyGame game;
    addOutputs(setup);
    setup.set(&Desktop::playing, {{game.pid(), L"pc"}});
    setup.add(game, kExe, {});
    playOn(setup, kPhones);
    setup.keeper->update(setup.input);
    CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::NextStart; }));
    const auto notices = setup.keeper->takeNotices();
    REQUIRE(notices.size() == 1);
    CHECK(notices[0].kind == KeeperNotice::Kind::SoundNextStart);
}

TEST_CASE("keeper: a game that stays with the output it has started with") {
    Setup setup;
    DummyGame game;
    const GameOptions options{.borderless = true, .sound = true};
    SUBCASE("on another one needs a new start, and has the monitor for it") {
        setup.set(&Desktop::playing, {{game.pid(), L"pc"}});
        setup.add(game, kExe, options);
        CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::NextStart; }));
        CHECK(setup.outputOf(game) == L"first");
        const auto notices = setup.keeper->takeNotices();
        REQUIRE(notices.size() == 1);
        CHECK(notices[0].kind == KeeperNotice::Kind::SoundNextStart);
        CHECK(notices[0].exePath == kExe);
        // Its own window is only for now, but the output for the next start.
        REQUIRE(setup.reaches(kExe, GameState::Fitted));
        setup.setFront(game.window());
        setup.pressHotkey();
        REQUIRE(setup.reaches(kExe, GameState::Idle));
        giveTime();
        CHECK(setup.outputOf(game) == L"first");
        CHECK(setup.look(&Desktop::choices) == std::vector<std::wstring>{L"first"});
        setup.setOptions(0, kBorderless);
        CHECK(eventually([&] { return setup.outputOf(game).empty(); }));
        setup.setOptions(0, options);
        CHECK(eventually([&] { return setup.outputOf(game) == L"first"; }));
        giveTime();
        CHECK(setup.keeper->takeNotices().empty());
    }
    SUBCASE("on the monitor keeps it for the next start after the shortcut") {
        setup.set(&Desktop::playing, {{game.pid(), L"first"}});
        setup.add(game, kExe, options);
        CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::OnMonitor; }));
        REQUIRE(setup.reaches(kExe, GameState::Fitted));
        setup.setFront(game.window());
        setup.pressHotkey();
        REQUIRE(setup.reaches(kExe, GameState::Idle));
        CHECK(eventually([&] {
            return setup.look(&Desktop::choices) == std::vector<std::wstring>{L"first", L"", L"first"};
        }));
        giveTime();
        CHECK(setup.outputOf(game) == L"first");
        REQUIRE(setup.keeper->stop(std::chrono::seconds(3)));
        CHECK(setup.outputOf(game).empty());
        CHECK(setup.keeper->takeNotices().empty());
    }
}

TEST_CASE("keeper: a game that picks its own output is not to be started again and again") {
    Setup setup;
    const GameOptions options{.borderless = true, .sound = true};
    {
        DummyGame first;
        setup.set(&Desktop::playing, {{first.pid(), L"headset"}});
        setup.add(first, kExe, options);
        CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::NextStart; }));
        CHECK(setup.keeper->takeNotices().size() == 1);
    }
    setup.input.running.clear();
    setup.keeper->update(setup.input);
    giveTime();
    DummyGame second;
    setup.set(&Desktop::chosen, {{second.pid(), L"first"}});
    setup.set(&Desktop::playing, {{second.pid(), L"headset"}});
    setup.run(second, kExe);
    CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::OwnOutput; }));
    CHECK(setup.keeper->takeNotices().empty());
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    // Nor after the shortcut, which gives it the default for a moment.
    setup.setFront(second.window());
    setup.pressHotkey();
    CHECK(eventually([&] { return setup.outputOf(second).empty(); }));
    setup.pressHotkey();
    CHECK(eventually([&] { return setup.outputOf(second) == L"first"; }));
    CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::OwnOutput; }));
    CHECK(setup.keeper->takeNotices().empty());
}

TEST_CASE("keeper: sound that comes late, or that the user has moved") {
    Setup setup;
    DummyGame game;
    setup.set(&Desktop::playing, {{game.pid(), L"pc"}});
    setup.add(game, kExe, {.borderless = true, .sound = true});
    SUBCASE("late") {
        CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::NextStart; }));
        setup.set(&Desktop::playing, {{game.pid(), L"first"}});
        CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::OnMonitor; }));
        // So it does move, and the shortcut takes it along.
        REQUIRE(setup.reaches(kExe, GameState::Fitted));
        setup.setFront(game.window());
        setup.pressHotkey();
        CHECK(eventually([&] { return setup.outputOf(game).empty(); }));
        setup.set(&Desktop::playing, {{game.pid(), L"pc"}});
        giveTime();
        CHECK(setup.outputOf(game).empty());
    }
    SUBCASE("moved by the user") {
        REQUIRE(eventually([&] { return setup.outputOf(game) == L"first"; }));
        setup.set(&Desktop::chosen, {{game.pid(), L"headphones"}});
        giveTime();
        CHECK(setup.statusOf(kExe).sound != SoundState::NextStart);
        CHECK(setup.keeper->takeNotices().empty());
    }
}

TEST_CASE("keeper: a game in fullscreen on its monitor by itself has its sound there") {
    Setup setup;
    DummyGame::Options options;
    options.bounds = kFirst;
    DummyGame game(options);
    setup.desktop->exclusive = game.window();
    setup.add(game, kExe, {.borderless = true, .sound = true});
    CHECK(setup.reaches(kExe, GameState::ExclusiveFullscreen));
    giveTime();
    CHECK(setup.outputOf(game) == L"first");
    CHECK(setup.look(&Desktop::choices) == std::vector<std::wstring>{L"first"});
    CHECK(setup.statusOf(kExe).sound == SoundState::OnMonitor);
}

TEST_CASE("keeper: a game whose sound moves is not looked at for long") {
    Setup setup;
    DummyGame game;
    setup.set(&Desktop::playing, {{game.pid(), L"first"}});
    setup.add(game, kExe, {.borderless = true, .sound = true});
    REQUIRE(eventually([&] { return setup.look(&Desktop::playLooks) > 0; }));
    giveTime();
    CHECK(setup.look(&Desktop::playLooks) == 1);
    CHECK(setup.statusOf(kExe).sound == SoundState::OnMonitor);
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    setup.setFront(game.window());
    setup.pressHotkey();
    CHECK(eventually([&] { return setup.outputOf(game).empty(); }));
    setup.set(&Desktop::playing, {{game.pid(), L"pc"}});
    giveTime();
    CHECK(setup.outputOf(game).empty());
}

TEST_CASE("keeper: sound is chosen anew when the output comes back") {
    Setup setup;
    DummyGame game;
    setup.add(game, kExe, {.borderless = true, .sound = true});
    REQUIRE(eventually([&] { return setup.outputOf(game) == L"first"; }));
    const std::vector<gz::SoundOutput> all = setup.look(&Desktop::outputs);
    setup.set(&Desktop::outputs, {all[1]});
    CHECK(eventually([&] { return setup.outputOf(game).empty(); }));
    CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::NoOutput; }));
    setup.set(&Desktop::outputs, all);
    CHECK(eventually([&] { return setup.outputOf(game) == L"first"; }));
    CHECK(setup.look(&Desktop::choices) == std::vector<std::wstring>{L"first", L"", L"first"});
}

TEST_CASE("keeper: looks at the outputs when Windows tells of a change, else seldom") {
    Setup setup;
    DummyGame game;
    setup.add(game, kExe, {.borderless = true, .sound = true});
    REQUIRE(eventually([&] { return setup.outputOf(game) == L"first"; }));
    Sleep(400);
    const int before = setup.look(&Desktop::outputLooks);
    Sleep(600);
    CHECK(setup.look(&Desktop::outputLooks) - before <= 2);
    const std::vector<gz::SoundOutput> all = setup.look(&Desktop::outputs);
    SUBCASE("told") {}
    SUBCASE("missed") { setup.set(&Desktop::tellsOfOutputs, false); }
    setup.set(&Desktop::outputs, {all[1]});
    CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::NoOutput; }));
}

TEST_CASE("keeper: sound stays where it is") {
    Setup setup;
    DummyGame game;
    SUBCASE("if the option is off") {
        setup.add(game, kExe, kBorderless);
        REQUIRE(setup.reaches(kExe, GameState::Fitted));
        CHECK(setup.statusOf(kExe).sound == SoundState::Default);
    }
    SUBCASE("if the monitor has no output") {
        setup.set(&Desktop::outputs, {});
        setup.add(game, kExe, {.borderless = true, .sound = true});
        CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::NoOutput; }));
    }
    SUBCASE("if there are twins") {
        setup.set(&Desktop::outputs, {{L"a", "TST", 1}, {L"b", "TST", 1}});
        setup.add(game, kExe, {.borderless = true, .sound = true});
        CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::Ambiguous; }));
    }
    SUBCASE("until it plays something") {
        setup.set(&Desktop::silent, {game.pid()});
        setup.add(game, kExe, {.borderless = true, .sound = true});
        CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::Waiting; }));
        CHECK_FALSE(setup.keeper->toUndo().contains(kExe));
        setup.set(&Desktop::silent, {});
        CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::OnMonitor; }));
        CHECK(setup.outputOf(game) == L"first");
        return;
    }
    SUBCASE("if Windows refuses, until it does not") {
        setup.set(&Desktop::soundError, DWORD{ERROR_ACCESS_DENIED});
        setup.add(game, kExe, {.borderless = true, .sound = true});
        CHECK(eventually([&] { return setup.statusOf(kExe).sound == SoundState::Failed; }));
        CHECK(setup.look(&Desktop::choices).empty());
        setup.set(&Desktop::soundError, DWORD{0});
        CHECK(eventually([&] { return setup.outputOf(game) == L"first"; }));
        return;
    }
    giveTime();
    CHECK(setup.look(&Desktop::choices).empty());
}

TEST_CASE("keeper: what Windows still remembers from the last run of a game is taken back") {
    Setup setup;
    {
        DummyGame first;
        setup.add(first, kExe, {.borderless = true, .sound = true});
        REQUIRE(eventually([&] { return setup.outputOf(first) == L"first"; }));
    }
    setup.input.running.clear();
    setup.setOptions(0, kBorderless);  // While it does not run.
    giveTime();
    CHECK(setup.hasJournal());
    DummyGame second;
    SUBCASE("by the same unpauz0r") {}
    SUBCASE("by the next one") {
        setup.keeper.reset();
        setup.start();
    }
    setup.set(&Desktop::chosen, {{second.pid(), L"first"}});
    setup.run(second, kExe);
    CHECK(eventually([&] { return setup.outputOf(second).empty(); }));
    CHECK(setup.look(&Desktop::choices).back().empty());
}

TEST_CASE("keeper: the shortcut mutes the game that was last in front") {
    Setup setup;
    DummyGame game;
    DummyGame other;
    setup.set(&Desktop::playing, {{game.pid(), L"pc"}, {other.pid(), L"pc"}});
    setup.add(game, kExe, kBorderless);
    setup.run(other, kOtherExe);
    CHECK(eventually([&] { return setup.look(&Desktop::muteHotkey) == gz::kDefaultMuteShortcut; }));
    CHECK(setup.keeper->holdsHotkey(gz::ShortcutId::Mute));
    REQUIRE(setup.reaches(kExe, GameState::Fitted));
    setup.setFront(game.window());
    giveTime();
    setup.setFront(kBrowser);
    giveTime();
    setup.pressMute();
    CHECK(eventually([&] { return setup.isMuted(game); }));
    CHECK_FALSE(setup.isMuted(other));
    CHECK(eventually([&] { return setup.statusOf(kExe).muted; }));
    CHECK(setup.hasJournal());

    SUBCASE("and unmutes it") {
        setup.pressMute();
        CHECK(eventually([&] { return !setup.isMuted(game); }));
        CHECK(eventually([&] { return !setup.statusOf(kExe).muted; }));
    }
    SUBCASE("also what it starts to play later") {
        setup.set(&Desktop::muted, {});
        CHECK(eventually([&] { return setup.isMuted(game); }));
    }
    SUBCASE("until unpauz0r quits") {
        REQUIRE(setup.keeper->stop(std::chrono::seconds(3)));
        CHECK_FALSE(setup.isMuted(game));
        CHECK_FALSE(setup.hasJournal());
    }
}

TEST_CASE("keeper: muted by the app") {
    Setup setup;
    DummyGame game;
    DummyGame other;
    setup.set(&Desktop::playing, {{game.pid(), L"pc"}, {other.pid(), L"pc"}});
    setup.run(game, kExe);
    setup.run(other, kOtherExe);
    // The other one was in front, so the shortcut would be for it.
    setup.setFront(other.window());
    giveTime();
    setup.keeper->toggleMute(kExe);
    CHECK(eventually([&] { return setup.isMuted(game); }));
    CHECK(eventually([&] { return setup.statusOf(kExe).muted; }));
    CHECK_FALSE(setup.isMuted(other));
    setup.keeper->toggleMute(L"C:\\not\\there.exe");
    giveTime();
    CHECK(setup.isMuted(game));
    CHECK_FALSE(setup.isMuted(other));
    setup.keeper->toggleMute(kExe);
    CHECK(eventually([&] { return !setup.isMuted(game); }));
    CHECK(eventually([&] { return !setup.statusOf(kExe).muted; }));
}

TEST_CASE("keeper: a game that is closed while muted is not muted the next time") {
    Setup setup;
    {
        DummyGame first;
        setup.set(&Desktop::playing, {{first.pid(), L"pc"}});
        setup.run(first, kExe);
        setup.setFront(first.window());
        giveTime();
        setup.pressMute();
        REQUIRE(eventually([&] { return setup.isMuted(first); }));
        CHECK(eventually([&] { return setup.statusOf(kExe).muted; }));
    }
    CHECK(eventually([&] { return setup.look(&Desktop::muted).empty(); }));
    CHECK(eventually([&] { return !setup.hasJournal(); }));
}

TEST_CASE("keeper: mute is undone on each output, also on one that is gone for a while") {
    Setup setup;
    auto game = std::make_unique<DummyGame>();
    setup.set(&Desktop::playing, {{game->pid(), L"tv"}});
    setup.run(*game, kExe);
    setup.setFront(game->window());
    giveTime();
    setup.pressMute();
    REQUIRE(eventually([&] { return setup.isMuted(*game, L"tv"); }));
    // The TV is unplugged, so the sound goes on elsewhere.
    setup.set(&Desktop::playing, {{game->pid(), L"pc"}});
    CHECK(eventually([&] { return setup.isMuted(*game, L"pc"); }));
    setup.pressMute();
    CHECK(eventually([&] { return !setup.isMuted(*game, L"pc"); }));
    CHECK(setup.isMuted(*game, L"tv"));
    CHECK(setup.hasJournal());
    CHECK(eventually([&] { return !setup.statusOf(kExe).muted; }));

    SUBCASE("while the game runs") {
        setup.set(&Desktop::playing, {{game->pid(), L"tv"}});
        CHECK(eventually([&] { return !setup.isMuted(*game, L"tv"); }));
        CHECK(eventually([&] { return !setup.hasJournal(); }));
        // What the user then does in Windows is left alone.
        setup.set(&Desktop::muted, {{game->pid(), L"tv"}});
        giveTime();
        CHECK(setup.isMuted(*game, L"tv"));
    }
    SUBCASE("while the game runs, by the next unpauz0r") {
        setup.keeper.reset();
        CHECK(setup.hasJournal());
        setup.start();
        setup.keeper->update(setup.input);
        setup.set(&Desktop::playing, {{game->pid(), L"tv"}});
        CHECK(eventually([&] { return !setup.isMuted(*game, L"tv"); }));
    }
    SUBCASE("in the next run of the game") {
        setup.input.running.clear();
        game = std::make_unique<DummyGame>();
        setup.set(&Desktop::muted, {{game->pid(), L"tv"}});
        CHECK(setup.keeper->toUndo().contains(kExe));
        setup.run(*game, kExe);
        giveTime();
        CHECK(setup.isMuted(*game, L"tv"));
        setup.set(&Desktop::playing, {{game->pid(), L"tv"}});
        CHECK(eventually([&] { return !setup.isMuted(*game, L"tv"); }));
        CHECK(eventually([&] { return setup.keeper->toUndo().empty(); }));
    }
}

TEST_CASE("keeper: Windows is told to use the default also while the output is gone") {
    Setup setup;
    DummyGame game;
    setup.add(game, kExe, {.borderless = true, .sound = true});
    REQUIRE(eventually([&] { return setup.outputOf(game) == L"first"; }));
    CHECK(setup.keeper->toUndo().contains(kExe));
    const std::vector<gz::SoundOutput> all = setup.look(&Desktop::outputs);
    setup.set(&Desktop::outputs, {all[1]});
    SUBCASE("at once") {
        CHECK(eventually([&] { return setup.outputOf(game).empty(); }));
        CHECK(eventually([&] { return setup.keeper->toUndo().empty(); }));
    }
    SUBCASE("when unpauz0r quits right away") {
        REQUIRE(setup.keeper->stop(std::chrono::seconds(3)));
        CHECK(setup.outputOf(game).empty());
    }
    SUBCASE("by the next unpauz0r, if the option is off by then") {
        setup.set(&Desktop::soundError, DWORD{ERROR_ACCESS_DENIED});
        setup.keeper.reset();
        REQUIRE(setup.hasJournal());
        setup.set(&Desktop::soundError, DWORD{0});
        setup.input.saved[0].options.sound = false;
        setup.start();
        setup.keeper->update(setup.input);
        CHECK(eventually([&] { return setup.outputOf(game).empty(); }));
    }
}

TEST_CASE("keeper: a shortcut that comes while it stops is ignored") {
    Setup setup;
    DummyGame game;
    setup.set(&Desktop::playing, {{game.pid(), L"pc"}});
    setup.run(game, kExe);
    setup.setFront(game.window());
    REQUIRE(eventually([&] { return setup.keeper->holdsHotkey(gz::ShortcutId::Mute); }));
    giveTime();
    // It is still in the queue when the keeper has undone everything.
    setup.set(&Desktop::whileUnmuting, std::function<void()>([&] { setup.pressMute(); }));
    setup.pressMute();
    REQUIRE(eventually([&] { return setup.isMuted(game); }));
    REQUIRE(setup.keeper->stop(std::chrono::seconds(3)));
    setup.keeper.reset();
    CHECK_FALSE(setup.isMuted(game));
    CHECK_FALSE(setup.hasJournal());
}

TEST_CASE("keeper: the shortcut for mute without a game does nothing") {
    Setup setup;
    setup.pressMute();
    giveTime();
    CHECK(setup.keeper->status().empty());
}

namespace {

constexpr GameOptions kHelper{.keepRunning = true, .controller = false, .helper = true};

bool helperIs(const Setup& setup, HelperState state) {
    return eventually([&] { return setup.statusOf(kExe).helper == state; });
}

}  // namespace

TEST_CASE("keeper: the helper keeps a game believing that it is in front") {
    Setup setup;
    DummyGame game;
    setup.add(game, kExe, kHelper);
    REQUIRE(helperIs(setup, HelperState::Working));
    setup.setFront(game.window());
    giveTime();
    setup.setFront(kBrowser);
    giveTime();
    CHECK(game.believesInFront());
    game.takeMessages();
    gz::tellGame(game.window(), false);
    CHECK(game.takeMessages().empty());

    SUBCASE("but it still pauses while Windows is locked") {
        setup.post(WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK);
        giveTime();
        CHECK_FALSE(game.believesInFront());
        const auto told = idsOf(game.takeMessages());
        REQUIRE(told.size() >= kInactive.size());
        CHECK(std::vector(told.end() - 4, told.end()) == kInactive);
        setup.post(WM_WTSSESSION_CHANGE, WTS_SESSION_UNLOCK);
        giveTime();
        CHECK(game.believesInFront());
        CHECK(idsOf(game.takeMessages()) == kActive);
    }
    SUBCASE("but not while the launcher is open") {
        setup.keeper->setCovered(true);
        giveTime();
        CHECK_FALSE(game.believesInFront());
        setup.keeper->setCovered(false);
        giveTime();
        CHECK(game.believesInFront());
    }
    SUBCASE("until the option is turned off") {
        setup.setOptions(0, kKeepRunning);
        CHECK(helperIs(setup, HelperState::Off));
        CHECK_FALSE(game.believesInFront());
    }
    SUBCASE("until it is not to be kept running") {
        setup.setOptions(0, {.helper = true});
        CHECK(helperIs(setup, HelperState::Off));
        CHECK_FALSE(game.believesInFront());
    }
    SUBCASE("until unpauz0r stops") {
        CHECK(setup.keeper->stop(std::chrono::seconds(3)));
        CHECK_FALSE(game.believesInFront());
    }
    SUBCASE("until an anti-cheat starts") {
        setup.set(&Desktop::antiCheat, true);
        CHECK(helperIs(setup, HelperState::AntiCheat));
        CHECK_FALSE(game.believesInFront());
        setup.set(&Desktop::antiCheat, false);
        CHECK(helperIs(setup, HelperState::Working));
    }
    SUBCASE("also with a new window") {
        game.recreate();
        CHECK(eventually([&] { return game.believesInFront(); }));
        CHECK(helperIs(setup, HelperState::Working));
    }
}

TEST_CASE("keeper: the helper is not loaded without a reason or while an anti-cheat runs") {
    Setup setup;
    DummyGame game;
    SUBCASE("not turned on") {
        setup.add(game, kExe, kKeepRunning);
        giveTime();
        CHECK(setup.statusOf(kExe).helper == HelperState::Off);
    }
    SUBCASE("anti-cheat") {
        setup.set(&Desktop::antiCheat, true);
        setup.add(game, kExe, kHelper);
        CHECK(helperIs(setup, HelperState::AntiCheat));
    }
    giveTime();
    CHECK(GetPropW(game.window(), L"gamez0r.helper") == nullptr);
    CHECK_FALSE(game.believesInFront());
}

TEST_CASE("keeper: with the helper too, a game that may be paused already stays that way") {
    DummyGame game;
    Sleep(50);
    Setup setup;
    setup.add(game, kExe, kHelper);
    REQUIRE(helperIs(setup, HelperState::Working));
    giveTime();
    CHECK_FALSE(game.believesInFront());
    setup.setFront(game.window());
    giveTime();
    setup.setFront(kBrowser);
    CHECK(eventually([&] { return game.believesInFront(); }));
}

TEST_CASE("keeper: the controller stays with the desktop if a shortcut was started without Steam") {
    Setup setup;
    const DummyGame game;
    setup.set(&Desktop::steamGames, std::map<std::wstring, uint32_t>{{kExe, 7}});
    const auto after = [&](const std::vector<std::wstring>& starters) {
        setup.set(&Desktop::starters, starters);
        setup.add(game, kExe, {.keepRunning = true});
        giveTime();
        return std::pair(setup.statusOf(kExe).withoutSteam, setup.look(&Desktop::controller));
    };
    using gz::GameOrigin;
    SUBCASE("by the user") {
        const auto [without, told] = after({L"explorer.exe"});
        CHECK(without == std::optional(GameOrigin{GameOrigin::Kind::User}));
        CHECK(told.empty());
    }
    SUBCASE("by a launcher") {
        const auto [without, told] = after({L"game.exe", L"EpicGamesLauncher.exe"});
        CHECK(without == std::optional(GameOrigin{GameOrigin::Kind::Launcher, L"Epic"}));
        CHECK(told.empty());
    }
    SUBCASE("with") {
        const auto [without, told] = after({L"steam.exe"});
        CHECK_FALSE(without);
        CHECK(eventually(
            [&] { return setup.look(&Desktop::controller) == std::vector<uint32_t>{7}; }));
    }
    SUBCASE("cannot be told") {
        const auto [without, told] = after({});
        CHECK_FALSE(without);
        CHECK(eventually(
            [&] { return setup.look(&Desktop::controller) == std::vector<uint32_t>{7}; }));
    }
}
