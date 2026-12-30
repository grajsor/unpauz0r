#include "core/scaling.h"

#include "dummy_window.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <string>

using gz::CompatFlags;
using gz::isScaledByWindows;
using gz::withHighDpiAware;
using gz::withoutHighDpiAware;

namespace {

class TestKey {
public:
    TestKey() : name_(L"Software\\unpauz0r-test-" + std::to_wstring(GetCurrentProcessId())) {}
    ~TestKey() { RegDeleteTreeW(HKEY_CURRENT_USER, name_.c_str()); }
    TestKey(const TestKey&) = delete;
    TestKey& operator=(const TestKey&) = delete;

    const std::wstring& name() const { return name_; }

    void set(const std::wstring& value, const std::wstring& text) {
        REQUIRE(RegSetKeyValueW(HKEY_CURRENT_USER, name_.c_str(), value.c_str(), REG_SZ,
                                text.c_str(),
                                static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t))) == 0);
    }

    std::wstring get(const std::wstring& value) const {
        wchar_t text[256]{};
        DWORD size = sizeof(text);
        return RegGetValueW(HKEY_CURRENT_USER, name_.c_str(), value.c_str(), RRF_RT_REG_SZ,
                            nullptr, text, &size) == 0
                   ? text
                   : L"(none)";
    }

private:
    std::wstring name_;
};

HMONITOR monitorOf(const OffScreen& place) {
    return MonitorFromRect(&place.bounds, MONITOR_DEFAULTTONEAREST);
}

const std::wstring kExe = L"D:\\Games\\Åäö\\game.exe";

}  // namespace

TEST_CASE("scaling flags: added") {
    CHECK(withHighDpiAware(L"") == L"~ HIGHDPIAWARE");
    CHECK(withHighDpiAware(L"~ RUNASADMIN") == L"~ RUNASADMIN HIGHDPIAWARE");
    CHECK(withHighDpiAware(L"RUNASADMIN") == L"RUNASADMIN HIGHDPIAWARE");
    CHECK(withHighDpiAware(L"~ HIGHDPIAWARE") == L"~ HIGHDPIAWARE");
    CHECK(withHighDpiAware(L"~ highdpiaware WIN7RTM") == L"~ highdpiaware WIN7RTM");
    CHECK(withHighDpiAware(L"~ DPIUNAWARE WIN7RTM") == L"~ WIN7RTM HIGHDPIAWARE");
    CHECK(withHighDpiAware(L"~ GDIDPISCALING DPIUNAWARE") == L"~ HIGHDPIAWARE");
}

TEST_CASE("scaling flags: taken away") {
    CHECK(withoutHighDpiAware(L"~ HIGHDPIAWARE") == L"");
    CHECK(withoutHighDpiAware(L"~ RUNASADMIN HIGHDPIAWARE") == L"~ RUNASADMIN");
    CHECK(withoutHighDpiAware(L"~ HIGHDPIAWARE RUNASADMIN") == L"~ RUNASADMIN");
    CHECK(withoutHighDpiAware(L"~ RUNASADMIN") == L"~ RUNASADMIN");
    CHECK(withoutHighDpiAware(L"") == L"");
}

TEST_CASE("compat flags: in the registry") {
    TestKey key;
    CompatFlags flags(key.name());
    CHECK_FALSE(flags.has(kExe));
    CHECK(flags.remove(kExe) == 0);

    CHECK(flags.add(kExe) == 0);
    CHECK(flags.has(kExe));
    CHECK(key.get(kExe) == L"~ HIGHDPIAWARE");
    CHECK_FALSE(flags.has(L"D:\\Games\\other.exe"));
    CHECK(flags.remove(kExe) == 0);
    CHECK_FALSE(flags.has(kExe));
    CHECK(key.get(kExe) == L"(none)");
}

TEST_CASE("compat flags: other flags stay") {
    TestKey key;
    CompatFlags flags(key.name());
    key.set(kExe, L"~ RUNASADMIN");
    CHECK(flags.add(kExe) == 0);
    CHECK(key.get(kExe) == L"~ RUNASADMIN HIGHDPIAWARE");
    CHECK(flags.remove(kExe) == 0);
    CHECK(key.get(kExe) == L"~ RUNASADMIN");
}

TEST_CASE("scaled by Windows: not known without the monitor or the game") {
    DummyGame::Options options;
    options.dpiUnaware = true;
    const DummyGame game(options);
    CHECK_FALSE(isScaledByWindows(game.window(), nullptr).has_value());
    CHECK_FALSE(isScaledByWindows(reinterpret_cast<HWND>(static_cast<ULONG_PTR>(0x10)),
                                  MonitorFromWindow(game.window(), MONITOR_DEFAULTTONEAREST))
                    .has_value());
}

TEST_CASE("scaled by Windows: only a game that does not handle the scaling itself") {
    const PerMonitorDpi dpi;
    const OffScreen low = offScreen(false, {900, 600});
    const OffScreen high = offScreen(true, {900, 600});
    if (low.dpi != 96 || high.dpi == 96) {
        MESSAGE("skipped, as it needs a monitor at 100% and one with scaling");
        return;
    }
    DummyGame::Options options;
    options.bounds = low.bounds;
    SUBCASE("DPI-aware") {
        const DummyGame game(options);
        CHECK(isScaledByWindows(game.window(), monitorOf(high)) == false);
        CHECK(isScaledByWindows(game.window(), monitorOf(low)) == false);
    }
    SUBCASE("not DPI-aware") {
        options.dpiUnaware = true;
        const DummyGame game(options);
        CHECK(isScaledByWindows(game.window(), monitorOf(high)) == true);
        CHECK(isScaledByWindows(game.window(), monitorOf(low)) == false);
    }
}
