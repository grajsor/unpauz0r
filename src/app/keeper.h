#pragma once

#include "app/keeper_rules.h"
#include "core/discovery.h"
#include "core/game_path.h"
#include "core/monitors.h"
#include "core/sound.h"
#include "core/steam.h"
#include "core/store.h"

#include <windows.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace gz {

struct KeeperInput {
    std::vector<GameProfile> saved;
    std::vector<RunningGame> running;
    std::vector<Monitor> monitors;  // Empty if Windows cannot tell right now.
    Shortcut shortcut = kDefaultShortcut;
    Shortcut muteShortcut = kDefaultMuteShortcut;
};

enum class SoundState {
    Default,     // Of Windows, or what the user has chosen there.
    OnMonitor,   // Or on the output that the user has chosen for the game.
    NextStart,   // The game stays with the output it has started with, which is another one.
    OwnOutput,   // The game plays on another one whatever is chosen in Windows.
    Waiting,     // For the game to play something. Windows takes no choice before.
    NoOutput,
    Ambiguous,
    Failed,
};

enum class HelperState {
    Off,
    Starting,
    Working,
    AntiCheat,  // Not loaded, as one runs.
    Failed,
};

struct GameStatus {
    std::wstring exePath;
    GameState state = GameState::Idle;
    bool keepRunningPaused = false;         // Until the user accepts the anti-cheat warning.
    std::optional<std::wstring> antiCheat;
    bool scaled = false;
    bool needsRestart = false;
    SteamLookup steam;
    // It is a shortcut there, but this has started it. Only a user or launcher.
    std::optional<GameOrigin> withoutSteam;
    bool controllerNeedsAdmin = false;      // Steam runs as administrator, and unpauz0r does not.
    bool needsAdmin = false;
    SoundState sound = SoundState::Default;
    bool muted = false;
    HelperState helper = HelperState::Off;
    DWORD error = 0;

    bool operator==(const GameStatus&) const = default;
};

struct KeeperNotice {
    enum class Kind {
        NeedsAdmin,          // Once for each run of a saved game with an option turned on.
        NeedsScalingChoice,  // The shortcut was used on such a game.
        SoundNextStart,      // Once for each run of a game whose sound is not where it was sent.
    };
    Kind kind = Kind::NeedsAdmin;
    std::wstring exePath;
};

struct KeeperTiming {
    std::chrono::milliseconds tick{250};     // Between looks at the games looked after.
    std::chrono::milliseconds settle{1000};  // How long a new window must keep its size.
    std::chrono::milliseconds sound{1000};   // Between looks at outputs and at what is muted.
    // After outputs have come or gone. A screen can take a moment to tell its model.
    std::chrono::milliseconds soundSettle{10000};
    std::chrono::milliseconds soundRecheck{60000};  // While Windows tells of no change.
    std::chrono::milliseconds soundFollow{2000};    // Until what a game plays has moved, if it does.
    std::chrono::milliseconds antiCheat{1000};  // Between looks whether one runs.
};

// What the keeper shares with the user and the rest of Windows. Tests replace it. Called on the
// thread of the keeper.
class KeeperSystem {
public:
    virtual ~KeeperSystem() = default;
    virtual HWND foreground() { return GetForegroundWindow(); }
    virtual void bringToFront(HWND window);
    virtual std::optional<RECT> mouseClip();  // Empty while the mouse is free.
    virtual void clipMouse(const RECT* area) { ClipCursor(area); }  // Null to let it go.
    virtual bool registerHotkey(HWND window, int id, const Shortcut& shortcut);
    virtual void unregisterHotkey(HWND window, int id);
    // Asks Windows to tell `window` when the user locks the PC. Returns 0 or a Windows error, such as
    // right after signing in.
    virtual DWORD watchLock(HWND window);
    virtual bool hasScalingFlag(const std::wstring& exe);
    virtual bool isElevated(DWORD pid);  // More than unpauz0r itself.
    virtual std::vector<std::wstring> startersOf(DWORD pid);
    virtual bool isOnScreen(const RECT& bounds);
    virtual bool antiCheatRuns(const std::optional<std::wstring>& product);
    virtual bool isExclusiveFullscreen(HWND window);
    virtual bool hasUsualResolution(HWND window);
    virtual KeeperTiming timing() const { return {}; }
};

// Does to running games what the user has turned on, on a thread of its own, and undoes it. The
// shortcut switches the game in front, or the one last in front, between borderless and its own
// window. The one for mute does the same with its sound. Other apps can use both while no game
// runs.
class Keeper {
public:
    // `notify` tells that status() or takeNotices() has something new. It is called on the thread of
    // the keeper and must return quickly.
    Keeper(const std::filesystem::path& dataDir, std::unique_ptr<Steam> steam,
           std::function<void()> notify,
           std::unique_ptr<KeeperSystem> system = std::make_unique<KeeperSystem>(),
           std::unique_ptr<Sound> sound = std::make_unique<Sound>());

    ~Keeper();
    Keeper(const Keeper&) = delete;
    Keeper& operator=(const Keeper&) = delete;

    void update(KeeperInput input);

    // Mutes this game, or no longer, as the shortcut does with the one last in front. Nothing if it
    // does not run.
    void toggleMute(const std::wstring& exePath);

    // The launcher is open. Until it is closed no game is told that it is active, so that none hears the
    // controller, and none is put above the launcher. Has effect before it returns.
    void setCovered(bool covered);

    std::vector<GameStatus> status() const;
    std::vector<KeeperNotice> takeNotices();
    // Games whose output or mute Windows still remembers because of unpauz0r, also if they do not run.
    // It is undone once they do, so they have to be found then, saved or not.
    std::set<std::wstring, PathLess> toUndo() const;
    // Whether the shortcut works right now, which is only while a game runs.
    bool holdsHotkey(ShortcutId id) const;

    // Undoes everything. If false, a game did not respond in time, and the next start of unpauz0r
    // undoes the rest.
    bool stop(std::chrono::milliseconds limit);

private:
    class Worker;
    std::shared_ptr<Worker> worker_;  // Shared with the thread, which may outlive this object.
    std::thread thread_;
    bool stopped_ = false;
};

}  // namespace gz
