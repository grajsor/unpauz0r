#pragma once

#include <doctest/doctest.h>
#include <windows.h>

#include <functional>
#include <string>
#include <thread>

// Runs `work` on a desktop of its own, so that its windows are never seen.
inline void onHiddenDesktop(const std::function<void()>& work) {
    static int counter = 0;
    const std::wstring name =
        L"gz-test-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(++counter);
    const HDESK desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    REQUIRE(desktop != nullptr);
    bool isThere = false;
    std::thread([&] {
        isThere = SetThreadDesktop(desktop) != 0;
        if (isThere) {
            work();
        }
    }).join();
    CloseDesktop(desktop);
    CHECK(isThere);
}
