#include "ui/scroll_bar.h"

#include "ui/paint.h"
#include "ui/window_object.h"

#include <windowsx.h>

#include <algorithm>
#include <utility>

namespace gz {

ScrollBar::~ScrollBar() {
    if (window_ != nullptr) {
        DestroyWindow(window_);
    }
}

void ScrollBar::create(HWND parent, int id, Color surface, std::function<void(int)> scrollTo) {
    surface_ = surface;
    scrollTo_ = std::move(scrollTo);
    static const ATOM windowClass = [] {
        WNDCLASSW description{};
        description.lpfnWndProc = proc;
        description.hInstance = GetModuleHandleW(nullptr);
        description.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        description.lpszClassName = L"gz-scroll-bar";
        return RegisterClassW(&description);
    }();
    CreateWindowExW(0, MAKEINTATOM(windowClass), L"", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, parent,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                    this);
}

void ScrollBar::set(int range, int page, int position) {
    position = std::clamp(position, 0, std::max(0, range - page));
    if (range != range_ || page != page_ || position != position_) {
        range_ = range;
        page_ = page;
        position_ = position;
        InvalidateRect(window_, nullptr, FALSE);
    }
}

LRESULT CALLBACK ScrollBar::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* const self = windowObject(window, message, lParam, &ScrollBar::window_);
    return self != nullptr ? self->handle(message, wParam, lParam)
                           : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT ScrollBar::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    const int y = GET_Y_LPARAM(lParam);
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT area{};
            paint(BeginPaint(window_, &area));
            EndPaint(window_, &area);
            return 0;
        }
        case WM_PRINTCLIENT:
            paint(reinterpret_cast<HDC>(wParam));
            return 0;
        case WM_ERASEBKGND:
            return TRUE;
        case WM_LBUTTONDOWN: {
            if (!isNeeded()) {
                return 0;
            }
            const auto [top, height] = thumb();
            if (y < top || y >= top + height) {
                go(position_ + (y < top ? -page_ : page_));
                return 0;
            }
            pulled_ = y - top;
            SetCapture(window_);
            InvalidateRect(window_, nullptr, FALSE);
            return 0;
        }
        case WM_MOUSEMOVE:
            if (!hot_) {
                hot_ = true;
                watchPointer(window_);
                InvalidateRect(window_, nullptr, FALSE);
            }
            if (pulled_) {
                const int track = boundsOf(window_).bottom - thumb().second;
                go(track <= 0 ? 0 : MulDiv(std::clamp(y - *pulled_, 0, track), range_ - page_, track));
            }
            return 0;
        case WM_MOUSELEAVE:
            hot_ = false;
            InvalidateRect(window_, nullptr, FALSE);
            return 0;
        case WM_LBUTTONUP:
            if (pulled_) {
                ReleaseCapture();
            }
            return 0;
        case WM_CAPTURECHANGED:
            pulled_.reset();
            InvalidateRect(window_, nullptr, FALSE);
            return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

std::pair<int, int> ScrollBar::thumb() const {
    const int track = boundsOf(window_).bottom;
    if (!isNeeded() || track <= 0) {
        return {0, track};
    }
    const int least = std::min(track, theme().px(56, GetDpiForWindow(window_)));
    const int height = std::clamp(MulDiv(track, page_, range_), least, track);
    return {MulDiv(track - height, position_, range_ - page_), height};
}

void ScrollBar::go(int position) {
    position = std::clamp(position, 0, std::max(0, range_ - page_));
    if (position != position_) {
        position_ = position;
        InvalidateRect(window_, nullptr, FALSE);
        if (scrollTo_) {
            scrollTo_(position);
        }
    }
}

void ScrollBar::paint(HDC target) const {
    const RECT area = boundsOf(window_);
    const Canvas canvas(target, area);
    fill(canvas.dc(), area, theme()[surface_]);
    if (isNeeded()) {
        const UINT dpi = GetDpiForWindow(window_);
        const auto [top, height] = thumb();
        const int inset = theme().px(2, dpi);
        const COLORREF color = theme()[hot_ || pulled_ ? Color::ThumbHover : Color::Thumb];
        roundBox(canvas.dc(), {inset, top + inset, area.right - inset, top + height - inset},
                 theme().px(3, dpi), color, color);
    }
}

}  // namespace gz
