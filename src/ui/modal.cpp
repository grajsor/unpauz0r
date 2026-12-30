#include "ui/modal.h"

#include "ui/controls.h"
#include "ui/paint.h"

#include <dwmapi.h>

#include <algorithm>
#include <utility>

namespace gz {
namespace {

constexpr int kBelowTitle = 40;

// How long what the user types is not for a window that has come by itself.
constexpr ULONGLONG kTyping = 800;

INT_PTR answerWith(HWND window, LRESULT result) {
    SetWindowLongPtrW(window, DWLP_MSGRESULT, result);
    return TRUE;
}

}  // namespace

thread_local Modal* Modal::newest_ = nullptr;

HWND Modal::add(const wchar_t* className, const std::wstring& text, DWORD style, int id) {
    return CreateWindowExW(0, className, text.c_str(), WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window_,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                           nullptr);
}

void Modal::place(int id, int x, int y, int width, int height) const {
    SetWindowPos(item(id), nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
}

void Modal::moveIntoPlace() {
    const UINT scale = GetDpiForWindow(owner_);
    const SIZE size = arrange(scale);
    RECT client{};
    GetClientRect(owner_, &client);
    POINT at{place_.left.value_or((client.right - size.cx) / 2), Theme::px(kBelowTitle, scale)};
    ClientToScreen(owner_, &at);
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(owner_, MONITOR_DEFAULTTONEAREST), &monitor);
    const RECT& area = monitor.rcWork;
    at.x = std::max(area.left, std::min(at.x, area.right - size.cx));
    at.y = std::max(area.top, std::min(at.y, area.bottom - size.cy));
    SetWindowPos(window_, place_.byItself ? HWND_TOPMOST : HWND_TOP, at.x, at.y, size.cx, size.cy,
                 SWP_NOACTIVATE);
}

INT_PTR CALLBACK Modal::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_INITDIALOG) {
        SetWindowLongPtrW(window, DWLP_USER, lParam);
        reinterpret_cast<Modal*>(lParam)->window_ = window;
        return FALSE;
    }
    auto* const modal = reinterpret_cast<Modal*>(GetWindowLongPtrW(window, DWLP_USER));
    return modal != nullptr && modal->window_ != nullptr ? modal->handle(message, wParam, lParam) : FALSE;
}

INT_PTR Modal::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    if (const auto result = answerControl(message, wParam, lParam)) {
        // For most of these a dialog returns the result itself.
        return message == WM_DRAWITEM || message == WM_MEASUREITEM ? answerWith(window_, *result)
                                                                   : static_cast<INT_PTR>(*result);
    }
    switch (message) {
        case WM_COMMAND:
            command(LOWORD(wParam), HIWORD(wParam));
            return TRUE;
        case WM_CLOSE:
            cancel();
            return TRUE;
        case WM_ERASEBKGND: {
            RECT area{};
            GetClientRect(window_, &area);
            fill(reinterpret_cast<HDC>(wParam), area, theme()[Color::Panel]);
            outline(reinterpret_cast<HDC>(wParam), area, theme()[Color::Line]);
            return answerWith(window_, TRUE);
        }
        case WM_NCCALCSIZE:
            return answerWith(window_, 0);  // No frame of Windows.
        case WM_NCHITTEST:
            return answerWith(window_, HTCAPTION);
        case WM_DPICHANGED: {
            const SIZE size = arrange(HIWORD(wParam));
            const RECT& wanted = *reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(window_, nullptr, wanted.left, wanted.top, size.cx, size.cy,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
            return answerWith(window_, 0);
        }
        case WM_SETFOCUS:
            // Windows would give it to the first button.
            return place_.byItself ? answerWith(window_, 0) : FALSE;
    }
    if (message >= WM_APP && message < 0xC000) {
        this->message(message, wParam, lParam);
        return TRUE;
    }
    return FALSE;
}

void Modal::run(HWND owner, const std::wstring& title, const Place& place) {
    owner_ = owner;
    place_ = place;
    isClosed_ = false;
    // A dialog without a template from the resources: it has the keyboard of dialogs, and a screen
    // reader calls it one.
    struct {
        DLGTEMPLATE dialog{};
        WORD menu = 0;
        WORD windowClass = 0;
        WORD title = 0;
    } empty;
    empty.dialog.style = WS_POPUP | WS_CLIPCHILDREN | DS_NOIDLEMSG;
    empty.dialog.dwExtendedStyle = WS_EX_CONTROLPARENT;
    window_ = CreateDialogIndirectParamW(GetModuleHandleW(nullptr), &empty.dialog, owner, proc,
                                         reinterpret_cast<LPARAM>(this));
    if (window_ == nullptr) {
        cancel();
        return;
    }
    SetDialogDpiChangeBehavior(window_, DDC_DISABLE_ALL, DDC_DISABLE_ALL);
    const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUNDSMALL;
    DwmSetWindowAttribute(window_, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    SetWindowTextW(window_, title.c_str());
    build();
    SendMessageW(window_, DM_SETDEFID, static_cast<WPARAM>(defaultButton()), 0);
    moveIntoPlace();

    outer_ = std::exchange(newest_, this);
    const bool wasEnabled = EnableWindow(owner, FALSE) == FALSE;
    if (IsWindowVisible(owner)) {
        ShowWindow(window_, SW_SHOW);
        if (place_.byItself) {
            SetForegroundWindow(window_);
            MessageBeep(MB_ICONASTERISK);
        }
    }
    // If it has come by itself, no button has the keys until the user goes to one.
    SetFocus(place_.byItself ? window_ : first());
    const ULONGLONG shown = GetTickCount64();
    MSG message;
    while (!isClosed_) {
        const BOOL got = GetMessageW(&message, nullptr, 0, 0);
        if (got <= 0) {
            PostQuitMessage(static_cast<int>(message.wParam));  // For the one who waits outside.
            cancel();
            break;
        }
        const bool isKey = message.message >= WM_KEYFIRST && message.message <= WM_KEYLAST;
        if (isKey && place_.byItself && GetTickCount64() - shown < kTyping) {
            continue;
        }
        // Enter would be the default button also without the focus on it.
        if (isKey && place_.byItself && message.hwnd == window_ && message.wParam == VK_RETURN) {
            continue;
        }
        if (!IsDialogMessageW(window_, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    newest_ = outer_;
    if (wasEnabled) {
        EnableWindow(owner, TRUE);  // Before this one goes, or Windows would activate another app.
    }
    DestroyWindow(std::exchange(window_, nullptr));
}

void modalsThemeChanged() {
    for (Modal* modal = Modal::newest_; modal != nullptr; modal = modal->outer_) {
        themeChanged(modal->window_);
    }
}

void closeModals(HWND owner) {
    for (Modal* modal = Modal::newest_; modal != nullptr; modal = modal->outer_) {
        if (modal->owner_ == owner) {
            PostMessageW(modal->window_, WM_CLOSE, 0, 0);
        }
    }
}

}  // namespace gz
