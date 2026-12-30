#include "app/keeper.h"

#include "core/anti_cheat.h"
#include "core/focus.h"
#include "core/game_helper.h"
#include "core/game_path.h"
#include "core/game_window.h"
#include "core/journal.h"
#include "core/log.h"
#include "core/process.h"
#include "core/scaling.h"

#include <objbase.h>
#include <wtsapi32.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <format>
#include <list>
#include <mutex>
#include <utility>

namespace gz {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

constexpr wchar_t kWindowClass[] = L"unpauz0r-keeper";

constexpr UINT kInputReady = WM_APP + 1;
constexpr UINT kStop = WM_APP + 2;
constexpr UINT kToggleMute = WM_APP + 3;
constexpr UINT kCovered = WM_APP + 4;


enum Timer : UINT_PTR { kTick = 1, kMouse, kFocus, kSteam };
constexpr UINT kMouseInterval = 50;

// After another window has come in front, so that the messages of Windows about it come before ours.
constexpr milliseconds kFocusDelay{20};

// A game that minimises itself this soon after a change does so because of it.
constexpr milliseconds kReaction{2000};

// How often a Steam that does not run is looked for again.
constexpr milliseconds kSteamRetry{2000};

// How long a game may take to load the helper before the user is told, and between tries.
constexpr milliseconds kHelperLimit{5000};

DWORD processOf(HWND window) {
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    return pid;
}

const wchar_t* nameOf(GameState state) {
    switch (state) {
        case GameState::Idle:
            return L"not to be borderless";
        case GameState::NeedsAdmin:
            return L"runs as administrator, and unpauz0r does not";
        case GameState::WaitingForMonitor:
            return L"waiting for its monitor";
        case GameState::WaitingForWindow:
            return L"waiting for its window";
        case GameState::ExclusiveFullscreen:
            return L"in exclusive fullscreen, left alone";
        case GameState::GaveUp:
            return L"does not let its window be changed, left alone";
        case GameState::NeedsScalingChoice:
            return L"scaled by Windows, waiting for the user's choice";
        case GameState::Fitted:
            return L"borderless";
    }
    return L"";
}

std::wstring resultText(DWORD error) {
    return error == 0 ? L"done" : log::errorText(error);
}

struct Game {
    std::wstring exePath;
    ProcessId process;
    bool needsAdmin = false;
    std::optional<std::wstring> antiCheat;
    SteamLookup steam;
    std::optional<GameOrigin> withoutSteam;
    std::optional<GameProfile> profile;
    bool wasInFront = false;

    HWND window = nullptr;
    RECT bounds{};
    Clock::time_point stableSince;
    bool isNew = false;
    FocusRule focus;

    GameHelper helper;
    HelperState helperState = HelperState::Off;
    bool antiCheatRuns = false;
    Clock::time_point nextAntiCheatLook;
    Clock::time_point helperTried;
    log::OnChange helperLog;

    std::optional<WindowState> original;
    std::wstring output;  // Where unpauz0r has sent it. Empty for the default.
    SoundState sound = SoundState::Default;
    std::wstring sentTo;  // The last one that was not the default.
    std::optional<bool> playsThere;  // On `sentTo`. Empty until it is known since the last choice.
    bool sentAtStart = false;
    Clock::time_point chosenAt;
    Clock::time_point nextPlayLook;
    bool muted = false;
    Clock::time_point nextSoundTry;
    Clock::time_point nextMute;
    log::OnChange soundLog;

    std::optional<RECT> fittedTo;
    bool fittedTopmost = false;
    Clock::time_point fittedAt;
    RefitLimit limit;
    bool gaveUp = false;
    bool keepsFrame = false;  // The game insists on it or its order, but stays in place.

    std::optional<bool> manual;
    std::optional<MonitorId> manualMonitor;

    GameState state = GameState::Idle;
    bool scaled = false;
    DWORD error = 0;
    bool toldAboutAdmin = false;
    bool toldAboutSound = false;
    log::OnChange stateLog;
    log::OnChange errorLog;
    log::OnChange mouseLog;

    const GameOptions options() const { return profile ? profile->options : GameOptions{}; }
    // Null if its sound goes to its screen, or is left to Windows.
    const OutputId* fixedOutput() const {
        return profile && profile->output ? &*profile->output : nullptr;
    }
    std::optional<MonitorId> monitor() const {
        return manualMonitor ? manualMonitor : profile ? profile->monitor : std::nullopt;
    }
    bool mayKeepRunning() const {
        return options().keepRunning && !needsAdmin && (!antiCheat || options().antiCheatAccepted);
    }
    void startOver() {
        gaveUp = false;
        keepsFrame = false;
        limit = {};
    }
};

}  // namespace

void KeeperSystem::bringToFront(HWND window) {
    SetForegroundWindow(window);
}

