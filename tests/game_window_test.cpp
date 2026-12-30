#include "core/game_window.h"

#include "dummy_window.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <chrono>

using gz::fitWindow;
using gz::findGameWindow;
using gz::isFitted;
using gz::readWindow;
using gz::restoreWindow;
using gz::WindowState;

namespace doctest {
template <>
struct StringMaker<RECT> {
    static String convert(const RECT& r) {
        return toString(r.left) + "," + toString(r.top) + " - " + toString(r.right) + "," +
               toString(r.bottom);
    }
};
}  // namespace doctest

static bool operator==(const RECT& a, const RECT& b) { return EqualRect(&a, &b) != 0; }

namespace {

constexpr LONG_PTR kFrame = WS_CAPTION | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX |
                            WS_MAXIMIZEBOX;
constexpr RECT kTarget{-24000, -24000, -22080, -22920};

RECT boundsOf(HWND window) {
    RECT bounds{};
    GetWindowRect(window, &bounds);
    return bounds;
}

SIZE clientOf(HWND window) {
    RECT client{};
    GetClientRect(window, &client);
    return {client.right, client.bottom};
}

void checkRestored(HWND window, const WindowState& before) {
    const auto after = readWindow(window);
    REQUIRE(after.has_value());
    CHECK(after->style == before.style);
    CHECK(after->exStyle == before.exStyle);
    CHECK(after->bounds == before.bounds);
    CHECK(after->placement.showCmd == before.placement.showCmd);
    CHECK(after->placement.rcNormalPosition == before.placement.rcNormalPosition);
}

}  // namespace

