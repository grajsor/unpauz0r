#include "ui/view.h"

#include "ui/paint.h"
#include "ui/window_object.h"

#include <commctrl.h>

#include <utility>

namespace gz {

bool View::create(HWND parent, int id) {
    static const ATOM windowClass = [] {
        WNDCLASSW description{};
        description.lpfnWndProc = proc;
        description.hInstance = GetModuleHandleW(nullptr);
        description.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        description.lpszClassName = L"gz-view";
        return RegisterClassW(&description);
    }();
    // With WS_EX_CONTROLPARENT, Tab leads into it.
    CreateWindowExW(WS_EX_CONTROLPARENT, MAKEINTATOM(windowClass), L"", WS_CHILD | WS_CLIPCHILDREN, 0,
                    0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                    GetModuleHandleW(nullptr), this);
    if (window_ == nullptr) {
        return false;
    }
    build();
    return true;
}

void View::show(bool visible) {
    if (visible) {
        layout();
        shown();
    }
    ShowWindow(window_, visible ? SW_SHOWNA : SW_HIDE);
}

HWND View::add(const wchar_t* className, const wchar_t* text, DWORD style, int id) {
    return CreateWindowExW(0, className, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window_,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                           GetModuleHandleW(nullptr), nullptr);
}

void View::place(HWND control, const RECT& area) const {
    if (mover_ != nullptr) {
        mover_->move(control, area);
    } else {
        Mover(1).move(control, area);
    }
}

void View::layout() {
    RECT client{};
    GetClientRect(window_, &client);
    if (client.right > 0 && client.bottom > 0) {
        {
            constexpr int kUsual = 40;
            Mover mover(kUsual);
            Mover* const before = std::exchange(mover_, &mover);
            arrange({client.right, client.bottom});
            mover_ = before;
        }
        RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
}

LRESULT CALLBACK View::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* const self = windowObject(window, message, lParam, &View::window_);
    return self != nullptr ? self->handle(message, wParam, lParam)
                           : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT View::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    if (const auto result = answerControl(message, wParam, lParam)) {
        return *result;
    }
    const auto paintAll = [this](HDC target) {
        RECT client{};
        GetClientRect(window_, &client);
        const Canvas canvas(target, client);
        fill(canvas.dc(), client, theme()[Color::Bg]);
        paint(canvas.dc());
    };
    switch (message) {
        case WM_COMMAND:
            command(LOWORD(wParam), HIWORD(wParam));
            return 0;
        case WM_SIZE:
            layout();
            return 0;
        case WM_DPICHANGED_AFTERPARENT:
            layout();
            refreshTips();
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT area{};
            paintAll(BeginPaint(window_, &area));
            EndPaint(window_, &area);
            return 0;
        }
        case WM_PRINTCLIENT:
            paintAll(reinterpret_cast<HDC>(wParam));
            return 0;
        case WM_ERASEBKGND:
            return TRUE;
    }
    this->message(message, wParam, lParam);
    return DefWindowProcW(window_, message, wParam, lParam);
}

}  // namespace gz