std::optional<RECT> KeeperSystem::mouseClip() {
    RECT clip{};
    const int left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const RECT desktop{left, top, left + GetSystemMetrics(SM_CXVIRTUALSCREEN),
                       top + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
    if (!GetClipCursor(&clip) || EqualRect(&clip, &desktop)) {
        return std::nullopt;
    }
    return clip;
}

bool KeeperSystem::registerHotkey(HWND window, int id, const Shortcut& shortcut) {
    return RegisterHotKey(window, id, shortcut.modifiers | MOD_NOREPEAT, shortcut.key) != 0;
}

void KeeperSystem::unregisterHotkey(HWND window, int id) {
    UnregisterHotKey(window, id);
}

DWORD KeeperSystem::watchLock(HWND window) {
    return WTSRegisterSessionNotification(window, NOTIFY_FOR_THIS_SESSION) ? 0 : GetLastError();
}

bool KeeperSystem::hasScalingFlag(const std::wstring& exe) {
    return CompatFlags().has(exe);
}

bool KeeperSystem::isElevated(DWORD pid) {
    static const bool self = gz::isElevated(GetCurrentProcessId()).value_or(false);
    return !self && gz::isElevated(pid).value_or(false);
}

std::vector<std::wstring> KeeperSystem::startersOf(DWORD pid) {
    return gz::startersOf(pid);
}

bool KeeperSystem::isOnScreen(const RECT& bounds) {
    return MonitorFromRect(&bounds, MONITOR_DEFAULTTONULL) != nullptr;
}

bool KeeperSystem::antiCheatRuns(const std::optional<std::wstring>& product) {
    return gz::antiCheatRuns(product);
}

bool KeeperSystem::isExclusiveFullscreen(HWND window) {
    return gz::isExclusiveFullscreen(window);
}

bool KeeperSystem::hasUsualResolution(HWND window) {
    return gz::hasUsualResolution(window);
}

class Keeper::Worker {
public:
    Worker(const std::filesystem::path& dataDir, std::unique_ptr<Steam> steam,
           std::function<void()> notify, std::unique_ptr<KeeperSystem> system,
           std::unique_ptr<Sound> sound)
        : steam_(std::move(steam)),
          notify_(std::move(notify)),
          system_(std::move(system)),
          sound_(std::move(sound)),
          journal_(dataDir) {}

    void run();

    // The rest is for other threads.

    void waitForStart() {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return started_; });
    }

    void update(KeeperInput input) {
        const std::scoped_lock lock(mutex_);
        input_ = std::move(input);
        PostMessageW(window_, kInputReady, 0, 0);
    }

    void toggleMute(const std::wstring& exePath) {
        const std::scoped_lock lock(mutex_);
        toMute_.push_back(exePath);
        PostMessageW(window_, kToggleMute, 0, 0);
    }

    void setCovered(bool covered) {
        wantsCovered_ = covered;
        if (covered) {
            covered_ = true;  // Med en gång, för Windows skvallrar om launchern innan meddelandet ens har kommit.
        }  // Else not in the middle of look(), which may still take the launcher for what is in front.
        const std::scoped_lock lock(mutex_);
        PostMessageW(window_, kCovered, 0, 0);
    }

    bool stop(milliseconds limit) {
        std::unique_lock lock(mutex_);
        PostMessageW(window_, kStop, 0, 0);
        return changed_.wait_for(lock, limit, [&] { return ended_; }) && undone_;
    }

    bool ended() const {
        const std::scoped_lock lock(mutex_);
        return ended_;
    }

    std::vector<GameStatus> status() const {
        const std::scoped_lock lock(mutex_);
        return status_;
    }

    std::set<std::wstring, PathLess> toUndo() const {
        const std::scoped_lock lock(mutex_);
        return toUndo_;
    }

    std::vector<KeeperNotice> takeNotices() {
        const std::scoped_lock lock(mutex_);
        return std::exchange(notices_, {});
    }

    bool holdsHotkey(ShortcutId id) const { return hotkeys_[indexOf(id)].isHeld; }

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static void CALLBACK onForegroundEvent(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
    void handle(UINT message, WPARAM wParam);

    void recover();
    void takeInput();
    void add(const RunningGame& running);
    void look();
    void watchLock();
    void lookAtForeground();
    void lookAt(Game& game);
    void chooseWindow(Game& game);
    void fit(Game& game, const RECT& target);
    void restore(Game& game);
    void updateHelper(Game& game);
    void updateFocus(Game& game);
    void tell(const Game& game, Tell what);
    void updateController();
    void updateMouse();
    Game* gameForShortcut();
    void onHotkey();
    void onMute();
    void onToggleMute();
    void toggleMute(Game& game, const wchar_t* why);
    void updateHotkeys();
    void updateSound(Game& game);
    void chooseOutput(Game& game, const std::wstring& output);
    void updateMute(Game& game);
    JournalSound& soundRecord(const Game& game);
    JournalSound soundOf(const Game& game) const;
    void unmute(const Game& game);
    void takeSoundRecord(Game& game);
    void setOutput(Game& game, const std::wstring& output);
    void lookWhereItPlays(Game& game);
    void undoAll();
    void saveJournal();
    void publish();
    void setTimers();
    void addNotice(KeeperNotice::Kind kind, const Game& game);

    const Monitor* targetOf(const Game& game) const {
        const auto id = game.monitor();
        return id ? findMonitor(monitors_, *id) : nullptr;
    }
    bool isInFront(const Game& game) const { return frontPid_ == game.process.pid; }

    static thread_local Worker* current_;

    const std::unique_ptr<Steam> steam_;
    const std::function<void()> notify_;
    const std::unique_ptr<KeeperSystem> system_;
    const std::unique_ptr<Sound> sound_;

    // Only on the thread.
    Journal journal_;
    log::OnChange journalLog_;
    log::OnChange frontLog_;
    log::OnChange lockLog_;
    struct Hotkey {
        ShortcutId id;
        Shortcut chosen{};
        Shortcut held{};
        std::atomic<bool> isHeld = false;
        log::OnChange log{};
    };
    static constexpr size_t indexOf(ShortcutId id) { return id == ShortcutId::Mute ? 1 : 0; }
    std::array<Hotkey, 2> hotkeys_{Hotkey{ShortcutId::Borderless}, Hotkey{ShortcutId::Mute}};
    std::vector<SoundOutput> outputs_;
    Clock::time_point outputsAt_;
    Clock::time_point outputsSettledAt_;
    // What Windows remembers because of unpauz0r, also for games that have ended.
    std::vector<JournalSound> soundRecords_;
    std::set<std::wstring, PathLess> staysPut_;  // Games that only pick their output when they start.
    std::set<std::wstring, PathLess> picksOwn_;  // Games that play elsewhere also after that.
    bool watchesLock_ = false;
    uint64_t startTime_ = 0;
    std::list<Game> games_;  // The one that was last in front comes first.
    std::vector<Monitor> monitors_;
    KeeperTiming timing_;
    bool hasInput_ = false;
    bool locked_ = false;
    std::atomic<bool> covered_ = false;
    std::atomic<bool> wantsCovered_ = false;  // What setCovered() was last told.
    bool stopping_ = false;
    HWND foreground_ = nullptr;
    Clock::time_point foregroundSince_;
    DWORD frontPid_ = 0;
    bool frontPending_ = false;
    bool controllerGiven_ = false;  // Steam may keep it with a game.
    uint32_t controllerApp_ = 0;    // The one that Steam was told. 0 if not known.
    std::optional<DWORD> controllerPid_;
    Clock::time_point nextSteamTry_;
    bool steamWaits_ = false;
    DWORD steamPid_ = 0;
    bool steamNeedsAdmin_ = false;
    bool mouseHeld_ = false;

    // Shared.
    mutable std::mutex mutex_;
    std::vector<std::wstring> toMute_;
    std::condition_variable changed_;
    HWND window_ = nullptr;
    bool started_ = false;
    bool ended_ = false;
    bool undone_ = false;
    std::optional<KeeperInput> input_;
    std::vector<GameStatus> status_;
    std::vector<KeeperNotice> notices_;
    std::set<std::wstring, PathLess> toUndo_;
};

thread_local Keeper::Worker* Keeper::Worker::current_ = nullptr;

void Keeper::Worker::run() {
    current_ = this;
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpszClassName = kWindowClass;
    RegisterClassW(&windowClass);
    const HWND window = CreateWindowExW(0, kWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                        windowClass.hInstance, nullptr);
    const HWINEVENTHOOK hook =
        SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                        onForegroundEvent, 0, 0, WINEVENT_OUTOFCONTEXT);
    timing_ = system_->timing();
    FILETIME now{};
    GetSystemTimePreciseAsFileTime(&now);
    startTime_ = (static_cast<uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    try {
        recover();
    } catch (...) {
        log::error("keeper", [] { return L"recovering failed: " + log::currentException(); });
    }
    {
        const std::scoped_lock lock(mutex_);
        window_ = window;
        started_ = true;
        changed_.notify_all();
    }

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        DispatchMessageW(&message);
    }

    UnhookWinEvent(hook);
    WTSUnRegisterSessionNotification(window);
    DestroyWindow(window);  // Frees the shortcut too.
    current_ = nullptr;
    sound_->stopWatching();
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
    const std::scoped_lock lock(mutex_);
    window_ = nullptr;
    ended_ = true;
    changed_.notify_all();
}

