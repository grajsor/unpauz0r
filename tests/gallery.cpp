// Shows each control in each state, to be looked at: ui_gallery.exe [light|contrast] [left edge]
// The left edge can be on a monitor with another DPI. With "note" after that, only a Note.
#include "ui/controls.h"
#include "ui/note.h"
#include "ui/paint.h"
#include "ui/scroll_bar.h"

#include <windows.h>

#include <commctrl.h>
#include <objbase.h>

#include <string>

#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace {

using namespace gz;

HWND add(HWND window, const wchar_t* className, const wchar_t* text, DWORD style, RECT at) {
    const UINT dpi = GetDpiForWindow(window);
    const auto px = [dpi](int size) { return Theme::px(size, dpi); };
    return CreateWindowExW(0, className, text, WS_CHILD | WS_VISIBLE | WS_TABSTOP | style, px(at.left),
                           px(at.top), px(at.right), px(at.bottom), window, nullptr,
                           GetModuleHandleW(nullptr), nullptr);
}

ScrollBar bar;

void fillWindow(HWND window) {
    int y = 16;
    for (const ButtonKind kind : {ButtonKind::Normal, ButtonKind::Small}) {
        int x = 16;
        for (const wchar_t* const text : {L"Find Games…", L"Pressed", L"Fix", L"Disabled"}) {
            const HWND button = add(window, WC_BUTTONW, text, BS_PUSHBUTTON, {x, y, 120, 27});
            styleButton(button, kind, Color::Panel);
            SendMessageW(button, BM_SETSTATE, x == 144, 0);
            if (x == 272) {
                SendMessageW(button, BM_SETSTYLE, BS_DEFPUSHBUTTON, TRUE);
            }
            EnableWindow(button, x != 400);
            x += 128;
        }
        y += 36;
    }
    styleButton(add(window, WC_BUTTONW, L"≡", BS_PUSHBUTTON, {540, 16, 32, 26}), ButtonKind::Small,
                Color::Panel);
    for (int state = 0; state < 4; ++state) {
        const HWND check = add(window, WC_BUTTONW, L"keep the mouse on this screen", BS_AUTOCHECKBOX,
                               {16 + state % 2 * 290, y + state / 2 * 26, 280, 26});
        styleCheck(check, Color::Panel);
        SendMessageW(check, BM_SETCHECK, state % 2, 0);
        EnableWindow(check, state < 2);
    }
    y += 62;
    styleEdit(add(window, WC_EDITW, L"", ES_AUTOHSCROLL, {16, y, 200, 27}), L"filter", Color::Panel);
    styleEdit(add(window, WC_EDITW, L"Ctrl+Alt+L", ES_AUTOHSCROLL, {224, y, 200, 27}), L"",
              Color::Panel);
    const HWND combo =
        add(window, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
            {432, y, 140, 200});
    styleCombo(combo, Color::Panel);
    for (const wchar_t* const text : {L"LG TV", L"MSI G241", L"ASUS VN247"}) {
        SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
    }
    SendMessageW(combo, CB_SETCURSEL, 0, 0);
    y += 40;
    for (const Color color : {Color::Dim, Color::Fg, Color::Bright, Color::Acc, Color::Ok, Color::Warn,
                              Color::Bad}) {
        const HWND label = add(window, WC_STATICW, L"running · on LG TV · keeps going while you use other apps",
                               SS_NOPREFIX, {16, y, 480, 18});
        styleText(label, color == Color::Bright ? FontRole::Bold
                         : color == Color::Fg   ? FontRole::Body
                                                : FontRole::Small,
                  color, Color::Panel);
        y += 20;
    }
    bar.create(window, 1, Color::Panel, [](int) {});
    const UINT dpi = GetDpiForWindow(window);
    MoveWindow(bar.window(), Theme::px(575, dpi), Theme::px(60, dpi), Theme::px(11, dpi),
               Theme::px(300, dpi), TRUE);
    bar.set(900, 300, 200);
}

LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (const auto result = answerControl(message, wParam, lParam)) {
        return *result;
    }
    switch (message) {
        case WM_ERASEBKGND: {
            RECT area{};
            GetClientRect(window, &area);
            fill(reinterpret_cast<HDC>(wParam), area, theme()[Color::Panel]);
            return TRUE;
        }
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, wchar_t* arguments, int show) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const std::wstring all = arguments;
    const std::wstring wanted = all.substr(0, all.find(L' '));
    const size_t number = all.find_first_of(L"0123456789");
    theme().set(wanted == L"light"      ? lightPalette()
                : wanted == L"contrast" ? contrastPalette()
                                        : darkPalette());
    if (all.find(L"note") != std::wstring::npos) {
        const LONG left = number == std::wstring::npos ? 100 : std::stoi(all.substr(number));
        Note note;
        note.show(L"Balatro's sound is not on LG TV",
                  L"It only picks its output when it starts. Close it and start it again.",
                  {left, 0, left + 1920, 1080}, [] { PostQuitMessage(0); });
        MSG message;
        while (GetMessageW(&message, nullptr, 0, 0) > 0) {
            DispatchMessageW(&message);
        }
        return 0;
    }
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = proc;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = L"gz-gallery";
    RegisterClassW(&windowClass);
    const HWND window = CreateWindowExW(0, windowClass.lpszClassName, L"gallery", WS_OVERLAPPEDWINDOW,
                                        number == std::wstring::npos ? 100 : std::stoi(all.substr(number)),
                                        100, 100, 100, nullptr, nullptr,
                                        instance, nullptr);
    const UINT dpi = GetDpiForWindow(window);
    SetWindowPos(window, nullptr, 0, 0, Theme::px(616, dpi), Theme::px(420, dpi),
                 SWP_NOMOVE | SWP_NOZORDER);
    fillWindow(window);
    ShowWindow(window, show);
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(window, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    return 0;
}
