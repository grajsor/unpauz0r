#pragma once

#include <doctest/doctest.h>
#include <windows.h>

#include <string>
#include <vector>

// A window of another process, as a game would have. It stays off all screens and never takes the
// focus, so that tests do not get in the user's way.
class DummyGame {
public:
    struct Options {
        std::wstring exe;             // This test program if empty, else a copy of it.
        RECT bounds{-20000, -20000, -19200, -19400};
        bool dpiUnaware = false;
        bool maximized = false;
        bool splash = false;          // Has a second, smaller window that was created first.
        bool titled = true;
        bool insistsOnFrame = false;  // Puts its frame back whenever it is taken away.
        bool insistsOnPlace = false;  // Cannot be moved or resized.
    };

    DummyGame();
    explicit DummyGame(const Options& options);
    ~DummyGame();
    DummyGame(const DummyGame&) = delete;
    DummyGame& operator=(const DummyGame&) = delete;

    HWND window() const;
    HWND splash() const;
    DWORD pid() const { return info_.dwProcessId; }

    void hang();        // Handles no more messages until wake().
    void moveAndHang();  // At once, so that nothing can come between.
    void wake();
    void recreate();    // Closes the window and makes a new one like the first.
    void closeWindow();
    void lockMouse(const RECT& area);
    // Whether its window is in front, active and focused, as Windows tells the game.
    bool believesInFront();

    // The activation messages the window has got since the last call, with wParam.
    struct Message {
        UINT id = 0;
        WPARAM wParam = 0;
        bool operator==(const Message&) const = default;
    };
    std::vector<Message> takeMessages();

    struct Shared;

private:
    void command(UINT message, WPARAM wParam = 0);

    HANDLE mapping_ = nullptr;
    Shared* shared_ = nullptr;
    PROCESS_INFORMATION info_{};
};

// Waits until `condition` holds, for 5 seconds at most, and returns whether it does.
template <typename Condition>
bool eventually(Condition condition) {
    const ULONGLONG end = GetTickCount64() + 5000;
    while (!condition()) {
        if (GetTickCount64() > end) {
            return false;
        }
        Sleep(5);
    }
    return true;
}

// A place off all screens for which Windows uses the monitor with the lowest or highest scaling.
struct OffScreen {
    RECT bounds{};
    UINT dpi = 96;
};
OffScreen offScreen(bool highestDpi, SIZE size);

// Real pixels in all window functions, as in the app, which has a manifest for it.
class PerMonitorDpi {
public:
    PerMonitorDpi()
        : old_(SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {}
    ~PerMonitorDpi() { SetThreadDpiAwarenessContext(old_); }
    PerMonitorDpi(const PerMonitorDpi&) = delete;
    PerMonitorDpi& operator=(const PerMonitorDpi&) = delete;

private:
    DPI_AWARENESS_CONTEXT old_;
};
