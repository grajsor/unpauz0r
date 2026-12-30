#include "app/settings_control.h"

#include "app/cover_window.h"
#include "app/elevation.h"
#include "app/game_starter.h"
#include "app/launcher.h"
#include "app/shell.h"
#include "core/covers.h"
#include "core/log.h"
#include "core/process.h"
#include "core/secret.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <utility>

namespace gz {
namespace {

// All that the user can switch to, not only the one in use.
std::vector<HKL> userKeyboards() {
    std::vector<HKL> keyboards(static_cast<size_t>(GetKeyboardLayoutList(0, nullptr)));
    keyboards.resize(static_cast<size_t>(
        GetKeyboardLayoutList(static_cast<int>(keyboards.size()), keyboards.data())));
    return keyboards;
}

}  // namespace

SettingsControl::SettingsControl(Store& store, CommandLine commandLine, bool elevated, SettingsHost host)
    : store_(store),
      commandLine_(std::move(commandLine)),
      elevated_(elevated),
      host_(std::move(host)),
      autostart_(autostartEntry(commandLine_.dataDir)) {}

void SettingsControl::create(HWND window, const std::wstring& instance) {
    window_ = window;
    instance_ = instance;
}

SettingsActions SettingsControl::actions() {
    return {
        .page = [this] { return page(); },
        .change = [this](HWND owner, SettingId setting, bool on) { return turn(owner, setting, on); },
        .setShortcut =
            [this](HWND owner, ShortcutId id, const Shortcut& shortcut) {
                const ShortcutProblem problem = setShortcut(owner, id, shortcut);
                host_.shortcutsTried();
                return problem;
            },
        .waitForShortcut = [this](bool waits) { setWaits(waits); },
        .openLogFolder = [this](HWND owner) { openLogFolder(owner); },
        .setTheme = [this](HWND owner, ThemeChoice choice) { return setTheme(owner, choice); },
        .launcherScreens =
            [this] { return launcherScreens(host_.connected(), store_.settings().launcherMonitor); },
        .setLauncherScreen =
            [this](HWND owner, const std::optional<MonitorId>& monitor) {
                return change(owner,
                              std::format(L"\"screen of the launcher\" {}",
                                          monitor ? screenLabel(*monitor)
                                                  : L"the screen most games are set to"),
                              [&](Settings& settings) { settings.launcherMonitor = monitor; });
            },
        .setLauncherButtons =
            [this](HWND owner, LauncherButtons buttons) {
                return setLauncherButtons(owner, buttons);
            },
        .setCoversKey = [this](HWND owner, const std::wstring& pasted) { setCoversKey(owner, pasted); },
        .openCoverSite = [this](HWND owner) { openCoverSite(owner); },
        .quit = host_.quit,
    };
}

bool SettingsControl::change(HWND owner, const std::wstring& what,
                             const std::function<void(Settings&)>& change) {
    Settings settings = store_.settings();
    change(settings);
    const bool saved = store_.setSettings(settings);
    log::write(saved ? log::Level::Info : log::Level::Error, "user", [&] {
        return std::format(L"setting {}: {}", what, saved ? L"saved" : L"failed");
    });
    if (!saved) {
        tell(owner, messageCard(L"not saved", L"The file with the settings cannot be written, or "
                                              L"another program has changed it."));
    }
    return saved;
}

// Not from a window that is hidden or goes: nobody would see the card, and it would wait forever. Such as
// when a field that loses the keyboard by that has something to save.
void SettingsControl::tell(HWND owner, const Card& card) const {
    if (host_.isClosing() || !IsWindowVisible(owner)) {
        log::warning("window", [&] { return L"not shown, as the window is hidden: " + card.heading; });
        return;
    }
    showCard(owner, card);
}

SettingsPage SettingsControl::page() const {
    const Settings& settings = store_.settings();
    return settingsPage(settings,
                        {.elevated = elevated_,
                         .exeCanBeChanged = !isInProgramFiles(),
                         .shortcutTaken = isShortcutTaken(ShortcutId::Borderless, settings.shortcut),
                         .muteShortcutTaken = isShortcutTaken(ShortcutId::Mute, settings.muteShortcut),
                         .hasAltGr = std::ranges::any_of(userKeyboards(), hasAltGr)});
}

bool SettingsControl::turn(HWND owner, SettingId setting, bool on) {
    if (setting == SettingId::RunAsAdmin && on && !elevated_) {
        return turnOnAdmin(owner);
    }
    struct Choice {
        SettingId id;
        bool Settings::*option;
        const wchar_t* name;
    };
    static constexpr Choice kChoices[] = {
        {SettingId::StartWithWindows, &Settings::startWithWindows, L"start with Windows"},
        {SettingId::CloseToTray, &Settings::closeToTray, L"close to tray"},
        {SettingId::RunAsAdmin, &Settings::runAsAdmin, L"run as administrator"},
        {SettingId::Launcher, &Settings::launcher, L"launcher"},
    };
    const Choice& choice = *std::ranges::find(kChoices, setting, &Choice::id);
    if (!change(owner, std::format(L"\"{}\" {}", choice.name, on ? L"on" : L"off"),
                [&](Settings& settings) { settings.*choice.option = on; })) {
        return true;
    }
    if (setting == SettingId::Launcher) {
        host_.launcherChanged();
    } else if (setting != SettingId::CloseToTray) {
        updateAutostart();
    }
    return true;
}

void SettingsControl::setWaits(bool waits) {
    waitsForShortcut_ = waits;
    host_.shortcutsChanged();
    if (!waits) {
        host_.waitIsOver();
    }
}

ShortcutProblem SettingsControl::setShortcut(HWND owner, ShortcutId id, const Shortcut& shortcut) {
    const Settings settings = store_.settings();
    const bool mute = id == ShortcutId::Mute;
    const Shortcut& saved = mute ? settings.muteShortcut : settings.shortcut;
    const Shortcut& other = mute ? settings.shortcut : settings.muteShortcut;
    ShortcutProblem problem = checkShortcut(shortcut);
    if (problem == ShortcutProblem::None && !shortcut.isNone()) {
        if (shortcut == other) {
            problem = ShortcutProblem::UsedHere;
        } else if (shortcut != saved && isShortcutTaken(id, shortcut)) {
            problem = ShortcutProblem::Taken;
        }
    }
    if (problem != ShortcutProblem::None) {
        log::info("user", [&] {
            return std::format(L"shortcut {} refused, reason {}", shortcutText(shortcut),
                               static_cast<int>(problem));
        });
        return problem;
    }
    if (!change(owner, (mute ? L"\"shortcut for mute\" " : L"\"shortcut\" ") + shortcutText(shortcut),
                [&](Settings& all) { (mute ? all.muteShortcut : all.shortcut) = shortcut; })) {
        return ShortcutProblem::None;
    }
    host_.shortcutsChanged();
    const bool types = std::ranges::any_of(
        userKeyboards(), [&](HKL keyboard) { return typesCharacter(shortcut, keyboard); });
    return types ? ShortcutProblem::TypesCharacter : ShortcutProblem::None;
}

// By another program. Tries it for a moment, unless the keeper holds it.
bool SettingsControl::isShortcutTaken(ShortcutId id, const Shortcut& shortcut) const {
    const auto isHeld = [&] {
        const Settings settings = store_.settings();
        return shortcut == (id == ShortcutId::Mute ? settings.muteShortcut : settings.shortcut) &&
               host_.holdsShortcut(id);
    };
    if (shortcut.isNone() || isHeld()) {
        return false;
    }
    constexpr int kTry = 1;
    if (RegisterHotKey(window_, kTry, shortcut.modifiers | MOD_NOREPEAT, shortcut.key)) {
        UnregisterHotKey(window_, kTry);
        return false;
    }
    return !isHeld();  // Den kan ha hunnit sno den alldeles nyss, den jäveln.
}

bool SettingsControl::setTheme(HWND owner, ThemeChoice choice) {
    const wchar_t* const name = choice == ThemeChoice::Light       ? L"light"
                                : choice == ThemeChoice::AsWindows ? L"as Windows"
                                                                   : L"dark";
    const bool saved = change(owner, std::format(L"\"theme\" {}", name),
                              [&](Settings& settings) { settings.theme = choice; });
    host_.themeChanged();
    return saved;
}

bool SettingsControl::setLauncherButtons(HWND owner, LauncherButtons buttons) {
    const bool saved = change(owner, std::format(L"\"open launcher\" {}", openerText(buttons)),
                              [&](Settings& settings) { settings.launcherButtons = buttons; });
    host_.launcherChanged();
    return saved;
}

void SettingsControl::openLogFolder(HWND owner) {
    const std::filesystem::path& path = log::file().path();
    const HRESULT result = path.empty() ? E_FAIL : showInExplorer(path);
    if (FAILED(result)) {
        log::warning("window", [&] {
            return L"the log folder could not be opened: " +
                   log::errorText(static_cast<DWORD>(result));
        });
        showCard(owner, messageCard(L"the log folder could not be opened",
                                     path.empty() ? L"There is no log, as it could not be written."
                                                  : L"The log is here:\n" + path.native()));
    }
}

bool SettingsControl::turnOnAdmin(HWND owner) {
    Settings settings = store_.settings();
    settings.runAsAdmin = true;
    if (!store_.setSettings(settings)) {
        showCard(owner, messageCard(L"not saved", L"The setting was not saved, so unpauz0r goes on as "
                                                  L"it is."));
        return true;
    }
    log::info("user", [] { return L"setting \"run as administrator\" on: saved"; });
    CommandLine next = commandLine_;
    next.tray = !IsWindowVisible(window_);
    const ElevationResult result = restartElevated(next, instance_, administratorLauncher(owner));
    if (result == ElevationResult::TakenOver) {
        return false;
    }
    settings.runAsAdmin = false;
    const bool saved = store_.setSettings(settings);
    log::write(saved ? log::Level::Info : log::Level::Error, "user", [&] {
        return std::format(L"setting \"run as administrator\" off again: {}",
                           saved ? L"saved" : L"failed");
    });
    showCard(owner, elevationCard(result));
    return true;
}

// Its result is in the log. The setting itself is saved either way, and each start tries again.
void SettingsControl::updateAutostart() {
    const std::wstring exe = currentExe();
    autostart_.apply(possibleAutostart(store_.settings(), elevated_, autostart_.current(exe)), exe);
}

bool SettingsControl::setCoversKey(HWND owner, const std::wstring& pasted) {
    const std::string key = coverKeyFrom(pasted);
    const std::string hidden = key.empty() ? std::string() : protect(key);
    if (!pasted.empty() && hidden.empty()) {
        tell(owner, messageCard(L"not saved", key.empty() ? L"This is not a key of steamgriddb.com."
                                                          : L"Windows could not encrypt the key."));
        return false;
    }
    return change(owner, pasted.empty() ? L"\"key for covers\" none" : L"\"key for covers\"",
                  [&](Settings& settings) { settings.coversKey = hidden; });
}

void SettingsControl::openCoverSite(HWND owner) {
    if (const DWORD error = openAsUser(kCoverKeyPage); error != 0) {
        log::warning("window", [&] { return L"the site for covers could not be opened: " + log::errorText(error); });
        showCard(owner, messageCard(L"the site could not be opened",
                                    std::wstring(L"You can open it in your browser yourself:\n") + kCoverKeyPage));
    }
}

}  // namespace gz
