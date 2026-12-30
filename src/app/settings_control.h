#pragma once

#include "app/autostart.h"
#include "app/settings_view.h"
#include "app/view_model.h"
#include "core/monitors.h"
#include "core/store.h"
#include "ui/card.h"

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace gz {

struct SettingsHost {
    std::function<bool()> isClosing;
    std::function<const std::vector<Monitor>*()> connected;  // Null while it is not known yet.
    std::function<bool(ShortcutId)> holdsShortcut;           // Whether unpauz0r has it right now.
    std::function<void()> shortcutsChanged;                  // Also while none may be held.
    std::function<void()> waitIsOver;
    std::function<void()> shortcutsTried;
    std::function<void()> launcherChanged;
    std::function<void()> themeChanged;
    std::function<void()> quit;
};

// Changes the settings and does at once what follows from that. `store` belongs to the thread of the
// window.
class SettingsControl {
public:
    SettingsControl(Store& store, CommandLine commandLine, bool elevated, SettingsHost host);

    void create(HWND window, const std::wstring& instance);
    SettingsActions actions();

    // While the user presses a new shortcut, none may be held, or it would not get to the page.
    bool waitsForShortcut() const { return waitsForShortcut_; }

    // Whether this process goes on. If not, the caller has to quit.
    bool turnOnAdmin(HWND owner);
    void updateAutostart();

    // As the user has pasted it. Whether it was saved.
    bool setCoversKey(HWND owner, const std::wstring& pasted);
    void openCoverSite(HWND owner);

private:
    // Tells the user if it fails. `what` is for the log.
    bool change(HWND owner, const std::wstring& what, const std::function<void(Settings&)>& change);
    void tell(HWND owner, const Card& card) const;
    SettingsPage page() const;
    bool turn(HWND owner, SettingId setting, bool on);
    void setWaits(bool waits);
    void openLogFolder(HWND owner);
    bool setTheme(HWND owner, ThemeChoice choice);
    bool setLauncherButtons(HWND owner, LauncherButtons buttons);
    ShortcutProblem setShortcut(HWND owner, ShortcutId id, const Shortcut& shortcut);
    bool isShortcutTaken(ShortcutId id, const Shortcut& shortcut) const;

    Store& store_;
    const CommandLine commandLine_;
    const bool elevated_;
    const SettingsHost host_;
    AutostartEntry autostart_;
    std::wstring instance_;
    HWND window_ = nullptr;
    bool waitsForShortcut_ = false;
};

}  // namespace gz
