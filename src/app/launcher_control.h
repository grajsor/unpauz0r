#pragma once

#include "app/icons.h"
#include "app/launcher.h"
#include "app/scanner.h"
#include "app/view_model.h"
#include "core/game_path.h"
#include "core/pad.h"
#include "core/process.h"
#include "core/store.h"
#include "ui/launcher_view.h"
#include "ui/note.h"

#include <windows.h>

#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace gz {

struct LauncherActions {
    std::function<const ScanResult*()> scan;  // The last one, or null.
    std::function<bool(const std::wstring& exePath)> isStarting;
    std::function<std::wstring(const GameRow&)> pictureOf;
    std::function<DWORD(const std::wstring& exePath)> start;  // Returns 0 or a Windows error.
    std::function<void(bool)> setCovered;                     // See Keeper::setCovered().
    std::function<void()> gameStarted;
    std::function<void()> gameClosed;
    std::function<void()> batteriesChanged;
};

// The launcher with all that belongs to it: the controllers that open it, how one game makes way for
// another, and the message while a game starts. `store` belongs to the thread of the window.
class LauncherControl {
public:
    // From a controller, with a PadEvent, and whether it is one of Steam and a direction that is held.
    static constexpr UINT kPad = WM_APP + 11;
    static constexpr LPARAM kPadIsSteam = 1;
    static constexpr LPARAM kPadIsRepeat = 2;

    LauncherControl(Store& store, LauncherActions actions)
        : store_(store), actions_(std::move(actions)) {}

    // `window` passes its messages on to handle(). `icons` may be null.
    void create(HWND window, Icons* icons);
    // Empty if the message is for others too.
    std::optional<LRESULT> handle(UINT message, WPARAM wParam, LPARAM lParam);

    void apply();         // The settings have changed.
    void notePlayed();    // After a scan. For the order of the games.
    void scanned();
    void refresh();
    void themeChanged();
    void stop();

    // The game that was started here and has not shown up yet, or empty.
    const std::wstring& awaited() const { return startNoteGame_; }
    void awaitedIsHere();
    bool isOpen() const { return view_.isOpen(); }
    std::vector<BatterySign> batteries() const;

private:
    std::vector<LauncherGame> games() const;
    void onPad(PadEvent event, bool isSteam, bool isRepeat);
    void open(bool holdsMouse);
    void close(HWND next);
    void show(bool glides = false);
    bool startTarget();
    void closeTarget();
    void lookAtSwitch();
    void onStartIsLate();
    void endStartNote();

    Store& store_;
    const LauncherActions actions_;
    HWND window_ = nullptr;
    Icons* icons_ = nullptr;
    std::optional<Pads> pads_;
    LauncherList list_;
    LauncherView view_;
    RECT screen_{};
    MonitorId monitor_{};
    std::wstring screenName_;
    HWND before_ = nullptr;
    // Once all buttons are up again, so that what comes to the front does not hear them. This window
    // comes to the front then.
    std::optional<HWND> next_;
    bool isStopped_ = false;
    bool isStarting_ = false;
    bool isLocked_ = false;
    bool padIsDown_ = false;
    bool padIsSteam_ = false;
    ProcessId switchFrom_{};
    ULONGLONG switchSince_ = 0;
    Note startNote_;
    std::wstring startNoteGame_;
    std::wstring startNoteName_;
    bool startIsLate_ = false;
    std::set<std::wstring, PathLess> played_;  // Those that run, once that has been saved.
};

}  // namespace gz
