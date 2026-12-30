#include "ui/note.h"

#include "ui/controls.h"
#include "ui/paint.h"
#include "ui/window_object.h"

#include <commctrl.h>
#include <dwmapi.h>

#include <algorithm>
#include <utility>

namespace gz {
namespace {

// At 96 DPI.
constexpr int kWidth = 420;
constexpr int kMargin = 16;
constexpr int kGap = 16;
constexpr int kButtonHeight = 27;
constexpr int kLeastButton = 76;

constexpr int kHeading = 2;
constexpr int kText = 3;

// A game can be put above all others at any time, also by unpauz0r.
constexpr UINT_PTR kStayAbove = 1;
constexpr UINT kStayAbovePeriod = 1000;

// Not at once, as the button is still at work when it tells of a click.
constexpr UINT kClicked = WM_APP;

HWND add(HWND window, const wchar_t* className, const std::wstring& text, DWORD style, int id) {
    return CreateWindowExW(0, className, text.c_str(), WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                           GetModuleHandleW(nullptr), nullptr);
}

}  // namespace

void Note::show(const std::wstring& heading, const std::wstring& text, const RECT& area,
                std::function<void()> clicked, bool hasButton) {
    close();
    static const ATOM windowClass = [] {
        WNDCLASSW description{};
        description.lpfnWndProc = proc;
        description.hInstance = GetModuleHandleW(nullptr);
        description.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        description.lpszClassName = L"gz-note";
        return RegisterClassW(&description);
    }();
    heading_ = heading;
    text_ = text;
    area_ = area;
    hasButton_ = hasButton;
    clicked_ = std::move(clicked);
    // Created where it will be, so that it has the DPI of that screen. Without an owner, as the main
    // window is often hidden.
    CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, MAKEINTATOM(windowClass),
                    heading.c_str(), WS_POPUP | WS_CLIPCHILDREN, area.left, area.top, 1, 1, nullptr,
                    nullptr, GetModuleHandleW(nullptr), this);
    if (window_ == nullptr) {
        return;
    }
    const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUNDSMALL;
    DwmSetWindowAttribute(window_, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    styleText(add(window_, WC_STATICW, heading_, SS_NOPREFIX | SS_EDITCONTROL, kHeading), FontRole::Bold,
              hasButton_ ? Color::Warn : Color::Bright, Color::Panel);
    styleText(add(window_, WC_STATICW, text_, SS_NOPREFIX | SS_EDITCONTROL, kText), FontRole::Body,
              Color::Fg, Color::Panel);
    if (hasButton_) {
        styleButton(add(window_, WC_BUTTONW, L"OK", BS_PUSHBUTTON, kButton), ButtonKind::Normal,
                    Color::Panel);
    }
    arrange(GetDpiForWindow(window_));
    ShowWindow(window_, SW_SHOWNOACTIVATE);
    SetTimer(window_, kStayAbove, kStayAbovePeriod, nullptr);
    NotifyWinEvent(EVENT_SYSTEM_ALERT, window_, OBJID_WINDOW, CHILDID_SELF);
}

void Note::close() {
    if (window_ != nullptr) {
        DestroyWindow(std::exchange(window_, nullptr));
    }
    clicked_ = {};
}

void Note::refresh() {
    if (window_ != nullptr) {
        themeChanged(window_);
    }
}

void Note::arrange(UINT dpi) {
    const auto px = [dpi](int size) { return Theme::px(size, dpi); };
    const auto place = [&](int id, int x, int y, int width, int height) {
        SetWindowPos(GetDlgItem(window_, id), nullptr, x, y, width, height,
                     SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    };
    const int margin = px(kMargin);
    const int width = std::min<int>(px(kWidth), area_.right - area_.left - 2 * px(kGap));
    const int inside = width - 2 * margin;
    int y = px(12);
    const int heading = textHeight(heading_, theme().font(FontRole::Bold, dpi), inside);
    place(kHeading, margin, y, inside, heading);
    y += heading + px(6);
    const HFONT font = theme().font(FontRole::Body, dpi);
    const int text = textHeight(text_, font, inside);
    place(kText, margin, y, inside, text);
    y += text + px(12);
    if (!hasButton_) {
        y -= px(kButtonHeight + 12);
    }
    const int button = std::max(px(kLeastButton), static_cast<int>(textSize(L"OK", font).cx) + px(26));
    place(kButton, width - margin - button, y, button, px(kButtonHeight));
    const int height = y + px(kButtonHeight + 14);
    SetWindowPos(window_, HWND_TOPMOST, area_.right - px(kGap) - width, area_.bottom - px(kGap) - height,
                 width, height, SWP_NOACTIVATE);
}

LRESULT CALLBACK Note::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* const self = windowObject(window, message, lParam, &Note::window_);
    return self != nullptr && self->window_ == window ? self->handle(message, wParam, lParam)
                                                      : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT Note::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    if (const auto result = answerControl(message, wParam, lParam)) {
        return *result;
    }
    switch (message) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_COMMAND:
            if (LOWORD(wParam) == kButton && HIWORD(wParam) == BN_CLICKED) {
                PostMessageW(window_, kClicked, 0, 0);
            }
            return 0;
        case kClicked: {
            const std::function<void()> clicked = std::move(clicked_);
            close();
            if (clicked) {
                clicked();
            }
            return 0;
        }
        case WM_TIMER:
            SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            return 0;
        case WM_DPICHANGED:
            arrange(HIWORD(wParam));
            return 0;
        case WM_ERASEBKGND: {
            RECT area{};
            GetClientRect(window_, &area);
            fill(reinterpret_cast<HDC>(wParam), area, theme()[Color::Panel]);
            outline(reinterpret_cast<HDC>(wParam), area, theme()[hasButton_ ? Color::Warn : Color::Line]);
            return TRUE;
        }
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

}  // namespace gz