LRESULT CALLBACK Keeper::Worker::windowProc(HWND window, UINT message, WPARAM wParam,
                                            LPARAM lParam) {
    switch (message) {
        case kInputReady:
        case kStop:
        case kToggleMute:
        case kCovered:
        case WM_TIMER:
        case WM_HOTKEY:
        case WM_WTSSESSION_CHANGE:
            if (current_ != nullptr) {
                try {
                    current_->handle(message, wParam);
                } catch (...) {
                    // Minnet kan vara slut, till exempel. Nästa meddelande försöker igen, jävlar anamma.
                    log::error("keeper", [] { return L"failed: " + log::currentException(); });
                    if (message == kStop) {
                        PostQuitMessage(0);
                    }
                }
            }
            return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

void CALLBACK Keeper::Worker::onForegroundEvent(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD,
                                                DWORD) {
    if (current_ != nullptr && !current_->games_.empty()) {
        try {
            current_->lookAtForeground();
            current_->updateMouse();
        } catch (...) {
            log::error("keeper", [] { return L"failed: " + log::currentException(); });
        }
    }
}

void Keeper::Worker::handle(UINT message, WPARAM wParam) {
    if (stopping_) {
        return;  // Det som väntade får för fan inte ändra något igen.
    }
    switch (message) {
        case kInputReady:
            takeInput();
            break;
        case kStop:
            undoAll();
            PostQuitMessage(0);
            return;
        case WM_TIMER:
            if (wParam == kMouse) {
                lookAtForeground();
                updateMouse();
                return;
            }
            break;
        case WM_HOTKEY:
            if (static_cast<ShortcutId>(wParam) == ShortcutId::Mute) {
                onMute();
            } else {
                onHotkey();
            }
            break;
        case kToggleMute:
            onToggleMute();
            break;
        case kCovered:
            covered_ = wantsCovered_.load();
            break;
        case WM_WTSSESSION_CHANGE:
            if (wParam != WTS_SESSION_LOCK && wParam != WTS_SESSION_UNLOCK) {
                return;
            }
            locked_ = wParam == WTS_SESSION_LOCK;
            if (!games_.empty()) {
                log::info("keeper", [&] {
                    return locked_ ? L"Windows is locked" : L"Windows is unlocked";
                });
            }
            break;
    }
    look();
}

// What an earlier unpauz0r could not undo is looked after like any other game. Without a reason to
// be changed, it is restored.
void Keeper::Worker::recover() {
    const JournalData data = journal_.load();
    soundRecords_ = data.sound;
    for (const JournalSound& record : soundRecords_) {
        toUndo_.insert(record.exePath);
    }
    for (const JournalWindow& entry : data.windows) {
        const HWND window = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(entry.hwnd));
        const bool same = isRunning(entry.process) && processOf(window) == entry.process.pid;
        log::warning("keeper", [&] {
            return std::format(L"\"{}\", pid {}, was left changed: {}", entry.exePath,
                               entry.process.pid,
                               same ? L"taken over" : L"its window is gone by now");
        });
        if (!same) {
            continue;
        }
        Game& game = games_.emplace_back();
        game.exePath = entry.exePath;
        game.process = entry.process;
        game.window = window;
        game.original = entry.original;
        game.needsAdmin = system_->isElevated(game.process.pid);
        game.antiCheat = findAntiCheat(game.exePath);
        game.steam = steam_->find(game.exePath);
        takeSoundRecord(game);
    }
    controllerGiven_ = data.controller;
    if (data.mouse) {
        system_->clipMouse(nullptr);
    }
}

void Keeper::Worker::takeInput() {
    std::optional<KeeperInput> input;
    {
        const std::scoped_lock lock(mutex_);
        input = std::exchange(input_, std::nullopt);
    }
    if (!input) {
        return;
    }
    hasInput_ = true;
    hotkeys_[indexOf(ShortcutId::Borderless)].chosen = input->shortcut;
    hotkeys_[indexOf(ShortcutId::Mute)].chosen = input->muteShortcut;
    if (!input->monitors.empty()) {
        monitors_ = std::move(input->monitors);
    }
    for (const RunningGame& running : input->running) {
        add(running);
    }
    for (Game& game : games_) {
        const GameProfile* const saved = findGame(input->saved, game.exePath);
        std::optional<GameProfile> profile;
        if (saved != nullptr) {
            profile = *saved;
        }
        const bool changed = profile.has_value() != game.profile.has_value() ||
                             (profile && (profile->options != game.profile->options ||
                                          profile->output != game.profile->output ||
                                          !sameMonitor(profile->monitor, game.profile->monitor)));
        game.profile = std::move(profile);
        if (changed) {
            // Det man just har valt väger tyngre än kortkommandot innan.
            game.manual.reset();
            game.manualMonitor.reset();
            game.startOver();
        }
    }
}

void Keeper::Worker::add(const RunningGame& running) {
    const auto known = std::ranges::find_if(
        games_, [&](const Game& game) { return game.process.pid == running.pid; });
    if (known != games_.end() && isRunning(known->process)) {
        return;
    }
    const auto process = processId(running.pid);
    if (!process) {
        return;  // Den får inte tillfrågas, eller så är den redan död som en jävla sten.
    }
    Game& game = games_.emplace_back();
    game.exePath = running.exePath;
    game.process = *process;
    game.isNew = process->startTime > startTime_;
    game.needsAdmin = system_->isElevated(running.pid);
    game.antiCheat = findAntiCheat(running.exePath);
    game.steam = steam_->find(running.exePath);
    // Then Steam gives it no controller. Those that Steam has installed often start again through it.
    if (game.steam.match == SteamMatch::Found && game.steam.shortcut) {
        GameOrigin origin = originOf(system_->startersOf(running.pid), steam_->runsGame());
        if (origin.kind == GameOrigin::Kind::User || origin.kind == GameOrigin::Kind::Launcher) {
            game.withoutSteam = std::move(origin);
        }
    }
    takeSoundRecord(game);
    log::info("keeper", [&] {
        return std::format(
            L"looks after \"{}\", pid {}{}, anti-cheat: {}, Steam: {}", game.exePath,
            game.process.pid, game.needsAdmin ? L", which runs as administrator" : L"",
            game.antiCheat.value_or(L"none found"),
            game.steam.match == SteamMatch::Found
                ? std::format(L"{} {}", game.steam.shortcut ? L"shortcut" : L"app",
                              game.steam.appId)
            : game.steam.match == SteamMatch::Ambiguous ? std::wstring(L"several shortcuts fit")
                                                        : std::wstring(L"not found")) +
               (!game.withoutSteam ? std::wstring()
                : game.withoutSteam->launcher.empty()
                    ? std::wstring(L", but started without it")
                    : L", but started by " + game.withoutSteam->launcher);
    });
}

// Windows can refuse this for a while after the user has signed in.
void Keeper::Worker::watchLock() {
    if (watchesLock_) {
        return;
    }
    const DWORD error = system_->watchLock(window_);
    watchesLock_ = error == 0;
    lockLog_.write(watchesLock_ ? log::Level::Info : log::Level::Warning, "keeper", [&] {
        return L"asked Windows to tell when it is locked: " + resultText(error);
    });
}

void Keeper::Worker::look() {
    if (!hasInput_) {
        return;
    }
    watchLock();
    std::erase_if(games_, [&](const Game& game) {
        if (isRunning(game.process)) {
            return false;
        }
        if (!soundOf(game).muted.empty()) {
            unmute(game);  // Annars är det tyst som i graven nästa gång, och ingen fattar ett skit.
        }
        sound_->forget(game.process.pid);
        log::info("keeper", [&] {
            return std::format(L"\"{}\", pid {}, has ended", game.exePath, game.process.pid);
        });
        return true;
    });
    updateHotkeys();
    lookAtForeground();
    for (Game& game : games_) {
        lookAt(game);
    }
    updateController();
    updateMouse();
    saveJournal();
    publish();
    setTimers();
}

void Keeper::Worker::lookAtForeground() {
    const auto now = Clock::now();
    if (const HWND foreground = system_->foreground(); foreground != foreground_) {
        foreground_ = foreground;
        foregroundSince_ = now;
        frontPending_ = true;
        SetTimer(window_, kFocus, static_cast<UINT>(kFocusDelay.count()), nullptr);
    }
    if (!frontPending_ || now - foregroundSince_ < kFocusDelay) {
        return;
    }
    frontPending_ = false;
    KillTimer(window_, kFocus);
    frontPid_ = foreground_ == nullptr ? 0 : processOf(foreground_);
    const auto front = std::ranges::find_if(games_, [&](const Game& game) {
        return isInFront(game);
    });
    if (front != games_.end()) {
        front->wasInFront = true;
        games_.splice(games_.begin(), games_, front);
    }
    if (!games_.empty()) {
        frontLog_.write(log::Level::Info, "keeper", [&] {
            return front != games_.end() ? std::format(L"\"{}\" is in front", front->exePath)
                                         : std::wstring(L"another app is in front");
        });
    }
}

void Keeper::Worker::chooseWindow(Game& game) {
    if (game.window != nullptr && processOf(game.window) != game.process.pid) {
        game.window = nullptr;
    }
    // The size does not matter for one that is already changed.
    const HWND found = findGameWindow(game.process.pid);
    // One that is changed may also be hidden for a moment. Only unpauz0r knows how it was before.
    const bool keep = game.window != nullptr &&
                      (IsWindowVisible(game.window)
                           ? game.original.has_value() || found == nullptr
                           : game.original.has_value() && found == nullptr);
    if (!keep && found != game.window) {
        game.window = found;
        game.original.reset();
        game.fittedTo.reset();
        game.keepsFrame = false;
        game.focus = FocusRule(game.isNew);
        game.stableSince = Clock::now();
        GetWindowRect(game.window, &game.bounds);
    }
    if (game.window == nullptr) {
        game.original.reset();
        game.fittedTo.reset();
        return;
    }
    RECT bounds{};
    if (GetWindowRect(game.window, &bounds) && !EqualRect(&bounds, &game.bounds)) {
        game.bounds = bounds;
        game.stableSince = Clock::now();
    }
}

void Keeper::Worker::lookAt(Game& game) {
    chooseWindow(game);
    const auto now = Clock::now();
    const HWND window = game.window;
    const bool minimized = window != nullptr && IsIconic(window);
    if (minimized && game.fittedTo && !game.gaveUp && now - game.fittedAt < kReaction) {
        game.gaveUp = true;
    }
    const Monitor* const target = targetOf(game);
    const std::optional<bool> scaled = window != nullptr && target != nullptr
                                           ? isScaledByWindows(window, target->handle)
                                           : std::nullopt;
    game.scaled = scaled.value_or(false);
    // Where unpauz0r has put it. Windows also calls a borderless window that fills the main monitor
    // exclusive fullscreen.
    const bool ours = window != nullptr && game.fittedTo && EqualRect(&game.bounds, &*game.fittedTo);
    // Some borderless games still keep the screen to themselves while they are in front, för helvete.
    // They can be tried: one that does not let itself be moved gets its window back. Not so with a
    // resolution of its own, and there is no need to on the right monitor.
    const bool exclusive =
        window != nullptr && !ours && system_->isExclusiveFullscreen(window) &&
        (!system_->hasUsualResolution(window) ||
         (target != nullptr && EqualRect(&game.bounds, &target->bounds)));
    const FitFacts facts{
        .wanted = game.manual.value_or(game.options().borderless) && game.monitor().has_value(),
        .needsAdmin = game.needsAdmin,
        // En skärm som inte kan säga sin skalning är på väg att dö.
        .monitorConnected = target != nullptr && (window == nullptr || scaled.has_value()),
        .windowSettled = window != nullptr && (game.original.has_value() ||
                                               now - game.stableSince >= timing_.settle),
        .exclusive = exclusive,
        .gaveUp = game.gaveUp,
        .scaled = game.scaled,
        .scalingAccepted = game.options().scalingAccepted,
    };
    game.state = decideFit(facts);
    if (game.state == GameState::Fitted && !minimized) {
        fit(game, target->bounds);
        if (game.gaveUp) {
            game.state = GameState::GaveUp;
        }
    }
    if (game.state != GameState::Fitted && game.original && !facts.exclusive) {
        restore(game);
    }
    updateSound(game);
    updateMute(game);
    updateHelper(game);  // Innan spelet får höra något, för hjälpen kan hålla inne med skiten.
    if (!frontPending_) {
        updateFocus(game);
    }
    if (game.needsAdmin && !game.toldAboutAdmin &&
        (game.options().borderless || game.options().keepRunning)) {
        game.toldAboutAdmin = true;
        addNotice(KeeperNotice::Kind::NeedsAdmin, game);
    }
    if (game.profile || game.manual) {
        game.stateLog.write(log::Level::Info, "keeper", [&] {
            return std::format(L"\"{}\", pid {}: {}", game.exePath, game.process.pid,
                               nameOf(game.state));
        });
    }
}

void Keeper::Worker::fit(Game& game, const RECT& target) {
    const bool topmost = game.options().keepAbove;
    const bool first = !game.original.has_value();
    const bool sameAim = game.fittedTo && EqualRect(&*game.fittedTo, &target) &&
                         game.fittedTopmost == topmost;
    RECT bounds{};
    GetWindowRect(game.window, &bounds);
    const bool inPlace = EqualRect(&bounds, &target) != 0;
    // Windows can be late with this, or not do it at all, and still report success. Skitsystem.
    const bool above = (GetWindowLongPtrW(game.window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    const bool wantAbove =
        topmost || (game.original && (game.original->exStyle & WS_EX_TOPMOST) != 0);
    if (sameAim && ((isFitted(game.window, target) && above == wantAbove) ||
                    (game.keepsFrame && inPlace))) {
        game.error = 0;
        return;
    }
    if (sameAim && inPlace && covered_) {
        return;  // Den skulle hamna ovanför launchern, och det vill ingen jävel.
    }
    if (sameAim && !game.limit.allow(Clock::now())) {
        if (inPlace) {
            game.keepsFrame = true;
        } else {
            game.gaveUp = true;
        }
        return;
    }
    if (first) {
        game.original = readWindow(game.window);
        if (!game.original) {
            return;
        }
    }
    saveJournal();
    game.error = fitWindow(game.window, *game.original, target, topmost);
    if (game.error == 0) {
        game.fittedTo = target;
        game.fittedTopmost = topmost;
        game.fittedAt = Clock::now();
        game.errorLog.reset();
        log::info("keeper", [&] {
            const RECT& from = game.original->bounds;
            return std::format(
                L"{} \"{}\": to ({}, {}) to ({}, {}){}, own window ({}, {}) to ({}, {}), style "
                L"{:#x}, {:#x}",
                sameAim ? L"fitted again" : L"fitted", game.exePath, target.left, target.top,
                target.right, target.bottom, topmost ? L", above others" : L"", from.left,
                from.top, from.right, from.bottom, game.original->style, game.original->exStyle);
        });
        return;
    }
    if (first) {
        game.original.reset();  // De här felen kommer innan något har ändrats, tack och lov.
    }
    if (sameAim) {
        game.limit.giveBack();
    }
    game.errorLog.write(log::Level::Warning, "keeper", [&] {
        return std::format(L"could not fit \"{}\": {}", game.exePath, log::errorText(game.error));
    });
}

void Keeper::Worker::restore(Game& game) {
    const RECT bounds = game.original->bounds;
    game.error = restoreWindow(game.window, *game.original);
    if (game.error != 0) {
        game.errorLog.write(log::Level::Warning, "keeper", [&] {
            return std::format(L"could not restore \"{}\": {}", game.exePath,
                               log::errorText(game.error));
        });
        return;
    }
    game.errorLog.reset();
    if (!system_->isOnScreen(bounds)) {
        MONITORINFO info{sizeof(info)};
        GetMonitorInfoW(MonitorFromRect(&bounds, MONITOR_DEFAULTTONEAREST), &info);
        SetWindowPos(game.window, nullptr, info.rcWork.left, info.rcWork.top, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    game.original.reset();
    game.fittedTo.reset();
    game.keepsFrame = false;
    log::info("keeper", [&] {
        return std::format(L"restored \"{}\" to ({}, {}) to ({}, {})", game.exePath, bounds.left,
                           bounds.top, bounds.right, bounds.bottom);
    });
}

void Keeper::Worker::updateHelper(Game& game) {
    const auto now = Clock::now();
    const bool wanted =
        game.window != nullptr && game.mayKeepRunning() && game.options().helper;
    if (wanted && now >= game.nextAntiCheatLook) {
        game.nextAntiCheatLook = now + timing_.antiCheat;
        game.antiCheatRuns = system_->antiCheatRuns(game.antiCheat);
    }
    if (!wanted || game.antiCheatRuns) {
        const bool wasLoaded = game.helper.window() != nullptr;
        game.helper.stop();
        game.helperState = wanted ? HelperState::AntiCheat : HelperState::Off;
        if (!wanted) {
            game.nextAntiCheatLook = {};
            game.helperTried = {};
        }
        if (wanted || wasLoaded) {
            game.helperLog.write(log::Level::Info, "keeper", [&] {
                return std::format(L"the helper is {} \"{}\"{}",
                                   wasLoaded ? L"out of use in" : L"not loaded into", game.exePath,
                                   wanted ? L", as anti-cheat runs or cannot be checked" : L"");
            });
        }
        return;
    }
    // Ett som aldrig har varit främst kan redan vara pausat, och då får det fan vara så.
    const bool believe =
        (game.wasInFront || game.isNew) && !IsIconic(game.window) && !locked_ && !covered_;
    if (game.helper.window() != game.window) {
        const bool settled = game.original || now - game.stableSince >= timing_.settle;
        if (!settled || (game.helperState == HelperState::Failed &&
                         now - game.helperTried < kHelperLimit)) {
            return;
        }
        game.helperTried = now;
        const DWORD error = game.helper.start(game.window, helperFile(), believe);
        game.helperState = error == 0 ? HelperState::Starting : HelperState::Failed;
        game.helperLog.write(error == 0 ? log::Level::Info : log::Level::Warning, "keeper", [&] {
            return std::format(L"loading the helper into \"{}\": {}", game.exePath,
                               error == 0 ? L"asked for" : log::errorText(error));
        });
        return;
    }
    if (game.helper.works()) {
        game.helperState = HelperState::Working;
        game.helperLog.write(log::Level::Info, "keeper", [&] {
            return std::format(L"the helper works in \"{}\", which uses: {}", game.exePath,
                               game.helper.found());
        });
        game.helper.believe(believe);
    } else if (now - game.helperTried >= kHelperLimit) {
        game.helperState = HelperState::Failed;  // Den kan fortfarande komma, om spelet bara hade fullt upp.
        game.helperLog.write(log::Level::Warning, "keeper", [&] {
            return std::format(L"\"{}\" has not loaded the helper so far", game.exePath);
        });
    }
}

void Keeper::Worker::updateFocus(Game& game) {
    if (game.window != nullptr) {
        tell(game, game.focus.next({.enabled = game.mayKeepRunning(),
                                    .inFront = isInFront(game),
                                    .minimized = IsIconic(game.window) != 0,
                                    .locked = locked_ || covered_}));
    }
}

void Keeper::Worker::tell(const Game& game, Tell what) {
    if (what == Tell::Nothing) {
        return;
    }
    const DWORD error = tellGame(game.window, what == Tell::Active);
    log::info("keeper", [&] {
        return std::format(L"told \"{}\" that it is {}: {}", game.exePath,
                           what == Tell::Active ? L"active" : L"not active", resultText(error));
    });
}

void Keeper::Worker::updateController() {
    steamWaits_ = false;
    std::vector<DWORD> eligible;
    for (const Game& game : games_) {
        if (game.mayKeepRunning() && game.options().controller && !game.withoutSteam &&
            game.steam.match == SteamMatch::Found) {
            eligible.push_back(game.process.pid);
        }
    }
    if (eligible.empty() && !controllerGiven_) {
        controllerPid_.reset();
        return;
    }
    const DWORD steam = steam_->runningPid().value_or(0);
    if (steam != steamPid_) {
        steamPid_ = steam;
        steamNeedsAdmin_ = steam != 0 && system_->isElevated(steam);
        controllerApp_ = 0;  // Ett nystartat Steam vet inte ett skit.
    }
    if (steam == 0) {
        controllerGiven_ = false;
        controllerPid_.reset();
        return;
    }
    if (steamNeedsAdmin_) {
        eligible.clear();
    }
    controllerPid_ = controllerHolder(eligible, frontPid_, controllerPid_);
    uint32_t app = 0;
    for (const Game& game : games_) {
        if (controllerPid_ == game.process.pid) {
            app = game.steam.appId;
        }
    }
    const auto now = Clock::now();
    if (app == 0 ? !controllerGiven_ : app == controllerApp_) {
        return;
    }
    steamWaits_ = true;
    if (now < nextSteamTry_) {
        return;
    }
    controllerGiven_ = true;
    saveJournal();
    const DWORD error =
        steam_->setController(app, stopping_ ? 2 * SteamLine::kGap : milliseconds(0));
    if (error == ERROR_BUSY) {
        nextSteamTry_ = now + SteamLine::kGap / 2;
        return;
    }
    log::info("keeper", [&] {
        return std::format(L"told Steam {}: {}",
                           app == 0 ? std::wstring(L"to choose the controller setup itself again")
                                    : std::format(L"to keep the controller with {}", app),
                           resultText(error));
    });
    if (error != 0) {
        nextSteamTry_ = now + kSteamRetry;
        return;
    }
    steamWaits_ = false;
    controllerApp_ = app;
    controllerGiven_ = app != 0;
}

void Keeper::Worker::updateMouse() {
    if (covered_) {
        if (std::exchange(mouseHeld_, false)) {
            saveJournal();
        }
        return;
    }
    const DWORD front = foreground_ == nullptr ? 0 : processOf(foreground_);
    const auto clip = system_->mouseClip();
    bool hold = false;
    for (Game& game : games_) {
        const bool inFront = front == game.process.pid;
        if (inFront) {
            game.mouseLog.reset();
        }
        if (inFront && !locked_ && game.fittedTo && game.options().lockMouse &&
            !IsIconic(game.window)) {
            hold = true;
            if (!clip || mustHoldMouse(*clip, *game.fittedTo)) {
                if (!mouseHeld_) {
                    mouseHeld_ = true;
                    saveJournal();
                    log::info("keeper", [&] {
                        return std::format(L"holds the mouse on the screen of \"{}\"",
                                           game.exePath);
                    });
                }
                system_->clipMouse(&*game.fittedTo);
            }
        } else if (!inFront && game.window != nullptr && game.mayKeepRunning() && clip &&
                   !IsIconic(game.window) && holdsMouse(*clip, game.bounds)) {
            system_->clipMouse(nullptr);
            // En del spel snor tillbaka den med varenda jävla bildruta.
            game.mouseLog.write(log::Level::Info, "keeper", [&] {
                return std::format(L"let go of the mouse, which \"{}\" held in the background",
                                   game.exePath);
            });
        }
    }
    if (mouseHeld_ && !hold) {
        mouseHeld_ = false;
        system_->clipMouse(nullptr);
        log::info("keeper", [] { return L"let go of the mouse"; });
        saveJournal();
    }
}

// Only while a game runs, so that other apps can use it the rest of the time. If another program has
// it, each look tries again, which is after each scan at the latest.
void Keeper::Worker::updateHotkeys() {
    const auto wanted = [&](const Hotkey& hotkey) {
        return games_.empty() || hotkey.chosen.isNone() ? Shortcut{} : hotkey.chosen;
    };
    // All that go first, as one can get the keys of the other.
    for (Hotkey& hotkey : hotkeys_) {
        if (!hotkey.held.isNone() && hotkey.held != wanted(hotkey)) {
            system_->unregisterHotkey(window_, static_cast<int>(hotkey.id));
            hotkey.held = {};
            hotkey.isHeld = false;
        }
    }
    for (Hotkey& hotkey : hotkeys_) {
        const Shortcut keys = wanted(hotkey);
        if (keys != hotkey.held &&
            system_->registerHotkey(window_, static_cast<int>(hotkey.id), keys)) {
            hotkey.held = keys;
            hotkey.isHeld = true;
        }
        const bool taken = hotkey.held != keys;
        hotkey.log.write(taken ? log::Level::Warning : log::Level::Info, "keeper", [&] {
            const wchar_t* const name =
                hotkey.id == ShortcutId::Mute ? L"shortcut for mute" : L"shortcut";
            return keys.isNone() ? std::format(L"{}: let go", name)
                                 : std::format(L"{}: {} {}", name, shortcutText(keys),
                                               taken ? L"is taken by another program" : L"is held");
        });
    }
}

Game* Keeper::Worker::gameForShortcut() {
    if (!hasInput_) {
        return nullptr;
    }
    const HWND foreground = system_->foreground();
    const DWORD front = foreground == nullptr ? 0 : processOf(foreground);
    auto game = std::ranges::find_if(
        games_, [&](const Game& candidate) { return candidate.process.pid == front; });
    if (game == games_.end()) {
        game = std::ranges::find_if(games_, [](const Game& candidate) {
            return candidate.wasInFront || candidate.original.has_value();
        });
    }
    if (game == games_.end() || !isRunning(game->process)) {
        log::info("keeper", [] { return L"shortcut: there is no game for it"; });
        return nullptr;
    }
    return &*game;
}

// Good until the next one is asked for, or saveJournal().
JournalSound& Keeper::Worker::soundRecord(const Game& game) {
    const auto known = std::ranges::find_if(soundRecords_, [&](const JournalSound& record) {
        return sameGame(record.exePath, game.exePath);
    });
    return known != soundRecords_.end() ? *known : soundRecords_.emplace_back(game.exePath);
}

JournalSound Keeper::Worker::soundOf(const Game& game) const {
    const auto known = std::ranges::find_if(soundRecords_, [&](const JournalSound& record) {
        return sameGame(record.exePath, game.exePath);
    });
    return known != soundRecords_.end() ? *known : JournalSound{game.exePath, {}, {}};
}

// What Windows still does with this game because of its last run, or of an unpauz0r that has crashed.
void Keeper::Worker::takeSoundRecord(Game& game) {
    const std::wstring recorded = soundOf(game).output;
    if (recorded.empty()) {
        return;
    }
    // Windows vet inte ett jävla dugg förrän spelet har spelat något.
    const std::wstring now = sound_->chosen(game.process.pid).value_or(recorded);
    if (now == recorded) {
        setOutput(game, recorded);
        game.sentAtStart = game.isNew;
    } else if (!now.empty()) {
        soundRecord(game).output.clear();
    }
    // Else the output may only be gone for now. The record stays until Windows is told.
}

void Keeper::Worker::setOutput(Game& game, const std::wstring& output) {
    game.output = output;
    if (!output.empty()) {
        if (output != game.sentTo) {
            game.toldAboutSound = false;
        }
        game.sentTo = output;
    }
    game.sentAtStart = false;
    game.playsThere.reset();
    game.chosenAt = Clock::now();
    game.nextPlayLook = game.chosenAt + timing_.soundFollow;
}

// Whether the sound has gone where it was sent. That of some games only does with their next start,
// and that of others never.
void Keeper::Worker::lookWhereItPlays(Game& game) {
    constexpr std::chrono::seconds kOften{30};
    const auto now = Clock::now();
    const bool sent = !game.output.empty();
    // If it is not there, it may still come, or the user moves it in the options of the game.
    if ((game.playsThere && (*game.playsThere || !sent)) || game.sentTo.empty() ||
        now < game.nextPlayLook) {
        return;
    }
    game.nextPlayLook =
        now + (now - game.chosenAt < kOften ? timing_.sound : timing_.soundRecheck);
    const std::vector<std::wstring> outputs = sound_->playsOn(game.process.pid);
    // The user may have chosen another one in Windows, or it is gone.
    if (outputs.empty() || sound_->chosen(game.process.pid) != game.output) {
        return;
    }
    const bool wasElsewhere = game.playsThere.has_value();
    game.playsThere = std::ranges::find(outputs, game.sentTo) != outputs.end();
    if (*game.playsThere == sent) {
        if (sent) {
            picksOwn_.erase(game.exePath);
        }
        if (wasElsewhere) {
            staysPut_.erase(game.exePath);
        }
        return;
    }
    if (sent && (game.sentAtStart || picksOwn_.contains(game.exePath))) {
        staysPut_.erase(game.exePath);
        if (picksOwn_.insert(game.exePath).second) {
            log::info("keeper", [&] {
                return std::format(L"\"{}\" picks its own output", game.exePath);
            });
        }
        return;
    }
    if (staysPut_.insert(game.exePath).second) {
        log::info("keeper", [&] {
            return std::format(L"\"{}\" stays with the output it has started with", game.exePath);
        });
    }
    if (sent && !game.muted && !game.toldAboutSound) {
        game.toldAboutSound = true;
        addNotice(KeeperNotice::Kind::SoundNextStart, game);
    }
}

void Keeper::Worker::updateSound(Game& game) {
    lookWhereItPlays(game);
    // Not only once it is fitted: some games stay with the output that they start with.
    const Monitor* const target = targetOf(game);
    const OutputId* const fixed = game.fixedOutput();
    // The shortcut only gives a game its own window for now. If its sound stays where it is anyway,
    // the choice is for its next start.
    const bool forNextStart = fixed == nullptr && !game.manual.value_or(true) &&
                              game.options().borderless &&
                              staysPut_.contains(game.exePath);
    // En del spel fyller skärmen alldeles själva. Låt dem hållas, för fan.
    const bool isThere = game.state == GameState::ExclusiveFullscreen && target != nullptr &&
                         EqualRect(&game.bounds, &target->bounds);
    // Ett eget uttag skiter fullständigt i vad fönstret håller på med.
    const bool wanted = fixed != nullptr ||
                        (game.options().sound && target != nullptr &&
                         (game.state == GameState::Fitted || isThere ||
                          game.state == GameState::WaitingForWindow || forNextStart));
    const bool isSent = !soundOf(game).output.empty();
    const auto now = Clock::now();
    if (!wanted && !isSent) {
        game.sound = SoundState::Default;
        return;
    }
    if (now < game.nextSoundTry) {
        return;
    }
    if (!wanted) {
        chooseOutput(game, {});
        return;
    }
    if (sound_->outputsChanged()) {
        outputsSettledAt_ = now + timing_.soundSettle;
    }
    if (now - outputsAt_ >= (now < outputsSettledAt_ ? timing_.sound : timing_.soundRecheck)) {
        outputs_ = sound_->outputs();
        outputsAt_ = now;
    }
    const OutputLookup found = fixed != nullptr ? findSavedOutput(outputs_, *fixed)
                                                : findOutput(outputs_, monitors_, target->id);
    if (found.id != game.output || (found.id.empty() && isSent)) {
        chooseOutput(game, found.id);
        if (game.sound == SoundState::Failed || game.sound == SoundState::Waiting) {
            return;
        }
    }
    const SoundState sent = game.playsThere.value_or(true)      ? SoundState::OnMonitor
                            : picksOwn_.contains(game.exePath) ? SoundState::OwnOutput
                                                               : SoundState::NextStart;
    game.sound = forNextStart                            ? SoundState::Default
                 : found.match == OutputMatch::Found     ? sent
                 : found.match == OutputMatch::Ambiguous ? SoundState::Ambiguous
                                                         : SoundState::NoOutput;
}

void Keeper::Worker::chooseOutput(Game& game, const std::wstring& output) {
    const std::wstring recorded = soundOf(game).output;
    const std::optional<std::wstring> now = sound_->chosen(game.process.pid);
    // Windows calls it the default while the output is gone, but goes back to it later. So it has to
    // be told also then.
    if (output.empty() && now && !now->empty() && *now != recorded) {
        log::info("keeper", [&] {
            return std::format(L"the sound of \"{}\" stays where the user has put it", game.exePath);
        });
        game.soundLog.reset();
        game.output.clear();
        game.sentTo.clear();
        game.playsThere.reset();
        soundRecord(game).output.clear();
        game.sound = SoundState::Default;
        return;
    }
    if (!output.empty() && now) {
        soundRecord(game).output = output;
        saveJournal();
    }
    const DWORD error = sound_->choose(game.process.pid, output);
    const bool fine = error == 0 || error == ERROR_NOT_READY;
    game.soundLog.write(fine ? log::Level::Info : log::Level::Warning, "keeper", [&] {
        if (error == ERROR_NOT_READY) {
            return std::format(L"\"{}\" plays nothing yet, its sound follows", game.exePath);
        }
        return std::format(L"sent the sound of \"{}\" to {}: {}", game.exePath,
                           output.empty() ? L"the default of Windows" : output, resultText(error));
    });
    if (error != 0) {
        soundRecord(game).output = recorded;
        game.sound = error == ERROR_NOT_READY ? SoundState::Waiting : SoundState::Failed;
        game.nextSoundTry = Clock::now() + timing_.sound;
        return;
    }
    setOutput(game, output);
    soundRecord(game).output = output;
    game.sound = SoundState::Default;
    saveJournal();
}

void Keeper::Worker::onMute() {
    if (Game* const game = gameForShortcut()) {
        toggleMute(*game, L"shortcut");
    }
}

void Keeper::Worker::onToggleMute() {
    std::vector<std::wstring> exes;
    {
        const std::scoped_lock lock(mutex_);
        exes.swap(toMute_);
    }
    for (const std::wstring& exe : exes) {
        const auto game = std::ranges::find_if(games_, [&](const Game& candidate) {
            return sameGame(candidate.exePath, exe) && isRunning(candidate.process);
        });
        if (game != games_.end()) {
            toggleMute(*game, L"button");
        }
    }
}

void Keeper::Worker::toggleMute(Game& game, const wchar_t* why) {
    game.muted = !game.muted;
    log::info("keeper", [&] {
        return std::format(L"{}: \"{}\" is {}", why, game.exePath,
                           game.muted ? L"muted" : L"no longer muted");
    });
    game.nextMute = {};
    updateMute(game);
}

// Again and again, as a game can start to play something new, and Windows keeps the mute for each
// output, also for one that is gone for a while.
void Keeper::Worker::updateMute(Game& game) {
    const auto now = Clock::now();
    if (now < game.nextMute || (!game.muted && soundOf(game).muted.empty())) {
        return;
    }
    game.nextMute = now + timing_.sound;
    if (!game.muted) {
        unmute(game);
        return;
    }
    bool isNew = false;
    for (const std::wstring& output : sound_->mute(game.process.pid)) {
        std::vector<std::wstring>& muted = soundRecord(game).muted;
        if (std::ranges::find(muted, output) == muted.end()) {
            muted.push_back(output);
            isNew = true;
        }
    }
    if (isNew) {
        saveJournal();
    }
}

void Keeper::Worker::unmute(const Game& game) {
    const std::vector<std::wstring> done =
        sound_->unmute(game.process.pid, soundOf(game).muted);
    if (!done.empty()) {
        std::erase_if(soundRecord(game).muted, [&](const std::wstring& output) {
            return std::ranges::find(done, output) != done.end();
        });
    }
}

void Keeper::Worker::onHotkey() {
    Game* const game = gameForShortcut();
    if (game == nullptr) {
        return;
    }
    if (game->fittedTo) {
        game->manual = false;
        log::info("keeper", [&] {
            return std::format(L"shortcut: \"{}\" gets its own window", game->exePath);
        });
        lookAt(*game);
        // Annars skulle det nu ligga någonstans bakom det som är främst, åt helvete fel.
        const HWND foreground = system_->foreground();
        if (game->window != nullptr &&
            (foreground == nullptr || processOf(foreground) != game->process.pid)) {
            system_->bringToFront(game->window);
        }
        return;
    }
    chooseWindow(*game);
    if (game->needsAdmin) {
        addNotice(KeeperNotice::Kind::NeedsAdmin, *game);
        return;
    }
    std::optional<MonitorId> monitor = game->profile ? game->profile->monitor : std::nullopt;
    if (!monitor && game->window != nullptr) {
        const HMONITOR on = MonitorFromWindow(game->window, MONITOR_DEFAULTTONEAREST);
        const auto found = std::ranges::find(monitors_, on, &Monitor::handle);
        if (found != monitors_.end()) {
            monitor = found->id;
        }
    }
    const Monitor* const target = monitor ? findMonitor(monitors_, *monitor) : nullptr;
    if (target != nullptr && game->window != nullptr && !game->options().scalingAccepted &&
        isScaledByWindows(game->window, target->handle).value_or(false)) {
        log::info("keeper", [&] {
            return std::format(L"shortcut: \"{}\" is scaled by Windows, so the user has to choose",
                               game->exePath);
        });
        addNotice(KeeperNotice::Kind::NeedsScalingChoice, *game);
        return;
    }
    log::info("keeper", [&] {
        return std::format(L"shortcut: \"{}\" is to fill {}", game->exePath, describe(monitor));
    });
    game->manual = true;
    game->manualMonitor = monitor;
    game->startOver();
    game->stableSince = {};
}

void Keeper::Worker::undoAll() {
    log::info("keeper", [] { return L"stops and undoes everything"; });
    stopping_ = true;
    for (Hotkey& hotkey : hotkeys_) {
        hotkey.chosen = {};
    }
    updateHotkeys();
    const auto end = Clock::now() + std::chrono::seconds(1);
    bool left = false;
    do {
        if (left) {
            Sleep(50);
        }
        left = false;
        for (Game& game : games_) {
            if (game.original && isRunning(game.process) &&
                processOf(game.window) == game.process.pid) {
                restore(game);
                left = left || game.original.has_value();
            } else {
                game.original.reset();
            }
        }
    } while (left && Clock::now() < end);
    for (Game& game : games_) {
        game.profile.reset();
        game.manual.reset();
        game.helper.stop();
        if (game.window != nullptr) {
            tell(game, game.focus.leave());
        }
        if (isRunning(game.process) && !soundOf(game).output.empty()) {
            chooseOutput(game, {});
        }
        game.muted = false;
        if (!soundOf(game).muted.empty()) {
            unmute(game);
        }
        sound_->forget(game.process.pid);
    }
    nextSteamTry_ = {};
    updateController();
    updateMouse();
    saveJournal();
    const std::scoped_lock lock(mutex_);
    undone_ = !left;
}

void Keeper::Worker::saveJournal() {
    JournalData data;
    for (const Game& game : games_) {
        if (game.original) {
            data.windows.push_back({game.exePath, game.process,
                                    static_cast<uint64_t>(reinterpret_cast<ULONG_PTR>(game.window)),
                                    *game.original});
        }
    }
    data.controller = controllerGiven_;
    data.mouse = mouseHeld_;
    std::erase_if(soundRecords_, [](const JournalSound& record) {
        return record.empty();
    });
    data.sound = soundRecords_;
    {
        const std::scoped_lock lock(mutex_);
        toUndo_.clear();
        for (const JournalSound& record : soundRecords_) {
            toUndo_.insert(record.exePath);
        }
    }
    if (journal_.save(data)) {
        journalLog_.reset();
        return;
    }
    journalLog_.write(log::Level::Error, "keeper", [] {
        return L"what is to be undone after a crash could not be saved";
    });
}

void Keeper::Worker::addNotice(KeeperNotice::Kind kind, const Game& game) {
    const std::scoped_lock lock(mutex_);
    notices_.push_back({kind, game.exePath});
}

void Keeper::Worker::publish() {
    std::vector<GameStatus> all;
    for (const Game& game : games_) {
        if (!game.profile && !game.manual && !game.muted) {
            continue;
        }
        GameStatus status;
        status.exePath = game.exePath;
        status.state = game.state;
        status.keepRunningPaused =
            game.options().keepRunning && game.antiCheat && !game.options().antiCheatAccepted;
        status.antiCheat = game.antiCheat;
        status.scaled = game.scaled;
        status.needsRestart = game.scaled && system_->hasScalingFlag(game.exePath);
        status.steam = game.steam;
        status.needsAdmin = game.needsAdmin;
        status.withoutSteam = game.withoutSteam;
        status.controllerNeedsAdmin = steamNeedsAdmin_ && game.options().keepRunning &&
                                      game.options().controller &&
                                      game.steam.match == SteamMatch::Found;
        status.error = game.error;
        status.sound = game.sound;
        status.muted = game.muted;
        status.helper = game.helperState;
        all.push_back(std::move(status));
    }
    std::ranges::sort(all, {}, &GameStatus::exePath);
    {
        const std::scoped_lock lock(mutex_);
        if (all == status_ && notices_.empty()) {
            return;
        }
        status_ = std::move(all);
    }
    notify_();
}

void Keeper::Worker::setTimers() {
    const bool looked = std::ranges::any_of(games_, [&](const Game& game) {
        return game.options().borderless || game.options().keepRunning || game.original ||
               game.fixedOutput() ||
               game.manual || game.muted || !soundOf(game).empty();
    });
    const bool mouse = mouseHeld_ || std::ranges::any_of(games_, [&](const Game& game) {
        return (game.mayKeepRunning() && !isInFront(game)) ||
               (game.fittedTo && game.options().lockMouse && isInFront(game));
    });
    // Also if no game runs any more: Steam still has to be told that.
    // The time for it can have come already.
    if (steamWaits_) {
        const auto left = std::chrono::ceil<milliseconds>(nextSteamTry_ - Clock::now()).count();
        SetTimer(window_, kSteam, static_cast<UINT>(std::max<long long>(left, 1)), nullptr);
    } else {
        KillTimer(window_, kSteam);
    }
    if (looked) {
        SetTimer(window_, kTick, static_cast<UINT>(timing_.tick.count()), nullptr);
    } else {
        KillTimer(window_, kTick);
    }
    if (mouse) {
        SetTimer(window_, kMouse, kMouseInterval, nullptr);
    } else {
        KillTimer(window_, kMouse);
    }
}

Keeper::Keeper(const std::filesystem::path& dataDir, std::unique_ptr<Steam> steam,
               std::function<void()> notify, std::unique_ptr<KeeperSystem> system,
               std::unique_ptr<Sound> sound)
    : worker_(std::make_shared<Worker>(dataDir, std::move(steam), std::move(notify),
                                       std::move(system), std::move(sound))),
      thread_([worker = worker_] { worker->run(); }) {
    worker_->waitForStart();
}

Keeper::~Keeper() {
    if (!stopped_) {
        stop(std::chrono::seconds(3));
    }
    if (worker_->ended()) {
        thread_.join();
    } else {
        thread_.detach();  // Fast i ett spel som har hängt sig, fan också. It ends with the process.
    }
}

void Keeper::update(KeeperInput input) {
    worker_->update(std::move(input));
}

std::vector<GameStatus> Keeper::status() const {
    return worker_->status();
}

std::set<std::wstring, PathLess> Keeper::toUndo() const {
    return worker_->toUndo();
}

std::vector<KeeperNotice> Keeper::takeNotices() {
    return worker_->takeNotices();
}

void Keeper::toggleMute(const std::wstring& exePath) {
    worker_->toggleMute(exePath);
}

void Keeper::setCovered(bool covered) {
    worker_->setCovered(covered);
}

bool Keeper::holdsHotkey(ShortcutId id) const {
    return worker_->holdsHotkey(id);
}

bool Keeper::stop(std::chrono::milliseconds limit) {
    stopped_ = true;
    return worker_->stop(limit);
}

}  // namespace gz
