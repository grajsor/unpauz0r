#include "ui/splitter.h"

#include "ui/controls.h"
#include "ui/paint.h"
#include "ui/theme.h"
#include "ui/window_object.h"

#include <windowsx.h>

#include <utility>

namespace gz {

Splitter::~Splitter() {
    if (window_ != nullptr) {
        DestroyWindow(window_);
    }
}

void Splitter::create(HWND parent, int id, std::function<void(int)> move, std::function<void()> done) {
    move_ = std::move(move);
    done_ = std::move(done);
    static const ATOM windowClass = [] {
        WNDCLASSW description{};
        description.lpfnWndProc = proc;
        description.hInstance = GetModuleHandleW(nullptr);
        description.hCursor = LoadCursorW(nullptr, IDC_SIZEWE);
        description.lpszClassName = L"gz-splitter";
        return RegisterClassW(&description);
    }();
    CreateWindowExW(0, MAKEINTATOM(windowClass), L"width of the list",
                    WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0, parent,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                    this);
}

LRESULT CALLBACK Splitter::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* const self = windowObject(window, message, lParam, &Splitter::window_);
    return self != nullptr ? self->handle(message, wParam, lParam)
                           : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Splitter::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    const auto inParent = [this](int x) {
        POINT at{x, 0};
        MapWindowPoints(window_, GetParent(window_), &at, 1);
        return static_cast<int>(at.x);
    };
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
        case WM_LBUTTONDOWN:
            pulled_ = GET_X_LPARAM(lParam);
            SetCapture(window_);
            InvalidateRect(window_, nullptr, FALSE);
            return 0;
        case WM_MOUSEMOVE:
            if (!hot_) {
                hot_ = true;
                watchPointer(window_);
                InvalidateRect(window_, nullptr, FALSE);
            }
            if (pulled_) {
                move_(inParent(GET_X_LPARAM(lParam)) - *pulled_);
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
            if (pulled_) {
                pulled_.reset();
                InvalidateRect(window_, nullptr, FALSE);
                done_();
            }
            return 0;
        case WM_GETDLGCODE:
            return DLGC_WANTARROWS;
        case WM_KEYDOWN:
            if (wParam == VK_LEFT || wParam == VK_RIGHT) {
                const int step = theme().px(20, GetDpiForWindow(window_));
                move_(inParent(0) + (wParam == VK_LEFT ? -step : step));
                moved_ = true;
                return 0;
            }
            break;
        case WM_KEYUP:
        case WM_KILLFOCUS:
            if (std::exchange(moved_, false)) {
                done_();
            }
            InvalidateRect(window_, nullptr, FALSE);
            return 0;
        case WM_SETFOCUS:
            InvalidateRect(window_, nullptr, FALSE);
            return 0;
    }
    if (message == changedMessage()) {
        InvalidateRect(window_, nullptr, FALSE);
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

void Splitter::paint(HDC target) const {
    const RECT area = boundsOf(window_);
    const Canvas canvas(target, area);
    const HDC dc = canvas.dc();
    const UINT dpi = GetDpiForWindow(window_);
    fill(dc, area, theme()[Color::Panel]);
    fill(dc, {area.right - 1, 0, area.right, area.bottom}, theme()[Color::Line]);
    const bool active = pulled_ || GetFocus() == window_;
    const int middle = area.bottom / 2;
    const int half = theme().px(18, dpi);
    const int left = theme().px(2, dpi);
    const COLORREF grip = theme()[active ? Color::Acc : hot_ ? Color::ThumbHover : Color::Thumb];
    roundBox(dc, {left, middle - half, left + theme().px(3, dpi), middle + half}, 1, grip, grip);
}

}  // namespace gz
