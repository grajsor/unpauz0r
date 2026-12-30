#include "core/game_window.h"

#include <dwmapi.h>
#include <shellapi.h>

namespace gz {
namespace {

// De här bitarna är provade med riktiga spel, inte tagna ur röven.
constexpr LONG_PTR kFrameStyle = WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX |
                                 WS_MAXIMIZEBOX;
constexpr LONG_PTR kFrameExStyle =
    WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE;
static_assert(kFrameStyle == 0x00CF0000 && kFrameExStyle == 0x00020301);

constexpr LONG kMinWidth = 320;
constexpr LONG kMinHeight = 240;

// Anropen här nere väntar på spelet, så det måste för fan svara.
DWORD checkResponds(HWND window) {
    if (!IsWindow(window)) {
        return ERROR_INVALID_WINDOW_HANDLE;
    }
    constexpr UINT kPatience = 50;
    DWORD_PTR ignored = 0;
    SetLastError(0);
    if (SendMessageTimeoutW(window, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, kPatience, &ignored) != 0) {
        return 0;
    }
    // Without a code when it is known to hang already.
    const DWORD error = GetLastError();
    return error == 0 ? ERROR_TIMEOUT : error;
}

DWORD setLong(HWND window, int index, LONG_PTR value) {
    if (GetWindowLongPtrW(window, index) == value) {
        return 0;
    }
    SetLastError(0);
    return SetWindowLongPtrW(window, index, value) == 0 ? GetLastError() : 0;
}

DWORD setPosition(HWND window, HWND after, const RECT& bounds, UINT flags) {
    return SetWindowPos(window, after, bounds.left, bounds.top, bounds.right - bounds.left,
                        bounds.bottom - bounds.top, SWP_NOACTIVATE | flags)
               ? 0
               : GetLastError();
}

bool isTopmost(LONG_PTR exStyle) {
    return (exStyle & WS_EX_TOPMOST) != 0;
}

// WS_EX_TOPMOST cannot be set as a style, only by the place in the order of windows.
struct Order {
    HWND after = nullptr;
    UINT flags = SWP_NOZORDER;
};
Order orderFor(HWND window, bool topmost) {
    if (isTopmost(GetWindowLongPtrW(window, GWL_EXSTYLE)) == topmost) {
        return {};
    }
    // Without SWP_NOOWNERZORDER, Windows at times reports success but does not make the window of
    // another process topmost. Seen while this process was not in front.
    return {topmost ? HWND_TOPMOST : HWND_NOTOPMOST, SWP_NOOWNERZORDER};
}

LONG_PTR withTopmostOf(LONG_PTR exStyle, HWND window) {
    return (exStyle & ~static_cast<LONG_PTR>(WS_EX_TOPMOST)) |
           (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST);
}

bool coversMonitor(HWND window) {
    MONITORINFO info{sizeof(info)};
    RECT bounds{};
    return GetWindowRect(window, &bounds) &&
           GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info) &&
           EqualRect(&bounds, &info.rcMonitor);
}

}  // namespace

HWND findGameWindow(DWORD pid) {
    struct Search {
        DWORD pid;
        HWND best = nullptr;
        LONGLONG area = 0;
    } search{pid};
    EnumWindows(
        [](HWND window, LPARAM parameter) -> BOOL {
            Search& found = *reinterpret_cast<Search*>(parameter);
            DWORD owner = 0;
            GetWindowThreadProcessId(window, &owner);
            RECT bounds{};
            if (owner != found.pid || !IsWindowVisible(window) ||
                GetWindow(window, GW_OWNER) != nullptr || !GetWindowRect(window, &bounds)) {
                return TRUE;
            }
            // Asks Windows, not the game, unlike GetWindowText for a window of this process.
            wchar_t title[2]{};
            if (InternalGetWindowText(window, title, 2) == 0) {
                return TRUE;
            }
            DWORD cloaked = 0;
            if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked,
                                                sizeof(cloaked))) &&
                cloaked != 0) {
                return TRUE;
            }
            const LONG width = bounds.right - bounds.left;
            const LONG height = bounds.bottom - bounds.top;
            const LONGLONG area = static_cast<LONGLONG>(width) * height;
            // Windows ger ett minimerat fönster en pytteliten jävla storlek.
            const bool large = (width >= kMinWidth && height >= kMinHeight) || IsIconic(window);
            if (large && (found.best == nullptr || area > found.area)) {
                found.best = window;
                found.area = area;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&search));
    return search.best;
}

