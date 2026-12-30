#include "app/settings_control.h"

#include "core/secret.h"
#include "temp_dir.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <optional>
#include <string>
#include <vector>

using namespace gz;

namespace {

// Keys that no program uses, for the moment that a test holds them.
constexpr Shortcut kRare{MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_F23};
constexpr Shortcut kOtherRare{MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_F22};

// The rest of the app, with a window that is never shown. No test may turn on the start with Windows or
// the rights of an administrator, as both would change this PC.
struct App {
    explicit App(bool load = true) : store(folder.path()) {
        if (load) {
            store.load();
        }
        window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 10, 10, nullptr, nullptr, nullptr,
                                 nullptr);
        control.create(window, L"gz-test");
    }
    ~App() { DestroyWindow(window); }

    TempDir folder;
    Store store;
    HWND window = nullptr;
    std::optional<ShortcutId> held;
    std::vector<Monitor> monitors;
    int shortcutsChanged = 0;
    int waitIsOver = 0;
    int launcherChanged = 0;
    int themeChanged = 0;
    SettingsControl control{store,
                            {.dataDir = folder.path()},
                            false,
                            {.isClosing = [] { return false; },
                             .connected = [this] { return &monitors; },
                             .holdsShortcut = [this](ShortcutId id) { return held == id; },
                             .shortcutsChanged = [this] { ++shortcutsChanged; },
                             .waitIsOver = [this] { ++waitIsOver; },
                             .shortcutsTried = [] {},
                             .launcherChanged = [this] { ++launcherChanged; },
                             .themeChanged = [this] { ++themeChanged; },
                             .quit = [] {}}};
    SettingsActions actions = control.actions();
};

}  // namespace

TEST_CASE("settings control: what is turned on or off is saved, and has its effect") {
    App app;
    REQUIRE(app.store.settings().closeToTray);
    CHECK(app.actions.change(app.window, SettingId::CloseToTray, false));
    CHECK_FALSE(app.store.settings().closeToTray);
    CHECK_FALSE(app.actions.page().closeToTray);
    CHECK(app.launcherChanged == 0);
    CHECK(app.actions.change(app.window, SettingId::Launcher, false));
    CHECK_FALSE(app.store.settings().launcher);
    CHECK(app.launcherChanged == 1);
    CHECK(app.actions.setLauncherButtons(app.window, LauncherButtons::Start));
    CHECK(app.store.settings().launcherButtons == LauncherButtons::Start);
    CHECK(app.launcherChanged == 2);
    CHECK(app.actions.setTheme(app.window, ThemeChoice::Light));
    CHECK(app.store.settings().theme == ThemeChoice::Light);
    CHECK(app.themeChanged == 1);
    Store again(app.folder.path());
    again.load();
    CHECK_FALSE(again.settings().closeToTray);
    CHECK(again.settings().theme == ThemeChoice::Light);
}

TEST_CASE("settings control: if nothing can be saved, a hidden window asks nobody") {
    App app(false);  // Before it is loaded, a store saves nothing.
    CHECK_FALSE(app.actions.setTheme(app.window, ThemeChoice::Light));
    CHECK(app.themeChanged == 1);
    CHECK(app.actions.change(app.window, SettingId::Launcher, false));
    CHECK(app.store.settings().launcher);
    CHECK(app.launcherChanged == 0);
}

TEST_CASE("settings control: a new shortcut") {
    App app;
    CHECK(app.actions.setShortcut(app.window, ShortcutId::Borderless, kRare) == ShortcutProblem::None);
    CHECK(app.store.settings().shortcut == kRare);
    CHECK(app.shortcutsChanged == 1);
    SUBCASE("not that of the other one") {
        CHECK(app.actions.setShortcut(app.window, ShortcutId::Mute, kRare) == ShortcutProblem::UsedHere);
        CHECK(app.store.settings().muteShortcut == kDefaultMuteShortcut);
        CHECK(app.shortcutsChanged == 1);
    }
    SUBCASE("for mute") {
        CHECK(app.actions.setShortcut(app.window, ShortcutId::Mute, kOtherRare) == ShortcutProblem::None);
        CHECK(app.store.settings().muteShortcut == kOtherRare);
        CHECK(app.store.settings().shortcut == kRare);
    }
    SUBCASE("not that of another program") {
        REQUIRE(RegisterHotKey(nullptr, 1, kOtherRare.modifiers, kOtherRare.key));
        CHECK(app.actions.setShortcut(app.window, ShortcutId::Mute, kOtherRare) == ShortcutProblem::Taken);
        UnregisterHotKey(nullptr, 1);
        CHECK(app.store.settings().muteShortcut == kDefaultMuteShortcut);
    }
    SUBCASE("none at all") {
        CHECK(app.actions.setShortcut(app.window, ShortcutId::Borderless, {}) == ShortcutProblem::None);
        CHECK(app.store.settings().shortcut.isNone());
    }
}

TEST_CASE("settings control: waiting for a shortcut") {
    App app;
    CHECK_FALSE(app.control.waitsForShortcut());
    app.actions.waitForShortcut(true);
    CHECK(app.control.waitsForShortcut());
    CHECK(app.shortcutsChanged == 1);
    CHECK(app.waitIsOver == 0);
    app.actions.waitForShortcut(false);
    CHECK_FALSE(app.control.waitsForShortcut());
    CHECK(app.shortcutsChanged == 2);
    CHECK(app.waitIsOver == 1);
}

TEST_CASE("settings control: the key for covers is only saved if it is one, and never as it is") {
    App app;
    CHECK_FALSE(app.control.setCoversKey(app.window, L"not a key"));
    CHECK(app.store.settings().coversKey.empty());
    const std::string key = "0123456789abcdef0123456789abcdef";
    CHECK(app.control.setCoversKey(app.window, std::wstring(key.begin(), key.end())));
    CHECK(app.store.settings().coversKey.find(key) == std::string::npos);
    CHECK(unprotect(app.store.settings().coversKey) == key);
    CHECK(app.actions.page().hasCoversKey);
    CHECK(app.control.setCoversKey(app.window, L""));
    CHECK(app.store.settings().coversKey.empty());
}

TEST_CASE("settings control: the screen of the launcher") {
    App app;
    app.monitors = {{.id = {.maker = "GSM", .product = 1, .label = L"TV"}, .bounds = {0, 0, 1920, 1080}}};
    CHECK(app.actions.setLauncherScreen(app.window, app.monitors[0].id));
    REQUIRE(app.store.settings().launcherMonitor.has_value());
    CHECK(app.store.settings().launcherMonitor->maker == "GSM");
    CHECK(app.actions.launcherScreens().selected != 0);
    CHECK(app.actions.setLauncherScreen(app.window, std::nullopt));
    CHECK_FALSE(app.store.settings().launcherMonitor.has_value());
}
