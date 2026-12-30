#pragma once

#include <windows.h>

#include <optional>

namespace gz {

// How a window was before unpauz0r changed it.
struct WindowState {
    LONG_PTR style = 0;
    LONG_PTR exStyle = 0;
    WINDOWPLACEMENT placement{};
    RECT bounds{};
};

// The largest visible, titled window of at least 320 x 240 that no other window owns. Null if the
// process has none, such as while it shows only a small splash screen.
HWND findGameWindow(DWORD pid);

// Empty if the window is gone.
std::optional<WindowState> readWindow(HWND window);

// Takes the frame away and fills the monitor. Can be repeated, also with another `topmost`. Returns
// 0 or a Windows error, ERROR_TIMEOUT if the game does not respond. Then nothing was changed.
DWORD fitWindow(HWND window, const WindowState& original, const RECT& monitor, bool topmost);

// Returns 0 or a Windows error, as above.
DWORD restoreWindow(HWND window, const WindowState& original);

bool isFitted(HWND window, const RECT& monitor);

// Whether the monitor of the window has the resolution that the user has set, or a game has changed
// it for itself.
bool hasUsualResolution(HWND window);

// Whether the game has taken over its screen, so that its window must not be touched. As far as
// Windows can tell, and only while the game is in front.
bool isExclusiveFullscreen(HWND window);

}  // namespace gz
