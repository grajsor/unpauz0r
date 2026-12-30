#include "core/battery.h"
#include "ui/battery.h"

#include "ui/launcher_view.h"
#include "ui/paint.h"

#include "hidden_desktop.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <functional>
#include <string>
#include <vector>

using namespace gz;
using namespace std::chrono_literals;

namespace {

using Kind = PadBattery::Kind;

std::array<BYTE, 54> report(BYTE state, BYTE percent) {
    return {0x43, state, percent, 0xE5, 0x0F, 0xDC, 0x0F, 0, 0, 0, 0, 0, 0, 0x9B, 0x5A, 0x01, 0xDB};
}

std::optional<PadBattery> xbox(BYTE type, BYTE level) { return readXboxBattery({type, level}); }

struct Painted {
    Painted(int width, int height, const std::function<void(HDC)>& paint) : size{width, height} {
        const HDC screen = GetDC(nullptr);
        const HDC dc = CreateCompatibleDC(screen);
        const HBITMAP bitmap = CreateCompatibleBitmap(screen, width, height);
        const HGDIOBJ old = SelectObject(dc, bitmap);
        fill(dc, {0, 0, width, height}, theme()[Color::Panel]);
        paint(dc);
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                pixels.push_back(GetPixel(dc, x, y));
            }
        }
        SelectObject(dc, old);
        DeleteObject(bitmap);
        DeleteDC(dc);
        ReleaseDC(nullptr, screen);
    }

    int count(COLORREF color, RECT in) const {
        int found = 0;
        for (int y = in.top; y < in.bottom; ++y) {
            for (int x = in.left; x < in.right; ++x) {
                found += pixels[static_cast<size_t>(y * size.cx + x)] == color ? 1 : 0;
            }
        }
        return found;
    }
    int count(COLORREF color) const { return count(color, {0, 0, size.cx, size.cy}); }
    std::pair<int, int> ink() const {
        int first = size.cx;
        int last = -1;
        for (int x = 0; x < size.cx; ++x) {
            if (count(theme()[Color::Panel], {x, 0, x + 1, size.cy}) != size.cy) {
                first = std::min(first, x);
                last = x;
            }
        }
        return {first, last};
    }

    SIZE size;
    std::vector<COLORREF> pixels;
};

Painted row(const std::vector<BatterySign>& signs, int width, bool toTheRight = false) {
    return Painted(width, 40, [&](HDC dc) {
        paintBatteries(dc, signs, {0, 0, width, 40}, FontRole::Small, 96, toTheRight);
    });
}

const std::vector<BatterySign> kBoth = {{L"Steam", L"90%", 0.9, false, false},
                                        {L"Xbox", L"full", 1.0, false, false}};

}  // namespace

TEST_CASE("battery: of the Steam Controller") {
    CHECK(readSteamBattery(report(1, 90)) == PadBattery{Kind::Steam, 90, false});
    CHECK(readSteamBattery(report(2, 62)) == PadBattery{Kind::Steam, 62, true});
    CHECK(readSteamBattery(report(3, 62)) == PadBattery{Kind::Steam, 62, true});
    CHECK(readSteamBattery(report(4, 100)) == PadBattery{Kind::Steam, 100, false});
    CHECK(readSteamBattery(report(1, 0)) == PadBattery{Kind::Steam, 0, false});
    CHECK_FALSE(readSteamBattery(report(0, 90)));
    CHECK_FALSE(readSteamBattery(report(9, 90)));
    CHECK_FALSE(readSteamBattery(report(1, 101)));
    std::array<BYTE, 54> other = report(1, 90);
    other[0] = 0x42;
    CHECK_FALSE(readSteamBattery(other));
    CHECK_FALSE(readSteamBattery(std::span(other).first(2)));
    CHECK_FALSE(readSteamBattery({}));
}