std::optional<WindowState> readWindow(HWND window) {
    WindowState state;
    state.placement.length = sizeof(state.placement);
    if (!GetWindowRect(window, &state.bounds) || !GetWindowPlacement(window, &state.placement)) {
        return std::nullopt;
    }
    state.style = GetWindowLongPtrW(window, GWL_STYLE);
    state.exStyle = GetWindowLongPtrW(window, GWL_EXSTYLE);
    return state;
}

DWORD fitWindow(HWND window, const WindowState& original, const RECT& monitor, bool topmost) {
    if (const DWORD error = checkResponds(window); error != 0) {
        return error;
    }
    if (const DWORD error = setLong(window, GWL_STYLE, original.style & ~kFrameStyle);
        error != 0) {
        return error;
    }
    if (const DWORD error = setLong(window, GWL_EXSTYLE,
                                    withTopmostOf(original.exStyle & ~kFrameExStyle, window));
        error != 0) {
        return error;
    }
    const Order order = orderFor(window, topmost || isTopmost(original.exStyle));
    return setPosition(window, order.after, monitor, order.flags | SWP_FRAMECHANGED);
}

DWORD restoreWindow(HWND window, const WindowState& original) {
    if (const DWORD error = checkResponds(window); error != 0) {
        return error;
    }
    if (const DWORD error = setLong(window, GWL_STYLE, original.style); error != 0) {
        return error;
    }
    if (const DWORD error =
            setLong(window, GWL_EXSTYLE, withTopmostOf(original.exStyle, window));
        error != 0) {
        return error;
    }
    const Order order = orderFor(window, isTopmost(original.exStyle));
    if (IsIconic(window)) {
        // Its bounds are those of a minimised window now. Windows keeps the others for later.
        WINDOWPLACEMENT placement = original.placement;
        placement.flags = original.placement.showCmd == SW_SHOWMAXIMIZED ? WPF_RESTORETOMAXIMIZED : 0;
        placement.showCmd = SW_SHOWMINNOACTIVE;
        if (!SetWindowPlacement(window, &placement)) {
            return GetLastError();
        }
        return SetWindowPos(window, order.after, 0, 0, 0, 0,
                            order.flags | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE |
                                SWP_FRAMECHANGED)
                   ? 0
                   : GetLastError();
    }
    if (const DWORD error =
            setPosition(window, order.after, original.bounds, order.flags | SWP_FRAMECHANGED);
        error != 0) {
        return error;
    }
    // Igen, för en skärm med annan skalning kan sabba storleken på vägen dit.
    return setPosition(window, nullptr, original.bounds, SWP_NOZORDER);
}

bool isFitted(HWND window, const RECT& monitor) {
    RECT bounds{};
    return GetWindowRect(window, &bounds) && EqualRect(&bounds, &monitor) &&
           (GetWindowLongPtrW(window, GWL_STYLE) & kFrameStyle) == 0;
}

bool hasUsualResolution(HWND window) {
    MONITORINFOEXW monitor{};
    monitor.cbSize = sizeof(monitor);
    DEVMODEW now{};
    DEVMODEW usual{};
    now.dmSize = sizeof(now);
    usual.dmSize = sizeof(usual);
    return GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor) &&
           EnumDisplaySettingsW(monitor.szDevice, ENUM_CURRENT_SETTINGS, &now) &&
           EnumDisplaySettingsW(monitor.szDevice, ENUM_REGISTRY_SETTINGS, &usual) &&
           now.dmPelsWidth == usual.dmPelsWidth && now.dmPelsHeight == usual.dmPelsHeight;
}

bool isExclusiveFullscreen(HWND window) {
    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    return GetForegroundWindow() == window && coversMonitor(window) &&
           SUCCEEDED(SHQueryUserNotificationState(&state)) &&
           state == QUNS_RUNNING_D3D_FULL_SCREEN;
}

}  // namespace gz
