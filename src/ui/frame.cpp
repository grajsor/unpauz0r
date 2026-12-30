#include "ui/frame.h"

#include "ui/paint.h"

#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <array>

namespace gz {
namespace {

constexpr int kButton = 46;  // The width of one, at 96 DPI.
constexpr std::array<LRESULT, 3> kButtons{HTMINBUTTON, HTMAXBUTTON, HTCLOSE};

bool isButton(LRESULT place) {
    return place == HTMINBUTTON || place == HTMAXBUTTON || place == HTCLOSE;
}

// The edge of a monitor with a taskbar that hides itself, or none. A window that covers all of that
// edge would not let it come back.
std::optional<UINT> hiddenTaskbar(const RECT& monitor) {
    for (const UINT edge : {ABE_BOTTOM, ABE_TOP, ABE_LEFT, ABE_RIGHT}) {
        APPBARDATA data{};
        data.cbSize = sizeof(data);
        data.uEdge = edge;
        data.rc = monitor;
        if (SHAppBarMessage(ABM_GETAUTOHIDEBAREX, &data) != 0) {
            return edge;
        }
    }
    return std::nullopt;
}

// Lines of one pixel, as the signs on the buttons of Windows.
void paintSign(HDC dc, LRESULT button, const RECT& area, bool maximized, COLORREF color, UINT dpi) {
    const int size = Theme::px(10, dpi);
    const int line = std::max(1, Theme::px(1, dpi));
    const int left = (area.left + area.right - size) / 2;
    const int top = (area.top + area.bottom - size) / 2;
    const RECT box{left, top, left + size, top + size};
    if (button == HTMINBUTTON) {
        const int middle = top + size / 2;
        fill(dc, {left, middle, left + size, middle + line}, color);
    } else if (button == HTCLOSE) {
        cross(dc, box, color, dpi);
    } else if (maximized) {
        const int step = Theme::px(2, dpi);
        fill(dc, {left + step, top, left + size, top + line}, color);
        fill(dc, {left + size - line, top, left + size, top + size - step}, color);
        outline(dc, {left, top + step, left + size - step, top + size}, color, line);
    } else {
        outline(dc, box, color, line);
    }
}

}  // namespace

int Frame::height() const {
    return Theme::px(40, dpi());
}

int Frame::buttonsLeft() const {
    RECT client{};
    GetClientRect(window_, &client);
    return client.right - static_cast<int>(kButtons.size()) * Theme::px(kButton, dpi());
}

SIZE Frame::border() const {
    const int padding = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi());
    return {GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi()) + padding,
            GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi()) + padding};
}

SIZE Frame::outerSize(SIZE client) const {
    const SIZE edge = border();
    return {client.cx + 2 * edge.cx, client.cy + edge.cy};
}

LRESULT Frame::clientArea(RECT& area) const {
    const SIZE edge = border();
    area.left += edge.cx;
    area.right -= edge.cx;
    area.bottom -= edge.cy;
    if (IsZoomed(window_)) {
        area.top += edge.cy;
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        GetMonitorInfoW(MonitorFromRect(&area, MONITOR_DEFAULTTONEAREST), &monitor);
        if (const auto taskbar = hiddenTaskbar(monitor.rcMonitor)) {
            constexpr int kRoom = 2;
            area.left += *taskbar == ABE_LEFT ? kRoom : 0;
            area.top += *taskbar == ABE_TOP ? kRoom : 0;
            area.right -= *taskbar == ABE_RIGHT ? kRoom : 0;
            area.bottom -= *taskbar == ABE_BOTTOM ? kRoom : 0;
        }
    }
    return 0;
}

LRESULT Frame::placeAt(POINT screen) const {
    const LRESULT usual =
        DefWindowProcW(window_, WM_NCHITTEST, 0, MAKELPARAM(screen.x, screen.y));
    if (usual != HTCLIENT) {
        return usual;
    }
    POINT at = screen;
    ScreenToClient(window_, &at);
    if (at.y < 0 || at.y >= height()) {
        return HTCLIENT;
    }
    RECT client{};
    GetClientRect(window_, &client);
    const int edge = Theme::px(6, dpi());
    if (at.y < edge && !IsZoomed(window_)) {
        return at.x < edge ? HTTOPLEFT : at.x >= client.right - edge ? HTTOPRIGHT : HTTOP;
    }
    if (at.x >= buttonsLeft()) {
        const int index = (at.x - buttonsLeft()) / Theme::px(kButton, dpi());
        return kButtons[static_cast<size_t>(std::min(index, static_cast<int>(kButtons.size()) - 1))];
    }
    return at.x < Theme::px(40, dpi()) ? HTSYSMENU : HTCAPTION;
}

