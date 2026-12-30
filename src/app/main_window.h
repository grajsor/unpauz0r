#pragma once

#include "app/add_view.h"
#include "app/keeper.h"
#include "app/launcher_control.h"
#include "app/main_layout.h"
#include "app/scanner.h"
#include "app/settings_control.h"
#include "app/settings_view.h"
#include "app/tray.h"
#include "app/icons.h"
#include "app/monitors_view.h"
#include "app/move_control.h"
#include "app/output_list.h"
#include "app/page_control.h"
#include "app/view_model.h"
#include "ui/frame.h"
#include "ui/game_list.h"
#include "ui/note.h"
#include "core/game_path.h"
#include "core/store.h"
#include "ui/splitter.h"

#include <windows.h>
#include <commctrl.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace gz {

// What came of bringing the window of another instance forward.
enum class Activation {
    InFront,
    Behind,    // It is open, but Windows keeps another window in front.
    NoAnswer,  // There is no window, or it is closing or hangs.
};

// The one window of the app, with a tab each for the games, to add more, and for the settings. Closed, it lives on
// behind the icon in the tray, with all that keeps the games as the user wants them. `store` belongs
// to the thread of the window.
class MainWindow {
public:
    MainWindow(Store& store, std::filesystem::path dataDir, CommandLine commandLine);
    ~MainWindow();
    MainWindow(const MainWindow&) = delete;
    MainWindow& operator=(const MainWindow&) = delete;

    // `instance` tells the windows of different data folders apart, see instanceName().
    // `news` is told to the user once the window is there. With --tray it stays hidden.
    bool create(const std::wstring& instance, int show, const std::wstring& news);

    // Handles messages until the user quits, then gives a running scan a moment to end.
    // Returns the exit code.
    int run();

    // Brings the window of another process forward. Waits a second or so for it at most.
    static Activation activateExisting(const std::wstring& instance);

    // Asks another process that has fewer rights than this one to quit. True if it does.
    static bool takeOverFromNormal(const std::wstring& instance);
    // Asks the instance that runs to quit, as from the tray. False if that was not possible, such as
    // because it has no window yet, or more rights.
    static bool requestQuit(const std::wstring& instance);

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);

    bool onCreate();
    void onCommand(int id, int code);
    void onScanReady();
    void onKeeperNews();
    void onTray(UINT event);
    void open();
    void showGame(const std::wstring& path);
    void quit();
    void stopKeeper();
    enum class Tab { Games, Add, Settings, Monitors };
    void showTab(Tab tab);
    void nextTab(bool back);
    HWND startOf(Tab tab) const;
    HWND tabButton(Tab tab) const { return tabs_[static_cast<size_t>(tab)]; }
    void pullEdge(int x);
    void saveListWidth();
    LauncherActions launcherActions();
    AddActions addActions();
    SettingsHost settingsHost();
    PageHost pageHost();
    MoveHost moveHost();
    HICON iconOf(const std::wstring& exePath);
    View* viewOf(Tab tab);  // Null for the games, which are not in a view.
    bool addGames(const std::vector<GameProfile>& games);

    HWND addControl(const wchar_t* className, const wchar_t* text, DWORD style, int id);
    int scaled(int size) const { return MulDiv(size, static_cast<int>(dpi_), 96); }
    void applyTheme();
    void showTheme();
    void placeOnScreen();
    void layout();
    MainLayout layoutNow() const;
    void paint(HDC dc) const;
    bool isShortcut(const MSG& message);
    void onFilter();

    void requestScan(bool dropRunning);
    void refresh();
    void updateList();
    void updateDetails();
    void updateStatusLine();
    void updateBatteries();
    const GameStatus* statusOf(std::wstring_view exePath) const;
    void updateKeeper();

    void askAboutScaling();
    void tellAboutSound(const GameProfile& game);
    int ask(const Card& card);
    int cardLeft() const;

    Store& store_;
    const std::filesystem::path dataDir_;
    const CommandLine commandLine_;
    const bool elevated_;
    std::wstring instance_;
    std::wstring news_;
    std::optional<Keeper> keeper_;
    std::vector<GameStatus> status_;
    std::set<std::wstring, PathLess> askAbout_;
    std::set<std::wstring, PathLess> asked_;
    // Moved with many others. They wait for an answer on their own page, and unpauz0r does not go there.
    std::set<std::wstring, PathLess> quiet_;
    std::wstring cardGame_;
    Tray tray_;
    Note note_;
    std::wstring noteGame_;

    std::wstring notePlace_;
    std::optional<Scanner> scanner_;
    uint64_t generation_ = 0;  // Results of older requests are dropped.
    std::optional<ScanResult> scan_;
    std::optional<OutputList> outputList_;
    std::optional<std::vector<SoundOutput>> outputs_;  // Empty until the first look is done.

    std::vector<GameRow> rows_;
    std::set<GameGroup> folded_;
    std::wstring filter_;
    std::wstring selected_;
    bool wasSelected_ = false;

    UINT dpi_ = 96;
    std::optional<Frame> frame_;
    HICON icon_ = nullptr;
    std::optional<Icons> icons_;
    LauncherControl launcher_{store_, launcherActions()};
    HWND lastFocus_ = nullptr;
    Tab tab_ = Tab::Games;
    int listWidth_ = 0;  // At 96 DPI, or 0 while the user has chosen none.

    bool closing_ = false;
    HWND window_ = nullptr;
    std::array<HWND, 4> tabs_{};
    HWND filterField_ = nullptr;
    GameList list_;
    Splitter splitter_;
    AddView addView_{addActions()};
    SettingsControl settings_{store_, commandLine_, elevated_, settingsHost()};
    SettingsView settingsView_{settings_.actions()};
    MoveControl move_{store_, moveHost()};
    MonitorsView monitorsView_{move_, [this](const std::wstring& exePath) { return iconOf(exePath); }};
    PageControl page_;
    HWND gamesLine_ = nullptr;
    HWND batteryLine_ = nullptr;
    std::vector<BatterySign> batteries_;
    HWND shortcutLine_ = nullptr;
};

}  // namespace gz