TEST_CASE("battery: of an Xbox controller") {
    CHECK(xbox(BATTERY_TYPE_ALKALINE, BATTERY_LEVEL_FULL) == PadBattery{Kind::Xbox, 3, false});
    CHECK(xbox(BATTERY_TYPE_NIMH, BATTERY_LEVEL_EMPTY) == PadBattery{Kind::Xbox, 0, false});
    CHECK_FALSE(xbox(BATTERY_TYPE_DISCONNECTED, BATTERY_LEVEL_EMPTY));
    CHECK_FALSE(xbox(BATTERY_TYPE_WIRED, BATTERY_LEVEL_FULL));
    CHECK_FALSE(xbox(BATTERY_TYPE_UNKNOWN, BATTERY_LEVEL_FULL));
    CHECK_FALSE(xbox(BATTERY_TYPE_ALKALINE, 4));
}

TEST_CASE("battery: of an Xbox controller, from Windows") {
    CHECK(readWindowsBattery(1000, 1000, false) == PadBattery{Kind::Xbox, 3, false});
    CHECK(readWindowsBattery(700, 1000, false) == PadBattery{Kind::Xbox, 2, false});
    CHECK(readWindowsBattery(400, 1000, true) == PadBattery{Kind::Xbox, 1, true});
    CHECK(readWindowsBattery(50, 1000, false) == PadBattery{Kind::Xbox, 0, false});
    CHECK_FALSE(readWindowsBattery(100, 1000, false));
    CHECK_FALSE(readWindowsBattery(0, 0, false));
    CHECK_FALSE(readWindowsBattery(-1, 1000, false));
}

TEST_CASE("battery: Windows knows an Xbox controller better than XInput") {
    const XINPUT_BATTERY_INFORMATION full{BATTERY_TYPE_ALKALINE, BATTERY_LEVEL_FULL};
    const XINPUT_BATTERY_INFORMATION nothing{BATTERY_TYPE_DISCONNECTED, BATTERY_LEVEL_EMPTY};
    const XINPUT_BATTERY_INFORMATION cable{BATTERY_TYPE_WIRED, BATTERY_LEVEL_FULL};
    const PadBattery high{Kind::Xbox, 3, false};
    const PadBattery low{Kind::Xbox, 1, false};
    using All = std::vector<PadBattery>;

    CHECK(xboxBatteries({}, {}).empty());
    CHECK(xboxBatteries({full}, {}) == All{high});
    CHECK(xboxBatteries({nothing}, {low}) == All{low});
    CHECK(xboxBatteries({full}, {low}) == All{low});
    CHECK(xboxBatteries({full}, {std::nullopt}) == All{high});
    CHECK(xboxBatteries({cable}, {}).empty());
    CHECK(xboxBatteries({nothing, cable}, {low}) == All{low});
    CHECK(xboxBatteries({nothing}, {std::nullopt}).empty());
    CHECK(xboxBatteries({full, nothing}, {low, high}) == All{low, high});
    CHECK(xboxBatteries({full, nothing}, {low}) == All{high});
    CHECK(xboxBatteries({full, nothing}, {std::nullopt, high}) == All{high});
    CHECK(xboxBatteries({nothing}, {low, high}).empty());
}

TEST_CASE("battery: Windows can be asked again and again") {
    WindowsBatteries windows;
    for (int i = 0; i < 3; ++i) {
        for (const auto& battery : windows.read()) {
            CHECK((!battery || battery->kind == Kind::Xbox));
        }
    }
}

TEST_CASE("battery: a Steam Controller that is turned off is forgotten") {
    SteamBattery battery;
    const auto start = SteamBattery::Clock::now();
    CHECK_FALSE(battery.next(start));
    CHECK_FALSE(battery.wait());
    battery.hear(report(1, 90), start);
    CHECK(battery.next(start + 9s) == PadBattery{Kind::Steam, 90, false});
    CHECK(battery.wait() == start + SteamBattery::kSilence);
    std::array<BYTE, 54> buttons{0x42};
    battery.hear(buttons, start + 9s);
    CHECK(battery.next(start + 18s) == PadBattery{Kind::Steam, 90, false});
    CHECK_FALSE(battery.next(start + 19s));
    CHECK_FALSE(battery.wait());
    battery.hear(buttons, start + 20s);
    CHECK_FALSE(battery.next(start + 20s));
    battery.hear(report(1, 89), start + 21s);
    battery.hear(report(0, 0), start + 22s);
    CHECK_FALSE(battery.next(start + 22s));
    battery.hear(report(1, 89), start + 23s);
    battery.hear(std::array<BYTE, 54>{0x79, 2}, start + 24s);
    CHECK(battery.next(start + 24s));
    battery.hear(std::array<BYTE, 54>{0x79, 1}, start + 25s);
    CHECK_FALSE(battery.next(start + 25s));
}