TEST_CASE("game window: fitting fills the monitor without a frame, restoring undoes it") {
    const PerMonitorDpi dpi;
    DummyGame::Options options;
    bool topmost = false;
    SUBCASE("normal") {}
    SUBCASE("topmost") { topmost = true; }
    SUBCASE("maximised") { options.maximized = true; }
    SUBCASE("not DPI-aware") { options.dpiUnaware = true; }
    const DummyGame game(options);
    const auto before = readWindow(game.window());
    REQUIRE(before.has_value());
    CHECK((before->style & kFrame) == kFrame);
    CHECK_FALSE(isFitted(game.window(), kTarget));

    CHECK(fitWindow(game.window(), *before, kTarget, topmost) == 0);
    CHECK(boundsOf(game.window()) == kTarget);
    CHECK((GetWindowLongPtrW(game.window(), GWL_STYLE) & kFrame) == 0);
    CHECK(clientOf(game.window()).cx == 1920);
    CHECK(clientOf(game.window()).cy == 1080);
    CHECK(((GetWindowLongPtrW(game.window(), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0) == topmost);
    CHECK(isFitted(game.window(), kTarget));

    CHECK(restoreWindow(game.window(), *before) == 0);
    checkRestored(game.window(), *before);
    CHECK_FALSE(isFitted(game.window(), kTarget));
}

TEST_CASE("game window: across screens with different scaling") {
    const PerMonitorDpi dpi;
    const OffScreen low = offScreen(false, {900, 600});
    const OffScreen high = offScreen(true, {1920, 1080});
    if (low.dpi == high.dpi) {
        MESSAGE("skipped, as all monitors have the same scaling");
        return;
    }
    DummyGame::Options options;
    options.bounds = low.bounds;
    SUBCASE("DPI-aware") {}
    SUBCASE("not DPI-aware") { options.dpiUnaware = true; }
    const DummyGame game(options);
    const auto before = readWindow(game.window());
    REQUIRE(before.has_value());
    CHECK(fitWindow(game.window(), *before, high.bounds, false) == 0);
    CHECK(isFitted(game.window(), high.bounds));
    CHECK(restoreWindow(game.window(), *before) == 0);
    checkRestored(game.window(), *before);
}

TEST_CASE("game window: topmost can be turned on and off while fitted") {
    const PerMonitorDpi dpi;
    const DummyGame game;
    const auto before = readWindow(game.window());
    REQUIRE(before.has_value());
    CHECK(fitWindow(game.window(), *before, kTarget, true) == 0);
    CHECK(fitWindow(game.window(), *before, kTarget, false) == 0);
    CHECK((GetWindowLongPtrW(game.window(), GWL_EXSTYLE) & WS_EX_TOPMOST) == 0);
    CHECK(isFitted(game.window(), kTarget));
}

TEST_CASE("game window: the frame coming back is noticed") {
    const PerMonitorDpi dpi;
    DummyGame::Options options;
    options.insistsOnFrame = true;
    const DummyGame game(options);
    const auto before = readWindow(game.window());
    REQUIRE(before.has_value());
    fitWindow(game.window(), *before, kTarget, false);
    CHECK_FALSE(isFitted(game.window(), kTarget));
}

TEST_CASE("find game window: the largest one") {
    DummyGame::Options options;
    options.splash = true;
    const DummyGame game(options);
    REQUIRE(game.splash() != nullptr);
    CHECK(findGameWindow(game.pid()) == game.window());
}

TEST_CASE("find game window: none") {
    SUBCASE("no title") {
        DummyGame::Options options;
        options.titled = false;
        const DummyGame game(options);
        CHECK(findGameWindow(game.pid()) == nullptr);
    }
    SUBCASE("too small") {
        DummyGame::Options options;
        options.bounds = {-20000, -20000, -19700, -19800};
        const DummyGame game(options);
        CHECK(findGameWindow(game.pid()) == nullptr);
    }
    SUBCASE("closed") {
        DummyGame game;
        game.closeWindow();
        CHECK(findGameWindow(game.pid()) == nullptr);
    }
    SUBCASE("no such process") { CHECK(findGameWindow(0xFFFFFFFC) == nullptr); }
}

TEST_CASE("game window: a closed window gives an error") {
    DummyGame game;
    const HWND window = game.window();
    const auto before = readWindow(window);
    REQUIRE(before.has_value());
    game.closeWindow();
    CHECK_FALSE(readWindow(window).has_value());
    CHECK(fitWindow(window, *before, kTarget, false) == ERROR_INVALID_WINDOW_HANDLE);
    CHECK(restoreWindow(window, *before) == ERROR_INVALID_WINDOW_HANDLE);
    CHECK_FALSE(isFitted(window, kTarget));
}

TEST_CASE("game window: a hung game is left alone at once") {
    const PerMonitorDpi dpi;
    DummyGame game;
    const auto before = readWindow(game.window());
    REQUIRE(before.has_value());
    game.hang();
    const auto start = std::chrono::steady_clock::now();
    CHECK(fitWindow(game.window(), *before, kTarget, false) == ERROR_TIMEOUT);
    const auto taken = std::chrono::steady_clock::now() - start;
    CHECK(taken < std::chrono::milliseconds(100));
    game.wake();
    const auto after = readWindow(game.window());
    REQUIRE(after.has_value());
    CHECK(after->style == before->style);
    CHECK(after->bounds == before->bounds);
}

TEST_CASE("exclusive fullscreen: not for a window that is not in front") {
    const DummyGame game;
    CHECK_FALSE(gz::isExclusiveFullscreen(game.window()));
}

TEST_CASE("game window: a minimised game is restored for when it is opened again") {
    const PerMonitorDpi dpi;
    DummyGame::Options options;
    SUBCASE("normal") {}
    SUBCASE("maximised") { options.maximized = true; }
    const DummyGame game(options);
    const auto before = readWindow(game.window());
    REQUIRE(before.has_value());
    REQUIRE(fitWindow(game.window(), *before, kTarget, false) == 0);
    ShowWindow(game.window(), SW_SHOWMINNOACTIVE);
    REQUIRE(eventually([&] { return IsIconic(game.window()) != 0; }));

    CHECK(restoreWindow(game.window(), *before) == 0);
    CHECK(IsIconic(game.window()));
    CHECK((GetWindowLongPtrW(game.window(), GWL_STYLE) & kFrame) == kFrame);
    const auto after = readWindow(game.window());
    REQUIRE(after.has_value());
    if (options.maximized) {
        CHECK((after->placement.flags & WPF_RESTORETOMAXIMIZED) != 0);
        return;
    }
    ShowWindow(game.window(), SW_SHOWNOACTIVATE);
    REQUIRE(eventually([&] { return !IsIconic(game.window()); }));
    // Only the size, as Windows moves a window that would be off all screens.
    const RECT bounds = boundsOf(game.window());
    CHECK(bounds.right - bounds.left == before->bounds.right - before->bounds.left);
    CHECK(bounds.bottom - bounds.top == before->bounds.bottom - before->bounds.top);
}

TEST_CASE("resolution: a usual window has not changed it") {
    const DummyGame game;
    CHECK(gz::hasUsualResolution(game.window()));
}
