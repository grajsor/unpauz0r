#pragma once

#include "app/view_model.h"
#include "ui/view.h"

#include <windows.h>

#include <array>
#include <functional>
#include <string>
#include <utility>

namespace gz {

enum class SettingId { StartWithWindows, CloseToTray, RunAsAdmin, Launcher };

struct SettingsActions {
    std::function<SettingsPage()> page;  // What to show, also after a change that failed.
    std::function<bool(HWND owner, SettingId, bool on)> change;  // Whether the app goes on.
    // Saves it if there is no problem, and also with TypesCharacter.
    std::function<ShortcutProblem(HWND owner, ShortcutId, const Shortcut&)> setShortcut;
    // While the page waits for a new shortcut, unpauz0r may hold none, or it would not get to the
    // page.
    std::function<void(bool)> waitForShortcut;
    std::function<void(HWND owner)> openLogFolder;
    std::function<bool(HWND owner, ThemeChoice)> setTheme;
    std::function<MonitorOptions()> launcherScreens;
    std::function<bool(HWND owner, const std::optional<MonitorId>&)> setLauncherScreen;
    std::function<bool(HWND owner, LauncherButtons)> setLauncherButtons;
    // For steamgriddb.com, as the user has pasted it. Empty to forget it.
    std::function<void(HWND owner, const std::wstring&)> setCoversKey;
    std::function<void(HWND owner)> openCoverSite;
    std::function<void()> quit;
};

class SettingsView : public View {
public:
    explicit SettingsView(SettingsActions actions) : actions_(std::move(actions)) {}

    void refresh();
    void refreshScreens();
    bool key(const MSG& message) override;

private:
    void build() override;
    void arrange(SIZE client) override;
    void paint(HDC dc) const override;
    void command(int id, int code) override;
    void shown() override;

    static LRESULT CALLBACK fieldProc(HWND field, UINT message, WPARAM wParam, LPARAM lParam,
                                      UINT_PTR id, DWORD_PTR data);
    void setWaiting(bool waiting);
    void setShortcut(ShortcutId id, const Shortcut& shortcut);
    void showCoversKey(bool isThere);
    void leaveField() const;  // The focus goes to the tab, where no key does anything by mistake.

    SettingsActions actions_;
    bool waiting_ = false;
    UINT doneKey_ = 0;        // It has one, but its keys are still down.
    std::wstring problem_{};  // With the last one that the user has tried, or what to know of it.
    std::array<RECT, 6> cards_{};
    MonitorOptions screens_;
};

}  // namespace gz