TEST_CASE("battery: in words") {
    const auto signs = batterySigns({{Kind::Steam, 90, false}, {Kind::Xbox, 3, false}});
    REQUIRE(signs.size() == 2);
    CHECK(signs == kBoth);
    CHECK(batteryText(signs) == L"battery: Steam 90%, Xbox full");

    const auto one = [](PadBattery battery) { return batterySigns({battery}).at(0); };
    CHECK_FALSE(one({Kind::Steam, 21, false}).isLow);
    CHECK(one({Kind::Steam, 20, false}).isLow);
    CHECK_FALSE(one({Kind::Steam, 5, true}).isLow);
    CHECK(batteryText({one({Kind::Steam, 62, true})}) == L"battery: Steam 62%, charging");
    CHECK(one({Kind::Xbox, 2, false}).level == L"medium");
    CHECK_FALSE(one({Kind::Xbox, 2, false}).isLow);
    CHECK(one({Kind::Xbox, 1, false}).level == L"low");
    CHECK(one({Kind::Xbox, 1, false}).isLow);
    CHECK(one({Kind::Xbox, 0, false}).level == L"empty");
    CHECK(one({Kind::Xbox, 0, false}).isLow);

    const auto many = batterySigns(
        {{Kind::Steam, 90, false}, {Kind::Xbox, 3, false}, {Kind::Xbox, 2, false}});
    REQUIRE(many.size() == 3);
    CHECK(many[0].name == L"Steam");
    CHECK(many[1].name == L"Xbox 1");
    CHECK(many[2].name == L"Xbox 2");
}

TEST_CASE("battery: says so if there is nothing to show") {
    const auto none = batterySigns({}, PadsOn::None);
    REQUIRE(none.size() == 1);
    CHECK(batteryText(none) == L"no controller(s) connected");
    CHECK(batteryText(batterySigns({}, PadsOn::Some)) == L"battery level unknown");
    CHECK(batterySigns({}, PadsOn::NotKnown).empty());
    CHECK(batteryText({}).empty());
    CHECK(batterySigns({{Kind::Steam, 90, false}}, PadsOn::Some).at(0).name == L"Steam");

    const Painted painted = row(none, 400);
    CHECK(painted.ink().second > 60);
    CHECK(painted.ink().second < batteriesWidth(none, FontRole::Small, 96));
    CHECK(painted.count(theme()[Color::Fg]) == 0);
    CHECK(row(none, 40).ink().second == -1);
}

TEST_CASE("battery: a Steam Controller is on before its level is known") {
    SteamBattery battery;
    const auto start = SteamBattery::Clock::now();
    CHECK_FALSE(battery.isOn());
    battery.hear(std::array<BYTE, 54>{0x42}, start);
    CHECK(battery.isOn());
    CHECK_FALSE(battery.next(start + 9s));
    CHECK(battery.wait() == start + SteamBattery::kSilence);
    battery.next(start + 10s);
    CHECK_FALSE(battery.isOn());
    CHECK_FALSE(battery.wait());
    battery.hear(report(1, 90), start + 11s);
    CHECK(battery.isOn());
    battery.hear(std::array<BYTE, 54>{0x79, 1}, start + 12s);
    CHECK_FALSE(battery.isOn());
}

