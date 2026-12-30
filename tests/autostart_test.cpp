#include "app/autostart.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <string>

using namespace gz;

namespace {

const std::wstring kExe = L"C:\\Program Files\\Åäö\\unpauz0r.exe";

// A registry key of its own. The name is that of no scheduled task, and none is made here.
struct Setup {
    ~Setup() { RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str()); }
    std::wstring value() const {
        wchar_t text[1000]{};
        DWORD size = sizeof(text);
        return RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name.c_str(), RRF_RT_REG_SZ, nullptr,
                            text, &size) == ERROR_SUCCESS
                   ? text
                   : L"";
    }
    void setValue(const std::wstring& valueName, const std::wstring& text) const {
        RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), valueName.c_str(), REG_SZ, text.c_str(),
                        static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t)));
    }
    const std::wstring name = L"unpauz0r-test-" + std::to_wstring(GetCurrentProcessId());
    const std::wstring key = L"Software\\" + name;
    AutostartEntry entry{key, name, L"--tray"};
};

}  // namespace

TEST_CASE("autostart: the right kind for the settings") {
    CHECK(wantedAutostart({}) == Autostart::Off);
    CHECK(wantedAutostart({.runAsAdmin = true}) == Autostart::Off);
    CHECK(wantedAutostart({.startWithWindows = true}) == Autostart::RunKey);
    CHECK(wantedAutostart({.startWithWindows = true, .runAsAdmin = true}) == Autostart::Task);
}

TEST_CASE("autostart: without administrator rights the Run key stands in for the task") {
    const Settings both{.startWithWindows = true, .runAsAdmin = true};
    CHECK(possibleAutostart(both, true, Autostart::Off) == Autostart::Task);
    CHECK(possibleAutostart(both, false, Autostart::Off) == Autostart::RunKey);
    CHECK(possibleAutostart(both, false, Autostart::RunKey) == Autostart::RunKey);
    CHECK(possibleAutostart(both, false, Autostart::Task) == Autostart::Task);
    CHECK(possibleAutostart({.startWithWindows = true}, false, Autostart::Task) ==
          Autostart::RunKey);
    CHECK(possibleAutostart({}, false, Autostart::Task) == Autostart::Off);
}

TEST_CASE("autostart: Run key on and off") {
    Setup setup;
    CHECK(setup.entry.current(kExe) == Autostart::Off);
    CHECK(setup.entry.apply(Autostart::RunKey, kExe) == 0);
    CHECK(setup.value() == L"\"C:\\Program Files\\Åäö\\unpauz0r.exe\" --tray");
    CHECK(setup.entry.current(kExe) == Autostart::RunKey);
    CHECK(setup.entry.apply(Autostart::RunKey, kExe) == 0);
    CHECK(setup.entry.apply(Autostart::Off, kExe) == 0);
    CHECK(setup.value().empty());
    CHECK(setup.entry.current(kExe) == Autostart::Off);
    CHECK(setup.entry.apply(Autostart::Off, kExe) == 0);
}

TEST_CASE("autostart: repaired after the app has moved, others are left alone") {
    Setup setup;
    setup.setValue(setup.name, L"\"D:\\Old\\unpauz0r.exe\" --tray");
    setup.setValue(L"Other", L"other.exe");
    CHECK(setup.entry.current(kExe) == Autostart::Off);
    CHECK(setup.entry.apply(Autostart::RunKey, kExe) == 0);
    CHECK(setup.entry.current(kExe) == Autostart::RunKey);
    CHECK(setup.entry.apply(Autostart::Off, kExe) == 0);
    CHECK(RegGetValueW(HKEY_CURRENT_USER, setup.key.c_str(), L"Other", RRF_RT_REG_SZ, nullptr,
                       nullptr, nullptr) == ERROR_SUCCESS);
}

TEST_CASE("autostart: a command that is too long for Windows is not written") {
    Setup setup;
    CHECK(setup.entry.apply(Autostart::RunKey, L"C:\\" + std::wstring(260, L'a') + L".exe") ==
          ERROR_FILENAME_EXCED_RANGE);
    CHECK(setup.value().empty());
}

TEST_CASE("autostart: the task") {
    const std::wstring xml = taskXml(L"C:\\A & B\\unpauz0r.exe", L"--data-dir \"C:\\<x>\"", L"S-1-5-7");
    const auto has = [&](const wchar_t* part) { return xml.find(part) != std::wstring::npos; };
    CHECK(has(L"<Command>\"C:\\A &amp; B\\unpauz0r.exe\"</Command>"));
    CHECK(has(L"<Arguments>--data-dir \"C:\\&lt;x&gt;\"</Arguments>"));
    CHECK(has(L"<LogonTrigger><Enabled>true</Enabled><UserId>S-1-5-7</UserId></LogonTrigger>"));
    CHECK(has(L"<UserId>S-1-5-7</UserId><LogonType>InteractiveToken</LogonType>"
              L"<RunLevel>HighestAvailable</RunLevel>"));
    CHECK(has(L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit>"));
    CHECK(has(L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"));
    CHECK(has(L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"));
    CHECK(has(L"<Priority>5</Priority>"));  // Normal. A task is slower by default.
}