void Frame::setHot(LRESULT place) {
    place = isButton(place) ? place : static_cast<LRESULT>(HTNOWHERE);
    if (place != hot_) {
        hot_ = place;
        repaint();
    }
}

void Frame::repaint() const {
    RECT area{};
    GetClientRect(window_, &area);
    area.bottom = height();
    InvalidateRect(window_, &area, FALSE);
}

std::optional<LRESULT> Frame::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_NCCALCSIZE:
            return clientArea(wParam != FALSE ? reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam)->rgrc[0]
                                              : *reinterpret_cast<RECT*>(lParam));
        case WM_NCHITTEST:
            return placeAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
        case WM_NCACTIVATE:
            repaint();
            // -1: without the title bar of Windows, which it would paint for a moment.
            return DefWindowProcW(window_, message, wParam, -1);
        case WM_NCMOUSEMOVE: {
            setHot(static_cast<LRESULT>(wParam));
            TRACKMOUSEEVENT track{};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE | TME_NONCLIENT;
            track.hwndTrack = window_;
            TrackMouseEvent(&track);
            return std::nullopt;
        }
        case WM_NCMOUSELEAVE:
        case WM_MOUSEMOVE:
            pressed_ = HTNOWHERE;
            setHot(HTNOWHERE);
            return std::nullopt;
        case WM_NCLBUTTONDOWN:
        case WM_NCLBUTTONDBLCLK:
            // Annars målar Windows dit sina egna jävla knappar.
            if (isButton(static_cast<LRESULT>(wParam))) {
                pressed_ = static_cast<LRESULT>(wParam);
                repaint();
                return 0;
            }
            return std::nullopt;
        case WM_NCLBUTTONUP:
            if (isButton(static_cast<LRESULT>(wParam)) || pressed_ != HTNOWHERE) {
                const LRESULT pressed = pressed_;
                pressed_ = HTNOWHERE;
                repaint();
                if (pressed == static_cast<LRESULT>(wParam)) {
                    const WPARAM command = pressed == HTCLOSE       ? SC_CLOSE
                                           : pressed == HTMINBUTTON ? SC_MINIMIZE
                                           : IsZoomed(window_)      ? SC_RESTORE
                                                                    : SC_MAXIMIZE;
                    SendMessageW(window_, WM_SYSCOMMAND, command, lParam);
                }
                return 0;
            }
            return std::nullopt;
    }
    return std::nullopt;
}

void Frame::paint(HDC target, HICON icon) const {
    RECT area{};
    GetClientRect(window_, &area);
    area.bottom = height();
    const Canvas canvas(target, area);
    const HDC dc = canvas.dc();
    const auto px = [this](int size) { return Theme::px(size, dpi()); };
    fill(dc, area, theme()[Color::Panel]);
    const int size = px(24);
    if (icon != nullptr) {
        DrawIconEx(dc, px(12), (area.bottom - size) / 2, icon, size, size, 0, nullptr, DI_NORMAL);
    }
    int x = buttonsLeft();
    for (const LRESULT button : kButtons) {
        const RECT at{x, 0, button == HTCLOSE ? area.right : x + px(kButton), area.bottom};
        x = at.right;
        const bool hot = hot_ == button;
        const bool close = button == HTCLOSE;
        if (hot) {
            const bool down = pressed_ == button;
            fill(dc, at, theme()[close ? (down ? Color::CloseDown : Color::CloseHover)
                                       : (down ? Color::BtnDown : Color::BtnBg)]);
        }
        const Color sign = hot ? (close ? Color::OnFill : Color::Bright) : Color::Dim;
        paintSign(dc, button, at, IsZoomed(window_) != FALSE, theme()[sign], dpi());
    }
    fill(dc, {0, area.bottom - 1, area.right, area.bottom}, theme()[Color::Line]);
}

}  // namespace gz