TEST_CASE("battery: how it is painted") {
    const int wide = batteriesWidth(kBoth, FontRole::Small, 96);
    CHECK(wide > 100);
    CHECK(batteriesWidth({}, FontRole::Small, 96) == 0);
    const auto [left, end] = row(kBoth, 400).ink();
    CHECK(left < 4);
    CHECK(end < wide);
    CHECK(end > wide - 6);
    const auto [start, right] = row(kBoth, 400, true).ink();
    CHECK(right > 394);
    CHECK(start >= 400 - wide);

    const auto painted = [](PadBattery battery) { return row(batterySigns({battery}), 200); };
    const Painted full = painted({Kind::Steam, 100, false});
    const Painted half = painted({Kind::Steam, 50, false});
    const Painted low = painted({Kind::Steam, 15, false});
    const Painted charging = painted({Kind::Steam, 15, true});
    CHECK(full.count(theme()[Color::Fg]) > half.count(theme()[Color::Fg]) + 20);
    CHECK(full.count(theme()[Color::Warn]) == 0);
    CHECK(low.count(theme()[Color::Warn]) > 10);
    CHECK(charging.count(theme()[Color::Warn]) == 0);
    CHECK(charging.count(theme()[Color::Ok]) > 0);
}

TEST_CASE("battery: one that charges looks so in high contrast too") {
    const Palette before = theme().isDark() ? darkPalette() : lightPalette();
    theme().set(contrastPalette());
    const auto painted = [](bool isCharging) {
        return row(batterySigns({{Kind::Steam, 100, isCharging}}), 200);
    };
    const Painted charging = painted(true);
    const Painted full = painted(false);
    CHECK(full.count(theme()[Color::Fg]) > charging.count(theme()[Color::Fg]) + 20);
    CHECK(charging.pixels != row(batterySigns({{Kind::Steam, 100, false}}), 200).pixels);
    theme().set(before);
}

TEST_CASE("battery: with too little room") {
    const int wide = batteriesWidth(kBoth, FontRole::Small, 96);
    std::vector<BatterySign> bare = kBoth;
    for (BatterySign& sign : bare) {
        sign.level.clear();
    }
    const int narrow = batteriesWidth(bare, FontRole::Small, 96);
    REQUIRE(narrow < wide);
    CHECK(row(kBoth, wide).pixels != row(bare, wide).pixels);
    CHECK(row(kBoth, wide - 1).pixels == row(bare, wide - 1).pixels);
    CHECK(row(kBoth, narrow - 1).pixels == row({bare[0]}, narrow - 1).pixels);
    CHECK(row(kBoth, 10).ink().second == -1);
}

TEST_CASE("launcher view: shows the batteries in each look") {
    for (const LauncherLook look : {LauncherLook::List, LauncherLook::Strip, LauncherLook::Grid}) {
        CAPTURE(static_cast<int>(look));
        std::vector<Painted> shown;
        onHiddenDesktop([&] {
            LauncherView view;
            view.open({0, 0, 1920, 1080}, false, [] {});
            const auto add = [&](bool hasBattery, const wchar_t* message) {
                LauncherPicture picture{.look = look, .rows = {{.name = L"A"}}, .place = L"1 of 1",
                                        .message = message, .doing = L"start", .leaving = L"close"};
                if (hasBattery) {
                    picture.batteries = {{L"Steam", L"15%", 0.15, true, false}};
                }
                view.set(picture);
                shown.emplace_back(1920, 1080, [&](HDC dc) {
                    SendMessageW(view.window(), WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc),
                                 PRF_CLIENT);
                });
            };
            add(false, L"");
            add(true, L"");
            add(true, L"This did not work");
            view.close(nullptr);
        });
        REQUIRE(shown.size() == 3);
        const COLORREF warn = theme()[Color::Warn];
        CHECK(shown[0].count(warn) == 0);
        CHECK(shown[1].count(warn) > 50);
        CHECK(shown[2].count(warn) == (look == LauncherLook::List ? 0 : shown[1].count(warn)));
        CHECK(shown[1].pixels != shown[2].pixels);
    }
}
