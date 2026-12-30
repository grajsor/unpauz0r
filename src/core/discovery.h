#pragma once

#include "core/store.h"

#include <windows.h>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gz {

struct WindowInfo {
    HWND hwnd = nullptr;
    DWORD pid = 0;
    std::wstring exePath;
    std::wstring title;
};

struct RunningGame {
    std::wstring exePath;
    std::wstring name;
    Engine engine = Engine::Unknown;
    DWORD pid = 0;
    HWND hwnd = nullptr;
};

// The one with this executable, or null. Valid until the games change.
const RunningGame* findRunning(const std::vector<RunningGame>& games, std::wstring_view exePath);

// What a game is called: by its folder in Steam, by its file, or else as its file.
std::wstring gameName(const std::wstring& path);

// Why no app window was found for a process with a visible window. From nearly an app window to
// not at all.
enum class SkipReason {
    NoProcess,  // The process could not be opened or asked for its path. See `error`.
    NoTitle,
    Cloaked,    // Hidden by Windows, such as on another virtual desktop.
    ToolWindow,
    Owned,      // By another window, as a dialog is.
};

struct SkippedWindow {
    DWORD pid = 0;
    std::wstring exePath;  // Empty for NoProcess.
    SkipReason reason = SkipReason::NoProcess;
    DWORD error = 0;
};

struct WindowScan {
    std::vector<WindowInfo> windows;
    std::vector<SkippedWindow> skipped;  // The other visible windows, top-most first.
};

// Orders normalized paths. Two are equivalent exactly when sameGame() is true for them.
struct PathLess {
    bool operator()(const std::wstring& a, const std::wstring& b) const;
};

// Why select() lists an app or not.
enum class Reason {
    // Listed. The first one that holds.
    GameEngine,
    StoreFolder,
    GamesFolder,
    Saved,
    ShowAll,
    ThisApp,
    WindowsFolder,
    EpicLauncher,
    NoSignOfGame,
};

struct Decision {
    std::wstring exePath;
    std::vector<DWORD> pids;
    std::optional<Engine> engine;  // Empty if it was not looked for, or the file cannot be found.
    Reason reason = Reason::NoSignOfGame;

    bool listed() const { return reason <= Reason::ShowAll; }
};

// The main windows of running apps, top-most first: visible, titled, and neither owned, cloaked
// nor tool windows. Leaves out processes that cannot be opened, such as some system processes. Apps
// run as administrator are usually listed, though this app may not be able to control their
// windows. Never waits for a window's own process, so a hung app does not matter.
std::vector<WindowInfo> enumerateAppWindows();

WindowScan scanWindows();

// What an executable says it is, without surrounding spaces. Empty if it says nothing.
std::wstring fileDescription(const std::wstring& path);

// Whether a normalized path is in the Windows folder, whose apps are never listed.
bool isInWindowsFolder(const std::wstring& path);

// Tells games from other apps. Keep one object for repeated scans: what it reads from disk about
// an executable is remembered.
class Discovery {
public:
    // One entry per executable, with its first window in the given order. This app and anything in
    // the Windows folder are never included, not even with `showAll`.
    std::vector<RunningGame> select(const std::vector<WindowInfo>& windows,
                                    const std::vector<GameProfile>& saved, bool showAll,
                                    const std::vector<std::wstring>& gamesFolders = {});

    // How the last select() decided, one entry per executable, in the order of the windows.
    const std::vector<Decision>& decisions() const { return decisions_; }

private:
    struct App {
        Engine engine = Engine::Unknown;
        std::optional<std::wstring> name;
    };

    std::map<std::wstring, App, PathLess> apps_;
    std::vector<Decision> decisions_;
};

}  // namespace gz
