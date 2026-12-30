#pragma once

#include "ui/theme.h"

#include <windows.h>

#include <optional>

namespace gz {

// The title bar, 40 px high, painted by the app as part of the client area: an icon and the three
// buttons. What is between them are controls of the window. Windows still does all the rest:
// moving, resizing, snapping, the system menu, the shadow.
class Frame {
public:
    // Make it in WM_NCCREATE of a window with WS_CAPTION.
    explicit Frame(HWND window) : window_(window) {}

    // Call it first for each message. If there is a result, the message is done with.
    std::optional<LRESULT> handle(UINT message, WPARAM wParam, LPARAM lParam);

    void paint(HDC dc, HICON icon) const;

    int height() const;
    // Where the buttons begin, so that other controls can be left of them.
    int buttonsLeft() const;
    // Of a window with a client area of that size.
    SIZE outerSize(SIZE client) const;

private:
    UINT dpi() const { return GetDpiForWindow(window_); }
    SIZE border() const;
    LRESULT clientArea(RECT& area) const;
    LRESULT placeAt(POINT screen) const;
    void setHot(LRESULT place);
    void repaint() const;

    HWND window_;
    LRESULT hot_ = HTNOWHERE;
    LRESULT pressed_ = HTNOWHERE;
};

}  // namespace gz
