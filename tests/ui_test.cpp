#include "ui/card.h"
#include "ui/launcher_view.h"
#include "ui/note.h"
#include "ui/controls.h"
#include "ui/view.h"
#include "ui/frame.h"
#include "ui/game_list.h"
#include "ui/paint.h"
#include "ui/picture.h"
#include "ui/table.h"
#include "ui/theme.h"

#include "hidden_desktop.h"
#include "temp_dir.h"
#include "ui/scroll_bar.h"
#include "ui/splitter.h"

#include <doctest/doctest.h>

#include <windows.h>

#include <commctrl.h>
#include <objbase.h>
#include <oleacc.h>
#include <uxtheme.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <cstdint>
#include <functional>
#include <cstdlib>
#include <string>
#include <thread>
#include <vector>

// The app has the same in its manifest.
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

using namespace gz;

namespace {

// Hidden, so that tests do not get in the user's way. Passes on what controls ask of their parent.
class Parent {
public:
    Parent() {
        const DPI_AWARENESS_CONTEXT before =
            SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        WNDCLASSW windowClass{};
        windowClass.lpfnWndProc = proc;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.lpszClassName = L"gz-ui-test";
        RegisterClassW(&windowClass);
        window = CreateWindowExW(WS_EX_TOOLWINDOW, windowClass.lpszClassName, L"", WS_POPUP, -9000,
                                 -9000, 600, 400, nullptr, nullptr, windowClass.hInstance, this);
        SetThreadDpiAwarenessContext(before);
        REQUIRE(window != nullptr);
        dpi = GetDpiForWindow(window);
    }
    ~Parent() {
        DestroyWindow(window);
        theme().set(darkPalette());
    }

    HWND add(const wchar_t* className, const wchar_t* text, DWORD style, SIZE size, int id = 7) {
        return CreateWindowExW(0, className, text, WS_CHILD | WS_VISIBLE | style, 0, 0, size.cx,
                               size.cy, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                               GetModuleHandleW(nullptr), nullptr);
    }

    HWND window = nullptr;
    UINT dpi = 96;
    std::vector<WPARAM> commands;

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == WM_NCCREATE) {
            SetWindowLongPtrW(window, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(
                                  reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams));
        }
        auto* const self = reinterpret_cast<Parent*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (message == WM_COMMAND && self != nullptr) {
            self->commands.push_back(wParam);
        }
        if (const auto result = answerControl(message, wParam, lParam)) {
            return *result;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }
};

class Picture {
public:
    explicit Picture(HWND control) {
        RECT area{};
        GetWindowRect(control, &area);
        size = {area.right - area.left, area.bottom - area.top};
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(info.bmiHeader);
        info.bmiHeader.biWidth = size.cx;
        info.bmiHeader.biHeight = -size.cy;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void* bits = nullptr;
        const HDC dc = CreateCompatibleDC(nullptr);
        const HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        const HGDIOBJ old = SelectObject(dc, bitmap);
        SendMessageW(control, WM_PRINT, reinterpret_cast<WPARAM>(dc),
                     PRF_CLIENT | PRF_NONCLIENT | PRF_ERASEBKGND);
        GdiFlush();
        const auto* const first = static_cast<const DWORD*>(bits);
        pixels.assign(first, first + size.cx * size.cy);
        SelectObject(dc, old);
        DeleteObject(bitmap);
        DeleteDC(dc);
    }

    COLORREF at(int x, int y) const {
        const DWORD pixel = pixels[static_cast<size_t>(y * size.cx + x)];
        return RGB(pixel >> 16 & 0xFF, pixel >> 8 & 0xFF, pixel & 0xFF);
    }
    bool has(COLORREF color) const {
        for (int y = 0; y < size.cy; ++y) {
            for (int x = 0; x < size.cx; ++x) {
                if (at(x, y) == color) {
                    return true;
                }
            }
        }
        return false;
    }
    // Text is smoothed, so that few of its pixels have just its colour.
    bool hasText(COLORREF color) const {
        const auto isNear = [](int a, int b) { return a - b < 40 && b - a < 40; };
        for (int y = 0; y < size.cy; ++y) {
            for (int x = 0; x < size.cx; ++x) {
                const COLORREF pixel = at(x, y);
                if (isNear(GetRValue(pixel), GetRValue(color)) &&
                    isNear(GetGValue(pixel), GetGValue(color)) &&
                    isNear(GetBValue(pixel), GetBValue(color))) {
                    return true;
                }
            }
        }
        return false;
    }
    // From the first to the last column that has this color.
    int width(COLORREF color) const {
        int first = size.cx;
        int last = -1;
        for (int y = 0; y < size.cy; ++y) {
            for (int x = 0; x < size.cx; ++x) {
                if (at(x, y) == color) {
                    first = x < first ? x : first;
                    last = x > last ? x : last;
                }
            }
        }
        return last < 0 ? 0 : last - first + 1;
    }

    SIZE size{};
    std::vector<DWORD> pixels;
};

struct Accessible {
    explicit Accessible(HWND control) {
        IAccessible* object = nullptr;
        REQUIRE(SUCCEEDED(AccessibleObjectFromWindow(control, static_cast<DWORD>(OBJID_CLIENT),
                                                     IID_IAccessible,
                                                     reinterpret_cast<void**>(&object))));
        VARIANT self{};
        self.vt = VT_I4;
        self.lVal = CHILDID_SELF;
        VARIANT value{};
        if (SUCCEEDED(object->get_accRole(self, &value)) && value.vt == VT_I4) {
            role = value.lVal;
        }
        if (SUCCEEDED(object->get_accState(self, &value)) && value.vt == VT_I4) {
            state = value.lVal;
        }
        BSTR text = nullptr;
        if (SUCCEEDED(object->get_accName(self, &text)) && text != nullptr) {
            name = text;
            SysFreeString(text);
        }
        object->Release();
    }
    LONG role = 0;
    LONG state = 0;
    std::wstring name;
};

struct Com {
    Com() { CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); }
    ~Com() { CoUninitialize(); }
};

}  // namespace

TEST_CASE("controls: painted ones stay what they are") {
    const Com com;
    Parent parent;
    const HWND check = parent.add(WC_BUTTONW, L"keep the game running", BS_AUTOCHECKBOX, {300, 26});
    styleCheck(check, Color::Panel);
    SendMessageW(check, BM_SETCHECK, BST_CHECKED, 0);
    CHECK(SendMessageW(check, BM_GETCHECK, 0, 0) == BST_CHECKED);
    Accessible heard(check);
    CHECK(heard.role == ROLE_SYSTEM_CHECKBUTTON);
    CHECK((heard.state & STATE_SYSTEM_CHECKED) != 0);
    CHECK(heard.name == L"keep the game running");

    SendMessageW(check, BM_CLICK, 0, 0);
    CHECK(SendMessageW(check, BM_GETCHECK, 0, 0) == BST_UNCHECKED);
    REQUIRE(parent.commands.size() == 1);
    CHECK(parent.commands[0] == MAKEWPARAM(7, BN_CLICKED));

    const HWND button = parent.add(WC_BUTTONW, L"≡", BS_PUSHBUTTON, {32, 26});
    styleButton(button, ButtonKind::Small, Color::Panel);
    setName(button, L"menu");
    CHECK(Accessible(button).role == ROLE_SYSTEM_PUSHBUTTON);
    CHECK(Accessible(button).name == L"menu");
}

TEST_CASE("controls: a button has the colours of the theme") {
    Parent parent;
    const HWND button = parent.add(WC_BUTTONW, L"Mute", BS_PUSHBUTTON, {96, 27});
    styleButton(button, ButtonKind::Normal, Color::Panel);
    for (const Palette& palette : {darkPalette(), lightPalette()}) {
        theme().set(palette);
        themeChanged(parent.window);
        const Picture picture(button);
        CHECK(picture.at(0, 0) == theme()[Color::Panel]);
        CHECK(picture.at(48, 0) == theme()[Color::BtnLine]);
        CHECK(picture.at(6, 13) == theme()[Color::BtnBg]);
    }
}

TEST_CASE("controls: a button that is pressed, disabled or the default") {
    Parent parent;
    const HWND button = parent.add(WC_BUTTONW, L"Fix", BS_PUSHBUTTON, {96, 27});
    styleButton(button, ButtonKind::Normal, Color::Bg);
    SendMessageW(button, BM_SETSTATE, TRUE, 0);
    CHECK(Picture(button).at(6, 13) == theme()[Color::BtnDown]);
    SendMessageW(button, BM_SETSTATE, FALSE, 0);
    EnableWindow(button, FALSE);
    const Picture disabled(button);
    const COLORREF half = blend(theme()[Color::Bg], theme()[Color::BtnBg], 0.45);
    CHECK(std::abs(GetRValue(disabled.at(6, 13)) - GetRValue(half)) <= 1);
    CHECK(std::abs(GetBValue(disabled.at(6, 13)) - GetBValue(half)) <= 1);
    CHECK_FALSE(disabled.hasText(theme()[Color::Bright]));
    EnableWindow(button, TRUE);
    SendMessageW(button, BM_SETSTYLE, BS_DEFPUSHBUTTON, TRUE);
    CHECK(Picture(button).at(48, 0) == theme()[Color::Acc]);
}

TEST_CASE("controls: disabled ones are only dimmer, also without visual styles") {
    Parent parent;
    for (const DWORD style : {BS_PUSHBUTTON, BS_CHECKBOX}) {
        const HWND button = parent.add(WC_BUTTONW, L"HHHHHHHH", style, {160, 27});
        SetWindowTheme(button, L"", L"");
        if (style == BS_PUSHBUTTON) {
            styleButton(button, ButtonKind::Normal, Color::Panel);
        } else {
            styleCheck(button, Color::Panel);
        }
        EnableWindow(button, FALSE);
        // Neither Windows nor a program such as MacType, which smooths text, may add light to it.
        const Picture picture(button);
        int brightest = 0;
        for (int y = 0; y < picture.size.cy; ++y) {
            for (int x = 30; x < picture.size.cx; ++x) {
                brightest = std::max<int>(brightest, GetRValue(picture.at(x, y)));
            }
        }
        const Color ink = style == BS_PUSHBUTTON ? Color::Bright : Color::Fg;
        CHECK(brightest <= GetRValue(blend(theme()[Color::Panel], theme()[ink], 0.45)) + 12);
    }
}

TEST_CASE("controls: a check box follows its state and the DPI") {
    Parent parent;
    const HWND check = parent.add(WC_BUTTONW, L"", BS_CHECKBOX, {300, 40});
    styleCheck(check, Color::Panel);
    CHECK_FALSE(Picture(check).has(theme()[Color::Acc]));
    CHECK(Picture(check).has(theme()[Color::Input]));
    SendMessageW(check, BM_SETCHECK, BST_CHECKED, 0);
    const Picture checked(check);
    CHECK(checked.width(theme()[Color::Acc]) == theme().px(14, parent.dpi));
    CHECK_FALSE(checked.has(theme()[Color::Input]));
    CHECK(theme().px(14, 96) == 14);
    CHECK(theme().px(14, 144) == 21);
    EnableWindow(check, FALSE);
    CHECK_FALSE(Picture(check).has(theme()[Color::Acc]));
}

TEST_CASE("controls: a radio button is round, and follows its state and the DPI") {
    Parent parent;
    const HWND radio = parent.add(WC_BUTTONW, L"", BS_AUTORADIOBUTTON, {300, 40});
    styleRadio(radio, Color::Panel);
    const int left = theme().px(3, parent.dpi);
    const int size = theme().px(14, parent.dpi);
    const int top = (40 - size) / 2;
    const Picture off(radio);
    CHECK(off.at(left, top) == theme()[Color::Panel]);  // The corner of its box is not painted.
    CHECK(off.at(left + size / 2, top + size / 2) == theme()[Color::Input]);
    CHECK_FALSE(off.has(theme()[Color::Acc]));
    SendMessageW(radio, BM_SETCHECK, BST_CHECKED, 0);
    const Picture on(radio);
    CHECK(on.at(left, top) == theme()[Color::Panel]);
    CHECK(on.at(left + size / 2, top + size / 2) == theme()[Color::Panel]);
    CHECK(on.has(theme()[Color::Acc]));
    EnableWindow(radio, FALSE);
    CHECK_FALSE(Picture(radio).has(theme()[Color::Acc]));
}

TEST_CASE("controls: the arrow keys choose a radio button, the focus alone does not") {
    Parent parent;
    HWND radios[3]{};
    for (HWND& radio : radios) {
        radio = parent.add(WC_BUTTONW, L"", BS_AUTORADIOBUTTON | WS_TABSTOP, {100, 20});
        styleRadio(radio, Color::Panel);
    }
    SetWindowLongPtrW(radios[0], GWL_STYLE, GetWindowLongPtrW(radios[0], GWL_STYLE) | WS_GROUP);
    SendMessageW(radios[1], BM_SETCHECK, BST_CHECKED, 0);
    const auto chosen = [&] {
        int which = -1;
        for (int i = 0; i < 3; ++i) {
            if (SendMessageW(radios[i], BM_GETCHECK, 0, 0) == BST_CHECKED) {
                which = which == -1 ? i : 99;
            }
        }
        return which;
    };
    SetFocus(radios[0]);
    CHECK(chosen() == 1);
    SetFocus(radios[1]);
    MSG down{radios[1], WM_KEYDOWN, VK_DOWN, 0, 0, {}};
    CHECK(dialogKey(parent.window, down));
    CHECK(GetFocus() == radios[2]);
    CHECK(chosen() == 2);
}

TEST_CASE("controls: Tab gets to a group whose chosen radio button is disabled") {
    Parent parent;
    HWND radios[3]{};
    for (HWND& radio : radios) {
        radio = parent.add(WC_BUTTONW, L"", BS_AUTORADIOBUTTON, {100, 20});
        styleRadio(radio, Color::Panel);
    }
    const auto stops = [&] {
        std::vector<int> found;
        for (int i = 0; i < 3; ++i) {
            if ((GetWindowLongPtrW(radios[i], GWL_STYLE) & WS_TABSTOP) != 0) {
                found.push_back(i);
            }
        }
        return found;
    };
    SendMessageW(radios[0], BM_SETCHECK, BST_CHECKED, 0);
    EnableWindow(radios[0], FALSE);
    keepReachable(radios);
    CHECK(stops() == std::vector<int>{1});
    EnableWindow(radios[0], TRUE);
    keepReachable(radios);
    CHECK(stops() == std::vector<int>{0});
    SendMessageW(radios[0], BM_SETCHECK, BST_UNCHECKED, 0);
    SendMessageW(radios[2], BM_SETCHECK, BST_CHECKED, 0);
    keepReachable(radios);
    CHECK(stops() == std::vector<int>{2});
}

TEST_CASE("controls: a tile warns in its second line") {
    Parent parent;
    const HWND tile = parent.add(WC_BUTTONW, L"", BS_PUSHBUTTON, {200, 60});
    styleTile(tile, Color::Panel);
    setTile(tile, L"", L"HHHHHH", false, true);
    CHECK_FALSE(Picture(tile).hasText(theme()[Color::Warn]));
    setTile(tile, L"", L"HHHHHH", false, true, true);
    CHECK(Picture(tile).hasText(theme()[Color::Warn]));
    // In high contrast a chosen one has a color of its own, on which only one other can be read.
    theme().set(contrastPalette());
    setTile(tile, L"", L"HHHHHH", true, true, true);
    CHECK_FALSE(Picture(tile).hasText(theme()[Color::Warn]));
}

TEST_CASE("controls: a field has its frame, its hint and its text") {
    const Com com;
    Parent parent;
    const HWND field = parent.add(WC_EDITW, L"", ES_AUTOHSCROLL, {200, 27});
    styleEdit(field, L"filter", Color::Panel);
    const Picture empty(field);
    CHECK(empty.at(0, 0) == theme()[Color::Panel]);
    CHECK(empty.at(100, 0) == theme()[Color::FieldLine]);
    CHECK(empty.at(150, 13) == theme()[Color::Input]);
    CHECK(empty.hasText(theme()[Color::Dim]));
    CHECK(Accessible(field).name == L"filter");
    SetWindowTextW(field, L"HHH");
    const Picture filled(field);
    CHECK(filled.hasText(theme()[Color::Fg]));
    // The hint is wider than the text, and nothing of it is left.
    const int beside = theme().px(8, parent.dpi) + textSize(L"HHHH", theme().font(FontRole::Body, parent.dpi)).cx;
    int wrong = 0;
    for (int y = 4; y < 23; ++y) {
        wrong += filled.at(beside, y) != theme()[Color::Input];
    }
    CHECK(wrong == 0);
    wchar_t text[9]{};
    GetWindowTextW(field, text, 9);
    CHECK(std::wstring(text) == L"HHH");
}

TEST_CASE("controls: a drop-down shows its choice") {
    Parent parent;
    const HWND combo =
        parent.add(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
                   {200, 200});
    styleCombo(combo, Color::Bg);
    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"HHHHH"));
    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L""));
    SendMessageW(combo, CB_SETCURSEL, 0, 0);
    const Picture picture(combo);
    CHECK(picture.size.cy == theme().px(27, parent.dpi));
    CHECK(picture.at(100, 0) == theme()[Color::FieldLine]);
    CHECK(picture.at(120, 13) == theme()[Color::Input]);
    CHECK(picture.hasText(theme()[Color::Fg]));
    SendMessageW(combo, CB_SETCURSEL, 1, 0);
    CHECK_FALSE(Picture(combo).hasText(theme()[Color::Fg]));
}

TEST_CASE("controls: a drop-down without a choice shows its hint") {
    Parent parent;
    const HWND combo = parent.add(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
                                  {200, 200});
    styleCombo(combo, Color::Bg);
    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"HHHHH"));
    const Picture none(combo);
    setComboHint(combo, L"HHHHHHHHHHHHHHHHHH");
    const auto dimAt = [](const Picture& picture) {
        int count = 0;
        for (int x = 8; x < 150; ++x) {
            count += picture.at(x, 13) != theme()[Color::Input];
        }
        return count;
    };
    CHECK(dimAt(none) == 0);
    CHECK(dimAt(Picture(combo)) > 10);
    CHECK_FALSE(Picture(combo).hasText(theme()[Color::Fg]));
    SendMessageW(combo, CB_SETCURSEL, 0, 0);
    CHECK(Picture(combo).hasText(theme()[Color::Fg]));
}

TEST_CASE("controls: a line in the list of a drop-down") {
    Parent parent;
    const HWND combo = parent.add(WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
                                  {200, 200});
    styleCombo(combo, Color::Bg);
    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L""));
    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L""));
    setComboLine(combo, 1);
    const auto lineIn = [&](UINT row) {
        const HDC dc = CreateCompatibleDC(nullptr);
        const HDC screen = GetDC(nullptr);
        const HBITMAP bitmap = CreateCompatibleBitmap(screen, 100, 26);
        ReleaseDC(nullptr, screen);
        const HGDIOBJ old = SelectObject(dc, bitmap);
        DRAWITEMSTRUCT item{.CtlType = ODT_COMBOBOX, .itemID = row, .hwndItem = combo, .hDC = dc,
                            .rcItem = {0, 0, 100, 26}};
        answerControl(WM_DRAWITEM, 0, reinterpret_cast<LPARAM>(&item));
        const COLORREF top = GetPixel(dc, 50, 0);
        SelectObject(dc, old);
        DeleteObject(bitmap);
        DeleteDC(dc);
        return top == theme()[Color::Line];
    };
    CHECK_FALSE(lineIn(0));
    CHECK(lineIn(1));
    setComboLine(combo, -1);
    CHECK_FALSE(lineIn(1));
}

TEST_CASE("controls: text in the colour it is given") {
    Parent parent;
    const HWND label = parent.add(WC_STATICW, L"HHH", SS_LEFT | SS_NOPREFIX, {200, 20});
    styleText(label, FontRole::Small, Color::Dim, Color::Panel);
    CHECK(Picture(label).at(199, 19) == theme()[Color::Panel]);
    CHECK(Picture(label).hasText(theme()[Color::Dim]));
    setTextColor(label, Color::Warn);
    CHECK(Picture(label).hasText(theme()[Color::Warn]));
    CHECK_FALSE(Picture(label).hasText(theme()[Color::Dim]));
}

TEST_CASE("controls: a scroll bar") {
    Parent parent;
    ScrollBar bar;
    int to = -1;
    bar.create(parent.window, 9, Color::Bg, [&to](int position) { to = position; });
    REQUIRE(bar.window() != nullptr);
    MoveWindow(bar.window(), 0, 0, 11, 200, FALSE);
    bar.set(100, 100, 0);
    CHECK_FALSE(bar.isNeeded());
    bar.set(400, 100, 0);
    CHECK(bar.isNeeded());
    const Picture top(bar.window());
    CHECK(top.at(5, 20) == theme()[Color::Thumb]);
    CHECK(top.at(5, 190) == theme()[Color::Bg]);
    bar.set(400, 100, 300);
    CHECK(Picture(bar.window()).at(5, 190) == theme()[Color::Thumb]);
    // Beside the thumb: one page up. It never goes past the ends.
    SendMessageW(bar.window(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 5));
    SendMessageW(bar.window(), WM_LBUTTONUP, 0, MAKELPARAM(5, 5));
    CHECK(to == 200);
    // Pulled from the top to the end.
    bar.set(400, 100, 0);
    SendMessageW(bar.window(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 10));
    SendMessageW(bar.window(), WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(5, 900));
    SendMessageW(bar.window(), WM_LBUTTONUP, 0, MAKELPARAM(5, 900));
    CHECK(to == 300);
}

TEST_CASE("theme: a font of fixed width that is there") {
    const HDC dc = CreateCompatibleDC(nullptr);
    const HGDIOBJ old = SelectObject(dc, theme().font(FontRole::Body, 96));
    wchar_t face[LF_FACESIZE]{};
    GetTextFaceW(dc, LF_FACESIZE, face);
    const std::wstring name = face;
    CHECK((name == L"Cascadia Mono" || name == L"Consolas" || name == L"Courier New"));
    SIZE narrow{};
    SIZE wide{};
    GetTextExtentPoint32W(dc, L"iiii", 4, &narrow);
    GetTextExtentPoint32W(dc, L"WWWW", 4, &wide);
    CHECK(narrow.cx == wide.cx);
    CHECK(theme().font(FontRole::Body, 96) == theme().font(FontRole::Body, 96));
    CHECK(theme().font(FontRole::Body, 96) != theme().font(FontRole::Body, 144));
    SelectObject(dc, old);
    DeleteDC(dc);
}

namespace {

// Hidden, and never shown, also not the one that is maximized.
class Framed {
public:
    explicit Framed(DWORD style, RECT at = {-9000, -9000, -8000, -8340}) {
        const DPI_AWARENESS_CONTEXT before =
            SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        WNDCLASSW windowClass{};
        windowClass.lpfnWndProc = proc;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.lpszClassName = L"gz-frame-test";
        RegisterClassW(&windowClass);
        window = CreateWindowExW(WS_EX_TOOLWINDOW, windowClass.lpszClassName, L"unpauz0r", style,
                                 at.left, at.top, at.right - at.left, at.bottom - at.top, nullptr,
                                 nullptr, windowClass.hInstance, this);
        SetThreadDpiAwarenessContext(before);
        REQUIRE(window != nullptr);
        dpi = GetDpiForWindow(window);
        SetWindowPos(window, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    ~Framed() { DestroyWindow(window); }

    LRESULT hit(int x, int y) const {
        POINT at{Theme::px(x, dpi), Theme::px(y, dpi)};
        RECT client{};
        GetClientRect(window, &client);
        at.x = x < 0 ? client.right + at.x : at.x;
        MapWindowPoints(window, nullptr, &at, 1);
        return SendMessageW(window, WM_NCHITTEST, 0, MAKELPARAM(at.x, at.y));
    }

    HWND window = nullptr;
    UINT dpi = 96;
    std::optional<Frame> frame;
    std::vector<WPARAM> commands;

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == WM_NCCREATE) {
            auto* const self = static_cast<Framed*>(
                reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->frame.emplace(window);
        }
        auto* const self = reinterpret_cast<Framed*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (self != nullptr) {
            if (message == WM_SYSCOMMAND) {
                self->commands.push_back(wParam);
                return 0;
            }
            if (const auto result = self->frame->handle(message, wParam, lParam)) {
                return *result;
            }
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }
};

}  // namespace

TEST_CASE("frame: what each place of the title bar does") {
    const Framed framed(WS_OVERLAPPEDWINDOW);
    CHECK(framed.hit(400, 20) == HTCAPTION);
    CHECK(framed.hit(20, 20) == HTSYSMENU);
    CHECK(framed.hit(-20, 20) == HTCLOSE);
    CHECK(framed.hit(-66, 20) == HTMAXBUTTON);  // Windows shows its choices for snapping there.
    CHECK(framed.hit(-112, 20) == HTMINBUTTON);
    CHECK(framed.hit(400, 2) == HTTOP);
    CHECK(framed.hit(2, 2) == HTTOPLEFT);
    CHECK(framed.hit(400, 41) == HTCLIENT);
    RECT client{};
    RECT window{};
    GetClientRect(framed.window, &client);
    GetWindowRect(framed.window, &window);
    POINT top{};
    ClientToScreen(framed.window, &top);
    CHECK(top.y == window.top);
    CHECK(framed.frame->outerSize({client.right, client.bottom}).cx == window.right - window.left);
    CHECK(framed.frame->outerSize({client.right, client.bottom}).cy == window.bottom - window.top);
}

TEST_CASE("frame: the buttons") {
    Framed framed(WS_OVERLAPPEDWINDOW);
    for (const auto& [place, command] :
         {std::pair<WPARAM, WPARAM>{HTMINBUTTON, SC_MINIMIZE}, {HTMAXBUTTON, SC_MAXIMIZE},
          {HTCLOSE, SC_CLOSE}}) {
        framed.commands.clear();
        SendMessageW(framed.window, WM_NCLBUTTONDOWN, place, 0);
        CHECK(framed.commands.empty());
        SendMessageW(framed.window, WM_NCLBUTTONUP, place, 0);
        CHECK(framed.commands == std::vector<WPARAM>{command});
    }
    // Let go elsewhere, nothing happens.
    framed.commands.clear();
    SendMessageW(framed.window, WM_NCLBUTTONDOWN, HTCLOSE, 0);
    SendMessageW(framed.window, WM_NCLBUTTONUP, HTMINBUTTON, 0);
    CHECK(framed.commands.empty());
}

TEST_CASE("frame: maximized, nothing is cut off") {
    // Not visible, so that it does not cover the user's screen.
    const Framed framed(WS_OVERLAPPEDWINDOW | WS_MAXIMIZE);
    REQUIRE(IsZoomed(framed.window));
    MONITORINFO monitor{};
    monitor.cbSize = sizeof(monitor);
    GetMonitorInfoW(MonitorFromWindow(framed.window, MONITOR_DEFAULTTONEAREST), &monitor);
    const int border = framed.frame->outerSize({0, 0}).cx / 2;
    // As Windows asks when it maximizes a window: its borders are off the screen.
    NCCALCSIZE_PARAMS size{};
    size.rgrc[0] = monitor.rcWork;
    InflateRect(&size.rgrc[0], border, border);
    SendMessageW(framed.window, WM_NCCALCSIZE, TRUE, reinterpret_cast<LPARAM>(&size));
    CHECK(size.rgrc[0].left == monitor.rcWork.left);
    CHECK(size.rgrc[0].top == monitor.rcWork.top);
    CHECK(size.rgrc[0].right == monitor.rcWork.right);
    CHECK(size.rgrc[0].bottom == monitor.rcWork.bottom);
    CHECK(framed.hit(400, 2) == HTCAPTION);  // Pulled from the very top, it comes off.
}

TEST_CASE("frame: how it is painted") {
    const Framed framed(WS_OVERLAPPEDWINDOW);
    const HDC screen = GetDC(nullptr);
    const HDC dc = CreateCompatibleDC(screen);
    const HBITMAP bitmap = CreateCompatibleBitmap(screen, 2000, 100);
    const HGDIOBJ old = SelectObject(dc, bitmap);
    framed.frame->paint(dc, nullptr);
    CHECK(GetPixel(dc, Theme::px(400, framed.dpi), Theme::px(20, framed.dpi)) ==
          theme()[Color::Panel]);
    CHECK(GetPixel(dc, Theme::px(400, framed.dpi), Theme::px(40, framed.dpi) - 1) ==
          theme()[Color::Line]);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
}

namespace {

struct Listed {
    Listed() {
        list.create(parent.window, 8, 9, [this](int group) { folds.push_back(group); });
        list.move({8, 0, 261, 280});
        std::vector<std::wstring> names;
        for (int i = 0; i < 60; ++i) {
            names.push_back(L"Game " + std::to_wstring(i));
        }
        rows = rowsFor(names);
        list.set(rows);
        UpdateWindow(parent.window);
    }

    static std::vector<GameListRow> rowsFor(const std::vector<std::wstring>& names) {
        std::vector<GameListRow> rows{{.isGroup = true, .group = 1, .count = names.size(), .text = L"saved"}};
        for (const std::wstring& name : names) {
            rows.push_back({.group = 1, .text = name, .word = {L"LG TV", Tone::Dim}, .key = L"C:\\" + name});
        }
        return rows;
    }

    LRESULT ask(UINT message, WPARAM wParam = 0, LPARAM lParam = 0) const {
        return SendMessageW(list.window(), message, wParam, lParam);
    }
    void press(WPARAM key) const {
        ask(WM_KEYDOWN, key);
        ask(WM_KEYUP, key);
    }

    Parent parent;
    GameList list;
    std::vector<GameListRow> rows;
    std::vector<int> folds;
};

}  // namespace

TEST_CASE("game list: stays put while scans come") {
    const Com com;
    Listed listed;
    listed.list.select(L"C:\\Game 40");
    listed.ask(LB_SETTOPINDEX, 37);
    CHECK(listed.list.selected() == L"C:\\Game 40");
    CHECK(listed.parent.commands.empty());  // Only the user's choice is told.

    // Another word: nothing moves.
    listed.rows[41].word = {L"question", Tone::Warn};
    listed.list.set(listed.rows);
    CHECK(listed.list.selected() == L"C:\\Game 40");
    CHECK(listed.ask(LB_GETTOPINDEX) == 37);

    // A game more above it: the same one at the same place.
    listed.rows.insert(listed.rows.begin() + 1, GameListRow{.group = 1, .text = L"Alpha", .key = L"C:\\a"});
    listed.list.set(listed.rows);
    CHECK(listed.list.selected() == L"C:\\Game 40");
    CHECK(listed.ask(LB_GETTOPINDEX) == 38);
    CHECK(listed.ask(LB_GETCURSEL) == 42);

    listed.rows.erase(listed.rows.begin() + 42);
    listed.list.set(listed.rows);
    CHECK(listed.list.selected().empty());
    CHECK(listed.ask(LB_GETTOPINDEX) == 38);
    CHECK(listed.parent.commands.empty());
}

TEST_CASE("game list: at the top a game that starts is not hidden above") {
    const Com com;
    Listed listed;
    listed.list.select(L"C:\\Game 1");
    listed.rows.insert(listed.rows.begin(), {GameListRow{.isGroup = true, .group = 0, .count = 1, .text = L"running"},
                                             GameListRow{.text = L"Alpha", .key = L"C:\\a"}});
    listed.list.set(listed.rows);
    CHECK(listed.ask(LB_GETTOPINDEX) == 0);
    CHECK(listed.list.selected() == L"C:\\Game 1");
    // Unless what is selected would no longer be seen.
    listed.ask(LB_SETTOPINDEX, 0);
    listed.list.select(L"C:\\Game 6");
    for (int i = 0; i < 9; ++i) {
        listed.rows.insert(listed.rows.begin() + 1, GameListRow{.text = L"New", .key = std::to_wstring(i)});
    }
    listed.list.set(listed.rows);
    CHECK(listed.ask(LB_GETTOPINDEX) > 0);
}

TEST_CASE("game list: paints nothing if nothing has changed") {
    const Com com;
    Listed listed;
    ValidateRect(listed.list.window(), nullptr);
    listed.list.set(listed.rows);
    CHECK_FALSE(GetUpdateRect(listed.list.window(), nullptr, FALSE));
}

TEST_CASE("game list: with the keyboard") {
    const Com com;
    Listed listed;
    listed.list.select(L"C:\\Game 58");
    listed.press(VK_DOWN);
    CHECK(listed.list.selected() == L"C:\\Game 59");
    CHECK(listed.parent.commands == std::vector<WPARAM>{MAKEWPARAM(8, LBN_SELCHANGE)});
    listed.press(VK_DOWN);
    CHECK(listed.list.selected() == L"C:\\Game 59");
    listed.press(VK_LEFT);
    CHECK(listed.ask(LB_GETCURSEL) == 0);
    CHECK(listed.list.selected().empty());
    CHECK(listed.folds.empty());
    listed.press(VK_RIGHT);
    CHECK(listed.folds.empty());
    listed.press(VK_LEFT);
    CHECK(listed.folds == std::vector<int>{1});
    listed.list.set({{.isGroup = true, .group = 1, .folded = true, .count = 60, .text = L"saved"}});
    CHECK(listed.ask(LB_GETCURSEL) == 0);
    listed.press(VK_RIGHT);
    CHECK(listed.folds == std::vector<int>{1, 1});
}

TEST_CASE("game list: with the mouse") {
    const Com com;
    Listed listed;
    listed.ask(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(30, 10));
    CHECK(listed.folds == std::vector<int>{1});
    CHECK(listed.list.selected().empty());
    listed.ask(WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-WHEEL_DELTA)), 0);
    CHECK(listed.ask(LB_GETTOPINDEX) > 0);
}

TEST_CASE("game list: heard by a screen reader") {
    const Com com;
    Listed listed;
    CHECK(Accessible(listed.list.window()).role == ROLE_SYSTEM_LIST);
    const auto spokenAt = [&listed](WPARAM index) {
        std::wstring text(static_cast<size_t>(listed.ask(LB_GETTEXTLEN, index)), L'\0');
        listed.ask(LB_GETTEXT, index, reinterpret_cast<LPARAM>(text.data()));
        return text;
    };
    CHECK(spokenAt(0) == L"saved, 60 games");
    CHECK(spokenAt(1) == L"Game 0, LG TV");
    listed.rows[1].word = {L"question", Tone::Warn};
    listed.list.set(listed.rows);
    CHECK(spokenAt(1) == L"Game 0, question");
}

TEST_CASE("game list: what is selected is lit") {
    const Com com;
    Listed listed;
    listed.list.select(L"C:\\Game 1");
    const Picture picture(listed.list.window());
    CHECK(picture.at(150, 2) == theme()[Color::Panel]);
    CHECK(picture.at(150, 24 + 5) == theme()[Color::Bg]);
    CHECK(picture.at(150, 24 + 50 + 5) == theme()[Color::RowSel]);
}

namespace {

const Card kQuestion{.heading = L"Alpha would look blurry on LG TV",
                     .text = L"Windows enlarges it there",
                     .buttons = {{2, L"Not Now"}, {102, L"Use Anyway"}, {101, L"Fix"}},
                     .defaultId = 101,
                     .cancelId = 2};

// Shows the card for a hidden owner, so that it stays hidden too, and does `act` with it once it
// waits. Returns the answer.
int answerOf(const Parent& owner, const Card& card, std::function<void(HWND)> act) {
    static std::function<void(HWND)> next;
    static HWND asked;
    next = std::move(act);
    asked = owner.window;
    SetTimer(owner.window, 77, 30, [](HWND, UINT, UINT_PTR timer, DWORD) {
        HWND card = nullptr;
        while ((card = FindWindowExW(nullptr, card, L"#32770", nullptr)) != nullptr) {
            if (GetWindow(card, GW_OWNER) == asked && next) {
                KillTimer(asked, timer);
                std::exchange(next, nullptr)(card);
                return;
            }
        }
    });
    return showCard(owner.window, card);
}

void pressKey(HWND window, WPARAM key) { PostMessageW(window, WM_KEYDOWN, key, 1); }

}  // namespace

TEST_CASE("card: its buttons and keys") {
    const Parent owner;
    CHECK(answerOf(owner, kQuestion, [&](HWND card) {
              CHECK_FALSE(IsWindowEnabled(owner.window));
              CHECK((GetWindowLongPtrW(card, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0);
              CHECK_FALSE(IsWindowVisible(card));
              // Nothing around it that Windows paints.
              RECT all{};
              RECT inside{};
              GetWindowRect(card, &all);
              GetClientRect(card, &inside);
              CHECK(inside.right == all.right - all.left);
              CHECK(inside.bottom == all.bottom - all.top);
              pressKey(card, VK_RETURN);
          }) == 101);
    CHECK(IsWindowEnabled(owner.window));
    CHECK(answerOf(owner, kQuestion, [](HWND card) { pressKey(card, VK_ESCAPE); }) == 2);
    CHECK(answerOf(owner, kQuestion, [](HWND card) {
              PostMessageW(GetDlgItem(card, 102), BM_CLICK, 0, 0);
          }) == 102);
    CHECK(answerOf(owner, kQuestion, [&](HWND) { closeCard(owner.window); }) == 2);
    CHECK(IsWindowEnabled(owner.window));
    closeCard(owner.window);
}

TEST_CASE("card: one that comes by itself is above all, and not answered by typing") {
    const Parent owner;
    Card card = kQuestion;
    card.byItself = true;
    int typed = 0;
    CHECK(answerOf(owner, card, [&](HWND window) {
              CHECK((GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
              pressKey(window, VK_RETURN);
              pressKey(window, VK_ESCAPE);
              ++typed;
              PostMessageW(GetDlgItem(window, 102), BM_CLICK, 0, 0);
          }) == 102);
    CHECK(typed == 1);
}

TEST_CASE("card: one that comes by itself waits until the user has turned to it") {
    const Parent owner;
    Card card = kQuestion;
    card.byItself = true;
    // Longer after it has come, the keys are still for the game.
    CHECK(answerOf(owner, card, [&](HWND window) {
              Sleep(900);
              CHECK(GetFocus() == window);
              pressKey(GetFocus(), VK_RETURN);
              pressKey(GetFocus(), VK_SPACE);
              PostMessageW(GetFocus(), WM_KEYUP, VK_SPACE, 1);
              PostMessageW(GetDlgItem(window, 102), BM_CLICK, 0, 0);
          }) == 102);
    // Tab leads to the buttons, and Enter is for the one that has the focus then.
    CHECK(answerOf(owner, card, [&](HWND window) {
              Sleep(900);
              for (const int id : {2, 102}) {
                  MSG tab{.hwnd = GetFocus(), .message = WM_KEYDOWN, .wParam = VK_TAB, .lParam = 1};
                  IsDialogMessageW(window, &tab);
                  CHECK(GetFocus() == GetDlgItem(window, id));
              }
              pressKey(GetFocus(), VK_RETURN);
          }) == 102);
}

TEST_CASE("card: moved to a screen with another scaling, it has the size for that") {
    const Parent owner;
    answerOf(owner, kQuestion, [&](HWND window) {
        RECT suggested{100, 100, 200, 200};
        SendMessageW(window, WM_DPICHANGED, MAKEWPARAM(144, 144), reinterpret_cast<LPARAM>(&suggested));
        RECT all{};
        GetWindowRect(window, &all);
        CHECK(all.right - all.left == Theme::px(560, 144));
        CHECK(all.left == 100);
        CHECK(all.top == 100);
        for (const int id : {2, 102, 101}) {
            RECT button{};
            GetWindowRect(GetDlgItem(window, id), &button);
            RECT both{};
            IntersectRect(&both, &button, &all);
            CHECK(EqualRect(&both, &button));
        }
        pressKey(window, VK_ESCAPE);
    });
}

TEST_CASE("card: grows with its text and stays on the screen") {
    const Parent owner;
    Card card = kQuestion;
    RECT before{};
    answerOf(owner, card, [&](HWND window) {
        GetWindowRect(window, &before);
        pressKey(window, VK_ESCAPE);
    });
    for (int i = 0; i < 30; ++i) {
        card.text += L" and some more words";
    }
    card.text += L"\n\nAnd another part.";
    answerOf(owner, card, [&](HWND window) {
        RECT large{};
        GetWindowRect(window, &large);
        CHECK(large.bottom - large.top > before.bottom - before.top + 100);
        CHECK(large.right - large.left == before.right - before.left);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor);
        RECT both{};
        IntersectRect(&both, &monitor.rcWork, &large);
        CHECK(EqualRect(&both, &large));
        // The text ends above the buttons, which are in a row at the right.
        RECT text{};
        RECT first{};
        RECT last{};
        GetWindowRect(GetDlgItem(window, 0xFFFE), &text);
        GetWindowRect(GetDlgItem(window, 2), &first);
        GetWindowRect(GetDlgItem(window, 101), &last);
        CHECK(text.bottom <= first.top);
        CHECK(first.top == last.top);
        CHECK(first.right < last.left);
        CHECK(last.right < large.right);
        CHECK(last.bottom < large.bottom);
        pressKey(window, VK_ESCAPE);
    });
}

namespace {

struct Tabled {
    Tabled() {
        table.create(parent.window, 8, 9, TableKind::Checks,
                     [this](size_t row) { toggled.push_back(row); },
                     {});
        table.move({0, 0, 600, 280});
        for (int i = 0; i < 40; ++i) {
            rows.push_back({.key = std::to_wstring(i), .name = L"Game " + std::to_wstring(i),
                            .second = L"Steam", .third = L"32-bit"});
        }
        table.set(rows);
    }
    LRESULT ask(UINT message, WPARAM wParam = 0, LPARAM lParam = 0) const {
        return SendMessageW(table.window(), message, wParam, lParam);
    }

    Parent parent;
    Table table;
    std::vector<TableRow> rows;
    std::vector<size_t> toggled;
};

}  // namespace

TEST_CASE("table: stays put while games are found") {
    Tabled tabled;
    tabled.ask(LB_SETCURSEL, 20);
    tabled.ask(LB_SETTOPINDEX, 15);
    tabled.rows[20].checked = true;
    tabled.table.set(tabled.rows);
    CHECK(tabled.table.selected() == 20);
    CHECK(tabled.ask(LB_GETTOPINDEX) == 15);
    tabled.rows.insert(tabled.rows.begin(), TableRow{.key = L"new", .name = L"A Game"});
    tabled.table.set(tabled.rows);
    CHECK(tabled.table.selected() == 21);
    CHECK(tabled.ask(LB_GETTOPINDEX) == 16);
    tabled.rows.erase(tabled.rows.begin() + 21);
    tabled.table.set(tabled.rows);
    CHECK(tabled.table.selected() == -1);
}

TEST_CASE("table: at the top it stays there when more is found above") {
    Tabled tabled;
    tabled.rows.insert(tabled.rows.begin(), TableRow{.key = L"new", .name = L"A Game"});
    tabled.table.set(tabled.rows);
    CHECK(tabled.ask(LB_GETTOPINDEX) == 0);
}

TEST_CASE("table: picks with the mouse and the keyboard") {
    Tabled tabled;
    const int row = Theme::px(Table::kCheckRow, tabled.parent.dpi);
    tabled.ask(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(150, 2 * row + 5));
    CHECK(tabled.toggled == std::vector<size_t>{2});
    CHECK(tabled.table.selected() == 2);
    tabled.ask(WM_KEYDOWN, VK_DOWN, 1);
    tabled.ask(WM_KEYDOWN, VK_SPACE, 1);
    tabled.ask(WM_CHAR, VK_SPACE, 1);
    CHECK(tabled.toggled == std::vector<size_t>{2, 3});
    CHECK(tabled.table.selected() == 3);
    // The second one of a double click would undo the first.
    tabled.ask(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(150, 5));
    tabled.ask(WM_LBUTTONDBLCLK, MK_LBUTTON, MAKELPARAM(150, 5));
    CHECK(tabled.toggled == std::vector<size_t>{2, 3, 0});
}

TEST_CASE("table: heard by a screen reader") {
    Tabled tabled;
    tabled.rows[0].checked = true;
    tabled.table.set(tabled.rows);
    wchar_t text[99]{};
    tabled.ask(LB_GETTEXT, 0, reinterpret_cast<LPARAM>(text));
    CHECK(std::wstring(text) == L"Game 0, Steam, 32-bit, picked");
}

TEST_CASE("table: columns do not overlap") {
    Tabled tabled;
    for (const int width : {500, 746, 1100}) {
        tabled.table.move({0, 0, width, 280});
        const TableColumns at = tabled.table.columns();
        CHECK(at.check.right <= at.icon.left);
        CHECK(at.icon.right <= at.name.left);
        CHECK(at.name.left < at.name.right);
        CHECK(at.name.right <= at.second.left);
        CHECK(at.second.right <= at.third.left);
        CHECK(at.third.right <= width);
    }
}

TEST_CASE("table: places to look in") {
    Parent parent;
    std::vector<size_t> removed;
    Table places;
    places.create(parent.window, 8, 9, TableKind::Places, {},
                  [&](size_t row) { removed.push_back(row); });
    places.move({0, 0, 260, 200});
    places.set({{.key = L"a", .name = L"everywhere", .second = L"12"},
                {.key = L"b", .name = L"D:\\Games", .second = L"3", .canRemove = true}});
    const int row = Theme::px(Table::kPlaceRow, parent.dpi);
    const RECT cross = places.columns().remove;
    const auto click = [&](LONG x, int y) {
        SendMessageW(places.window(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
    };
    CHECK(places.selected() == -1);
    click(20, row + 5);
    CHECK(places.selected() == 1);
    CHECK(removed.empty());
    const auto told = [&] {
        return std::ranges::count(parent.commands, MAKEWPARAM(8, LBN_SELCHANGE));
    };
    CHECK(told() == 1);
    click((cross.left + cross.right) / 2, row + 5);
    CHECK(removed == std::vector<size_t>{1});
    // Not the one that is always there.
    click((cross.left + cross.right) / 2, 5);
    CHECK(removed.size() == 1);
    CHECK(places.selected() == 0);
    SendMessageW(places.window(), WM_KEYDOWN, VK_DELETE, 1);
    CHECK(removed.size() == 1);
    places.select(1);
    CHECK(told() == 2);
    SendMessageW(places.window(), WM_KEYDOWN, VK_DELETE, 1);
    CHECK(removed == std::vector<size_t>{1, 1});
}

namespace {

class OneButton : public View {
public:
    std::vector<int> commands;
    int arranged = 0;
    int shows = 0;
    HWND button() const { return item(5); }

private:
    void build() override {
        styleButton(add(WC_BUTTONW, L"Do It", WS_TABSTOP | BS_PUSHBUTTON, 5), ButtonKind::Normal,
                    Color::Panel);
    }
    void arrange(SIZE client) override {
        ++arranged;
        place(5, {0, 0, client.cx / 2, client.cy});
    }
    void command(int id, int) override { commands.push_back(id); }
    void shown() override { ++shows; }
};

}  // namespace

TEST_CASE("view: hidden until it is shown, and arranged for its size") {
    const Parent owner;
    OneButton view;
    REQUIRE(view.create(owner.window, 7));
    const auto isShown = [&] { return (GetWindowLongPtrW(view.window(), GWL_STYLE) & WS_VISIBLE) != 0; };
    CHECK_FALSE(isShown());
    CHECK(GetDlgCtrlID(view.window()) == 7);
    MoveWindow(view.window(), 0, 0, 200, 40, FALSE);
    CHECK(view.arranged > 0);
    RECT area{};
    GetClientRect(view.button(), &area);
    CHECK(area.right == 100);
    view.show(true);
    CHECK(isShown());
    CHECK(view.shows == 1);
    SendMessageW(view.button(), BM_CLICK, 0, 0);
    CHECK(view.commands == std::vector<int>{5});
    view.show(false);
    CHECK_FALSE(isShown());
}

TEST_CASE("text: a long path without a space gets more lines and is not cut off") {
    const HFONT font = theme().font(FontRole::Body, 96);
    const std::wstring path = L"C:\\" + std::wstring(100, L'x') + L"\\game.exe";
    const int one = textHeight(L"x", font, 300);
    CHECK(textHeight(path, font, 300) >= 3 * one);
    const Parent owner;
    CHECK(answerOf(owner, {.heading = L"Alpha", .text = path, .buttons = {{1, L"OK"}}, .defaultId = 1, .cancelId = 1},
                   [&](HWND card) {
                       // Windows wraps it in the same way as it was measured.
                       CHECK((GetWindowLongPtrW(GetDlgItem(card, 0xFFFE), GWL_STYLE) & SS_EDITCONTROL) != 0);
                       pressKey(card, VK_RETURN);
                   }) == 1);
}

TEST_CASE("game list: says why it is empty") {
    const Com com;
    Listed listed;
    const auto inkOf = [&] {
        RECT area{};
        GetClientRect(listed.list.window(), &area);
        const HDC screen = GetDC(nullptr);
        const HDC dc = CreateCompatibleDC(screen);
        const HBITMAP bitmap = CreateCompatibleBitmap(screen, area.right, area.bottom);
        const HGDIOBJ old = SelectObject(dc, bitmap);
        listed.ask(WM_ERASEBKGND, reinterpret_cast<WPARAM>(dc));
        listed.ask(WM_PAINT, reinterpret_cast<WPARAM>(dc));  // Which paints the background again.
        int ink = 0;
        for (int y = 0; y < std::min<LONG>(area.bottom, 60); ++y) {
            for (int x = 0; x < area.right; ++x) {
                ink += GetPixel(dc, x, y) != theme()[Color::Panel];
            }
        }
        SelectObject(dc, old);
        DeleteObject(bitmap);
        DeleteDC(dc);
        ReleaseDC(nullptr, screen);
        return ink;
    };
    listed.list.set({}, L"nothing found");
    CHECK(inkOf() > 20);
    listed.list.set({});
    CHECK(inkOf() == 0);
}

namespace {

int inkIn(HWND control, const RECT& area, COLORREF color) {
    RECT all{};
    GetClientRect(control, &all);
    const HDC screen = GetDC(nullptr);
    const HDC dc = CreateCompatibleDC(screen);
    const HBITMAP bitmap = CreateCompatibleBitmap(screen, all.right, all.bottom);
    const HGDIOBJ old = SelectObject(dc, bitmap);
    SendMessageW(control, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(dc), PRF_CLIENT);
    int ink = 0;
    for (LONG y = area.top; y < area.bottom; ++y) {
        for (LONG x = area.left; x < area.right; ++x) {
            ink += GetPixel(dc, x, y) == color;
        }
    }
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    return ink;
}

}  // namespace

TEST_CASE("tab: the chosen one has the color of the page and no line below") {
    const Com com;
    const Parent parent;
    const HWND tab = CreateWindowExW(0, WC_BUTTONW, L"games", WS_CHILD | BS_PUSHBUTTON, 0, 0, 100, 33,
                                     parent.window, nullptr, nullptr, nullptr);
    styleTab(tab);
    const RECT bottom{10, 32, 90, 33};
    CHECK(inkIn(tab, bottom, theme()[Color::Line]) == 80);
    setChosen(tab, true);
    CHECK(inkIn(tab, bottom, theme()[Color::Bg]) == 80);
    DestroyWindow(tab);
}

TEST_CASE("splitter: pulled with the mouse and moved with the keyboard") {
    const Parent parent;
    std::vector<int> moved;
    int done = 0;
    Splitter splitter;
    splitter.create(parent.window, 5, [&](int x) { moved.push_back(x); }, [&] { ++done; });
    MoveWindow(splitter.window(), 300, 40, 7, 200, FALSE);
    const auto send = [&](UINT message, WPARAM wParam, int x) {
        SendMessageW(splitter.window(), message, wParam, MAKELPARAM(x, 50));
    };
    send(WM_MOUSEMOVE, 0, 3);
    CHECK(moved.empty());
    send(WM_LBUTTONDOWN, MK_LBUTTON, 3);
    send(WM_MOUSEMOVE, MK_LBUTTON, 53);
    CHECK(moved == std::vector<int>{350});
    CHECK(done == 0);
    send(WM_LBUTTONUP, 0, 53);
    CHECK(done == 1);
    send(WM_MOUSEMOVE, 0, 3);
    CHECK(moved.size() == 1);
    SendMessageW(splitter.window(), WM_KEYDOWN, VK_RIGHT, 1);
    SendMessageW(splitter.window(), WM_KEYDOWN, VK_LEFT, 1);
    CHECK(done == 1);  // Not for each step while the key is held.
    SendMessageW(splitter.window(), WM_KEYUP, VK_LEFT, 1);
    const int step = Theme::px(20, parent.dpi);
    CHECK(moved == std::vector<int>{350, 300 + step, 300 - step});
    CHECK(done == 2);
}

TEST_CASE("game list: a game has two lines and a large icon") {
    const Com com;
    Listed listed;
    CHECK(listed.ask(LB_GETITEMHEIGHT, 1) == Theme::px(50, listed.parent.dpi));
}

TEST_CASE("tab: the ring of the focus is for the keyboard") {
    const Com com;
    const Parent parent;
    const HWND tab = CreateWindowExW(0, WC_BUTTONW, L"games", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 0, 0,
                                     100, 33, parent.window, nullptr, nullptr, nullptr);
    styleTab(tab);
    const RECT all{0, 0, 100, 33};
    SendMessageW(tab, WM_SETFOCUS, 0, 0);
    CHECK(inkIn(tab, all, theme()[Color::Acc]) > 0);
    SendMessageW(tab, WM_KILLFOCUS, 0, 0);
    SendMessageW(tab, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(5, 5));
    SendMessageW(tab, WM_LBUTTONUP, 0, MAKELPARAM(5, 5));
    CHECK(inkIn(tab, all, theme()[Color::Acc]) == 0);
    SendMessageW(tab, WM_KEYDOWN, VK_SHIFT, 1);
    CHECK(inkIn(tab, all, theme()[Color::Acc]) > 0);
    DestroyWindow(tab);
}

TEST_CASE("table: places use the whole width while all of them fit") {
    Parent parent;
    Table places;
    places.create(parent.window, 8, 9, TableKind::Places, {}, {});
    std::vector<TableRow> rows(3, TableRow{.name = L"x"});
    for (size_t i = 0; i < rows.size(); ++i) {
        rows[i].key = std::to_wstring(i);
    }
    places.set(rows);
    const auto widthFor = [&](int count) {
        places.move({0, 0, 260, count * places.rowHeight()});
        RECT area{};
        GetWindowRect(places.window(), &area);
        return area.right - area.left;
    };
    CHECK(widthFor(3) == 260);
    CHECK(widthFor(2) < 260);
}

TEST_CASE("keys: Enter presses the button of a page, and tells only that page") {
    Parent owner;
    OneButton view;
    REQUIRE(view.create(owner.window, 7));
    MoveWindow(view.window(), 0, 0, 200, 40, FALSE);
    view.show(true);
    ShowWindow(owner.window, SW_SHOWNOACTIVATE);
    const auto press = [&](UINT message, WPARAM key, LPARAM state) {
        MSG pressed{.hwnd = view.button(), .message = message, .wParam = key, .lParam = state};
        return dialogKey(owner.window, pressed);
    };
    SetFocus(view.button());
    owner.commands.clear();
    CHECK(press(WM_KEYDOWN, VK_RETURN, 1));
    CHECK(std::ranges::count(view.commands, 5) >= 1);
    CHECK(std::ranges::count(owner.commands, MAKEWPARAM(5, BN_CLICKED)) == 0);
    const size_t before = view.commands.size();
    CHECK(press(WM_KEYDOWN, VK_RETURN, 1 | 1 << 30));  // Held down.
    CHECK(view.commands.size() == before);
}

TEST_CASE("keys: a letter alone presses nothing, with Alt it does") {
    Parent owner;
    std::vector<WPARAM>& commands = owner.commands;
    const HWND quit = owner.add(WC_BUTTONW, L"&Quit", WS_TABSTOP | BS_PUSHBUTTON, {96, 27}, 5);
    const HWND other = owner.add(WC_BUTTONW, L"Other", WS_TABSTOP | BS_PUSHBUTTON, {96, 27}, 6);
    ShowWindow(owner.window, SW_SHOWNOACTIVATE);
    SetFocus(other);
    commands.clear();
    MSG letter{.hwnd = other, .message = WM_CHAR, .wParam = 'q', .lParam = 1};
    CHECK_FALSE(dialogKey(owner.window, letter));
    CHECK(std::ranges::count(commands, MAKEWPARAM(5, BN_CLICKED)) == 0);
    letter.message = WM_SYSCHAR;
    letter.lParam = 1 | 1 << 29;
    CHECK(dialogKey(owner.window, letter));
    CHECK(std::ranges::count(commands, MAKEWPARAM(5, BN_CLICKED)) == 1);
    CHECK(IsWindow(quit));
}

TEST_CASE("lists: all of a row is painted again when it gets another width") {
    const Com com;
    Listed listed;
    Tabled tabled;
    ShowWindow(listed.parent.window, SW_SHOWNOACTIVATE);
    ShowWindow(tabled.parent.window, SW_SHOWNOACTIVATE);
    const auto isAllToBePainted = [](HWND list) {
        RECT all{};
        RECT update{};
        GetClientRect(list, &all);
        GetUpdateRect(list, &update, FALSE);
        return EqualRect(&all, &update) != FALSE;
    };
    for (const int width : {200, 300}) {
        CAPTURE(width);
        UpdateWindow(listed.list.window());
        listed.list.move({8, 0, 8 + width, 280});
        CHECK(isAllToBePainted(listed.list.window()));
        UpdateWindow(tabled.table.window());
        tabled.table.move({0, 0, width, 280});
        CHECK(isAllToBePainted(tabled.table.window()));
    }
}

TEST_CASE("mover: puts all controls in their places when it ends") {
    Parent parent;
    std::vector<HWND> controls;
    {
        Mover mover(2);  // Fewer than there are.
        for (int i = 0; i < 5; ++i) {
            controls.push_back(parent.add(WC_BUTTONW, L"x", 0, {10, 10}, 20 + i));
            ShowWindow(controls.back(), SW_HIDE);
            mover.move(controls.back(), {i * 30, 7, i * 30 + 25, 27}, SWP_SHOWWINDOW);
        }
    }
    for (int i = 0; i < 5; ++i) {
        RECT area{};
        GetWindowRect(controls[static_cast<size_t>(i)], &area);
        MapWindowPoints(nullptr, parent.window, reinterpret_cast<POINT*>(&area), 2);
        const RECT wanted{i * 30, 7, i * 30 + 25, 27};
        CHECK(EqualRect(&area, &wanted));
        CHECK((GetWindowLongPtrW(controls[static_cast<size_t>(i)], GWL_STYLE) & WS_VISIBLE) != 0);
    }
}

TEST_CASE("table: a heading is not a row to pick") {
    Tabled tabled;
    tabled.rows.insert(tabled.rows.begin(), TableRow{.key = L"h", .name = L"running", .isHeading = true});
    tabled.table.set(tabled.rows);
    const int row = tabled.table.rowHeight();
    tabled.ask(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(150, 5));
    CHECK(tabled.toggled.empty());
    CHECK(tabled.table.selected() != 0);
    tabled.ask(LB_SETCURSEL, 0);
    tabled.ask(WM_KEYDOWN, VK_SPACE, 1);
    CHECK(tabled.toggled.empty());
    tabled.ask(LB_SETCURSEL, static_cast<WPARAM>(-1));
    tabled.ask(WM_SETFOCUS);
    CHECK(tabled.table.selected() == 1);  // The first one that can be picked.
    tabled.ask(WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(150, row + 5));
    CHECK(tabled.toggled == std::vector<size_t>{1});
}

namespace {

constexpr RECT kFarAway{-20000, -20000, -18080, -18920};  // Off all screens.

RECT boundsOf(HWND window) {
    RECT bounds{};
    GetWindowRect(window, &bounds);
    return bounds;
}

}  // namespace

TEST_CASE("note: above all, in the corner, and without the keys") {
    Note note;
    note.show(L"Alpha's sound is not on LG TV", L"Close it and start it again.", kFarAway);
    REQUIRE(note.window() != nullptr);
    CHECK(IsWindowVisible(note.window()));
    CHECK(textOf(note.window()) == L"Alpha's sound is not on LG TV");
    const auto style = GetWindowLongPtrW(note.window(), GWL_EXSTYLE);
    CHECK((style & WS_EX_TOPMOST) != 0);
    CHECK((style & WS_EX_NOACTIVATE) != 0);
    CHECK((style & WS_EX_TOOLWINDOW) != 0);  // Not in the taskbar.
    CHECK(GetForegroundWindow() != note.window());
    CHECK(GetFocus() != note.window());
    CHECK(SendMessageW(note.window(), WM_MOUSEACTIVATE, 0, MAKELPARAM(HTCLIENT, WM_LBUTTONDOWN)) ==
          MA_NOACTIVATE);
    const RECT bounds = boundsOf(note.window());
    const int gap = Theme::px(16, GetDpiForWindow(note.window()));
    CHECK(bounds.right == kFarAway.right - gap);
    CHECK(bounds.bottom == kFarAway.bottom - gap);
    CHECK(bounds.right - bounds.left > bounds.bottom - bounds.top);
    const HWND button = GetDlgItem(note.window(), Note::kButton);
    REQUIRE(button != nullptr);
    CHECK(textOf(button) == L"OK");
    CHECK(boundsOf(button).right < bounds.right);
    CHECK(boundsOf(button).bottom < bounds.bottom);
}

TEST_CASE("note: stays until it is clicked away or closed") {
    int clicks = 0;
    Note note;
    note.show(L"One", L"Text", kFarAway, [&] { ++clicks; });
    const HWND first = note.window();
    REQUIRE(first != nullptr);
    note.show(L"Two", L"A text that is so long that it needs more than one line, whatever the font is, "
                      L"and then some more of it, so that there can be no doubt about that.",
              kFarAway, [&] { ++clicks; });
    CHECK_FALSE(IsWindow(first));
    const HWND second = note.window();
    REQUIRE(second != nullptr);
    CHECK(textOf(second) == L"Two");
    CHECK(clicks == 0);
    SendMessageW(GetDlgItem(second, Note::kButton), BM_CLICK, 0, 0);
    MSG message;
    while (note.window() != nullptr && GetMessageW(&message, nullptr, 0, 0) > 0) {
        DispatchMessageW(&message);
    }
    CHECK(clicks == 1);
    CHECK(note.window() == nullptr);
    CHECK_FALSE(IsWindow(second));
    note.show(L"Three", L"Text", kFarAway, [&] { ++clicks; });
    const HWND third = note.window();
    note.close();
    CHECK(clicks == 1);
    CHECK_FALSE(IsWindow(third));
    note.close();
}

TEST_CASE("note: comes back above a game that was put above it") {
    Note note;
    note.show(L"One", L"Text", kFarAway);
    REQUIRE(note.window() != nullptr);
    const HWND game = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, WC_STATICW, L"",
                                      WS_POPUP, -20000, -20000, 1920, 1080, nullptr, nullptr,
                                      GetModuleHandleW(nullptr), nullptr);
    SetWindowPos(game, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    const auto isAbove = [&] {
        for (HWND at = GetTopWindow(nullptr); at != nullptr; at = GetWindow(at, GW_HWNDNEXT)) {
            if (at == note.window() || at == game) {
                return at == note.window();
            }
        }
        return false;
    };
    CHECK_FALSE(isAbove());
    const ULONGLONG end = GetTickCount64() + 3000;
    while (!isAbove() && GetTickCount64() < end) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            DispatchMessageW(&message);
        }
        Sleep(10);
    }
    CHECK(isAbove());
    DestroyWindow(game);
}

TEST_CASE("note: without a button") {
    Note note;
    note.show(L"One", L"Text", kFarAway);
    const LONG with = boundsOf(note.window()).bottom - boundsOf(note.window()).top;
    note.show(L"One", L"Text", kFarAway, {}, false);
    CHECK(GetDlgItem(note.window(), Note::kButton) == nullptr);
    CHECK(boundsOf(note.window()).bottom - boundsOf(note.window()).top < with);
    CHECK(boundsOf(note.window()).bottom == kFarAway.bottom - Theme::px(16, GetDpiForWindow(note.window())));
}

TEST_CASE("launcher view: how many games fit") {
    using enum LauncherLook;
    constexpr SIZE kTv{1920, 1080};
    CHECK(LauncherView::shownIn(List, kTv) == 8);
    CHECK(LauncherView::shownIn(Strip, kTv) == 9);
    CHECK(LauncherView::shownIn(Grid, kTv) == 15);
    CHECK(LauncherView::columnsIn(kTv) == 5);
    // The same picture, only sharper.
    for (const SIZE sharper : {SIZE{2560, 1440}, SIZE{3840, 2160}}) {
        CHECK(LauncherView::shownIn(List, sharper) == 8);
        CHECK(LauncherView::shownIn(Strip, sharper) == 9);
        CHECK(LauncherView::shownIn(Grid, sharper) == 15);
    }
    CHECK(LauncherView::columnsIn({3440, 1440}) == 6);
    CHECK(LauncherView::columnsIn({1280, 1024}) == 3);
    for (const LauncherLook look : {List, Strip, Grid}) {
        CHECK(LauncherView::shownIn(look, {1080, 1920}) >= 1);
        CHECK(LauncherView::shownIn(look, {0, 0}) >= 1);
    }
}

TEST_CASE("launcher view: where it lies") {
    constexpr RECT kTv{3840, 0, 5760, 1080};
    const auto is = [&](LauncherLook look, const RECT& expected) {
        const RECT area = LauncherView::areaOf(look, kTv);
        return EqualRect(&area, &expected) != FALSE;
    };
    CHECK(is(LauncherLook::List, {3840, 0, 4600, 1080}));
    CHECK(is(LauncherLook::Strip, {3840, 652, 5760, 1080}));
    CHECK(is(LauncherLook::Grid, kTv));
}

TEST_CASE("launcher view: follows its screen") {
    RECT before{};
    RECT after{};
    bool wasOpen = false;
    onHiddenDesktop([&] {
        gz::LauncherView view;
        view.open({0, 0, 1280, 720}, false, [] {});
        wasOpen = view.isOpen();
        GetWindowRect(view.window(), &before);
        view.move({100, 50, 2020, 1130});
        GetWindowRect(view.window(), &after);
        view.close(nullptr);
    });
    CHECK(wasOpen);
    const RECT small720{0, 0, 1280, 720};
    const RECT large1080{100, 50, 2020, 1130};
    CHECK(EqualRect(&before, &small720));
    CHECK(EqualRect(&after, &large1080));
}

TEST_CASE("launcher view: a game that was minimised is shown again") {
    bool wasMinimised = false;
    bool isMinimised = true;
    onHiddenDesktop([&] {
        const HWND game = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"", WS_OVERLAPPEDWINDOW, 10, 10,
                                          300, 200, nullptr, nullptr, nullptr, nullptr);
        ShowWindow(game, SW_SHOWMINNOACTIVE);
        wasMinimised = IsIconic(game) != 0;
        gz::LauncherView::giveFront(game);
        for (int i = 0; i < 100 && IsIconic(game); ++i) {
            MSG message;
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
                DispatchMessageW(&message);
            }
            Sleep(10);
        }
        isMinimised = IsIconic(game) != 0;
        DestroyWindow(game);
    });
    CHECK(wasMinimised);
    CHECK_FALSE(isMinimised);
}

namespace {

using Pixels = std::vector<uint32_t>;  // 0xAARRGGBB, row by row from the top.

void writeFile(const std::filesystem::path& path, const std::vector<uint8_t>& bytes) {
    std::ofstream(path, std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

template <typename T>
void put(std::vector<uint8_t>& bytes, T value) {
    const auto* const from = reinterpret_cast<const uint8_t*>(&value);
    bytes.insert(bytes.end(), from, from + sizeof(value));
}

// The head of a picture and its pixels, from the bottom row up, as in a bmp and an ico.
std::vector<uint8_t> dib(int width, int height, const Pixels& pixels, bool isIcon) {
    std::vector<uint8_t> bytes;
    put(bytes, BITMAPINFOHEADER{sizeof(BITMAPINFOHEADER), width, isIcon ? height * 2 : height, 1, 32,
                                BI_RGB, 0, 0, 0, 0, 0});
    for (int y = height - 1; y >= 0; --y) {
        for (int x = 0; x < width; ++x) {
            put(bytes, pixels[static_cast<size_t>(y * width + x)]);
        }
    }
    if (isIcon) {
        bytes.resize(bytes.size() + static_cast<size_t>((width + 31) / 32 * 4 * height));
    }
    return bytes;
}

void writeBmp(const std::filesystem::path& path, int width, int height, const Pixels& pixels) {
    const std::vector<uint8_t> picture = dib(width, height, pixels, false);
    std::vector<uint8_t> bytes;
    put(bytes, static_cast<uint16_t>(0x4D42));
    put(bytes, static_cast<uint32_t>(14 + picture.size()));
    put(bytes, uint32_t{0});
    put(bytes, uint32_t{14 + sizeof(BITMAPINFOHEADER)});
    bytes.insert(bytes.end(), picture.begin(), picture.end());
    writeFile(path, bytes);
}

void writeIco(const std::filesystem::path& path, int size, const Pixels& pixels) {
    const std::vector<uint8_t> picture = dib(size, size, pixels, true);
    std::vector<uint8_t> bytes;
    for (const uint16_t value : {uint16_t{0}, uint16_t{1}, uint16_t{1}}) {
        put(bytes, value);
    }
    for (const uint8_t value : {static_cast<uint8_t>(size), static_cast<uint8_t>(size), uint8_t{0}, uint8_t{0}}) {
        put(bytes, value);
    }
    put(bytes, uint16_t{1});
    put(bytes, uint16_t{32});
    put(bytes, static_cast<uint32_t>(picture.size()));
    put(bytes, uint32_t{22});
    bytes.insert(bytes.end(), picture.begin(), picture.end());
    writeFile(path, bytes);
}

// Takes the icon. Empty if there is none, or if it has another size.
Pixels pixelsOf(HICON icon, int size) {
    ICONINFO info{};
    if (icon == nullptr || !GetIconInfo(icon, &info)) {
        return {};
    }
    BITMAP bitmap{};
    GetObjectW(info.hbmColor, sizeof(bitmap), &bitmap);
    Pixels pixels;
    if (bitmap.bmWidth == size && bitmap.bmHeight == size) {
        pixels.resize(static_cast<size_t>(size * size));
        BITMAPINFO format{{sizeof(BITMAPINFOHEADER), size, -size, 1, 32, BI_RGB}};
        const HDC dc = GetDC(nullptr);
        GetDIBits(dc, info.hbmColor, 0, static_cast<UINT>(size), pixels.data(), &format, DIB_RGB_COLORS);
        ReleaseDC(nullptr, dc);
    }
    DeleteObject(info.hbmColor);
    DeleteObject(info.hbmMask);
    DestroyIcon(icon);
    return pixels;
}

constexpr uint32_t kRed = 0xFFFF0000;
constexpr uint32_t kGreen = 0xFF00FF00;
constexpr uint32_t kBlue = 0xFF0000FF;

}  // namespace

TEST_CASE("picture: the upper square of a high one, and the middle of a wide one") {
    const TempDir dir;
    const std::filesystem::path file = dir.path() / L"a.bmp";
    Pixels high(20 * 30, kRed);
    std::fill(high.begin() + 20 * 20, high.end(), kBlue);
    writeBmp(file, 20, 30, high);
    for (const int size : {20, 40, 10}) {
        CAPTURE(size);
        const Pixels got = pixelsOf(gz::iconFromPicture(file, size), size);
        REQUIRE(got.size() == static_cast<size_t>(size * size));
        CHECK(got.front() == kRed);
        CHECK(got.back() == kRed);
        CHECK(got[static_cast<size_t>(size * size / 2)] == kRed);
    }
    Pixels wide(30 * 10, kBlue);
    for (size_t i = 0; i < wide.size(); ++i) {
        wide[i] = i % 30 >= 10 && i % 30 < 20 ? kGreen : kBlue;
    }
    writeBmp(file, 30, 10, wide);
    const Pixels got = pixelsOf(gz::iconFromPicture(file, 10), 10);
    REQUIRE(got.size() == 100);
    CHECK(std::ranges::count(got, kGreen) == 100);
}

TEST_CASE("picture: what cannot be read is none") {
    const TempDir dir;
    CHECK(gz::iconFromPicture(dir.path() / L"none.png", 32) == nullptr);
    CHECK(gz::iconFromProgram(dir.path() / L"none.exe", 32) == nullptr);
    writeFile(dir.path() / L"text.png", {'t', 'e', 'x', 't'});
    CHECK(gz::iconFromPicture(dir.path() / L"text.png", 32) == nullptr);
    CHECK_FALSE(gz::copyAsPicture(dir.path() / L"text.png", dir.path() / L"copy.png"));
    CHECK_FALSE(std::filesystem::exists(dir.path() / L"copy.png"));
}

TEST_CASE("picture: a small icon is enlarged by whole pixels") {
    const TempDir dir;
    const std::filesystem::path file = dir.path() / L"a.ico";
    Pixels dots(16 * 16);
    for (size_t i = 0; i < dots.size(); ++i) {
        dots[i] = (i % 16 + i / 16) % 2 == 0 ? kRed : kBlue;
    }
    writeIco(file, 16, dots);
    // 4 times, with a transparent edge of 1.
    const Pixels got = pixelsOf(gz::iconFromProgram(file, 66), 66);
    REQUIRE(got.size() == 66 * 66);
    const auto at = [&](size_t x, size_t y) { return got[y * 66 + x]; };
    CHECK(at(0, 0) == 0);
    CHECK(at(65, 65) == 0);
    CHECK(at(1, 1) == kRed);
    CHECK(at(4, 4) == kRed);
    CHECK(at(5, 4) == kBlue);
    CHECK(at(64, 64) == kRed);
    CHECK(pixelsOf(gz::iconFromProgram(file, 16), 16) == dots);
    CHECK(pixelsOf(gz::iconFromProgram(file, 24), 24).size() == 24 * 24);  // Too little for whole pixels.
}

TEST_CASE("picture: a copy of the own one is kept as a square png") {
    const TempDir dir;
    Pixels high(700 * 900, kGreen);
    writeBmp(dir.path() / L"a.bmp", 700, 900, high);
    const std::filesystem::path copy = dir.path() / L"copy.png";
    REQUIRE(gz::copyAsPicture(dir.path() / L"a.bmp", copy));
    std::ifstream stream(copy, std::ios::binary);
    std::vector<uint8_t> head(24);
    stream.read(reinterpret_cast<char*>(head.data()), 24);
    CHECK(head[1] == 'P');
    CHECK(head[18] * 256 + head[19] == 512);
    CHECK(head[22] * 256 + head[23] == 512);
    stream.close();
    const Pixels got = pixelsOf(gz::iconFromPicture(copy, 32), 32);
    REQUIRE(got.size() == 32 * 32);
    CHECK(got[500] == kGreen);

    writeIco(dir.path() / L"b.ico", 16, Pixels(16 * 16, kBlue));
    REQUIRE(gz::copyAsPicture(dir.path() / L"b.ico", copy));
    CHECK(pixelsOf(gz::iconFromPicture(copy, 32), 32).at(500) == kBlue);
}

TEST_CASE("picture: an old icon without transparency") {
    const TempDir dir;
    Pixels plain(16 * 16, kGreen & 0x00FFFFFF);
    writeIco(dir.path() / L"a.ico", 16, plain);
    REQUIRE(gz::copyAsPicture(dir.path() / L"a.ico", dir.path() / L"copy.png"));
    CHECK(pixelsOf(gz::iconFromPicture(dir.path() / L"copy.png", 16), 16).at(100) == kGreen);
    CHECK(pixelsOf(gz::iconFromProgram(dir.path() / L"a.ico", 64), 64).at(2000) == kGreen);
}

TEST_CASE("picture: a file with several icons") {
    const TempDir dir;
    writeIco(dir.path() / L"a.ico", 16, Pixels(16 * 16, kGreen));
    CHECK(gz::iconSizes(dir.path() / L"a.ico") == std::vector<int>{16});
    CHECK(gz::iconSizes(dir.path() / L"none.exe").empty());
    wchar_t folder[MAX_PATH]{};
    GetSystemDirectoryW(folder, MAX_PATH);
    const std::wstring many = std::wstring(folder) + L"\\shell32.dll";
    const std::vector<int> sizes = gz::iconSizes(many);
    REQUIRE(sizes.size() > 20);
    const Pixels first = pixelsOf(gz::iconFromProgram(many, 32, 0), 32);
    const Pixels fourth = pixelsOf(gz::iconFromProgram(many, 32, 3), 32);
    CHECK_FALSE(first.empty());
    CHECK_FALSE(fourth.empty());
    CHECK(first != fourth);
    REQUIRE(gz::copyAsPicture(many, dir.path() / L"0.png", 0));
    REQUIRE(gz::copyAsPicture(many, dir.path() / L"3.png", 3));
    CHECK(pixelsOf(gz::iconFromPicture(dir.path() / L"0.png", 32), 32) !=
          pixelsOf(gz::iconFromPicture(dir.path() / L"3.png", 32), 32));
}

TEST_CASE("card: pictures to choose from") {
    const Parent owner;
    Card card{.heading = L"This file has 8 icons", .text = L"which one?", .buttons = {{2, L"Cancel"}},
              .defaultId = 100, .cancelId = 2};
    for (int i = 0; i < 8; ++i) {
        card.pictures.push_back({100 + i, LoadIconW(nullptr, IDI_APPLICATION), L"32 × 32"});
    }
    CHECK(answerOf(owner, card, [&](HWND window) {
              if (GetDlgItem(window, 105) == nullptr) {
                  closeCard(owner.window);  // Or it would wait forever.
                  return;
              }
              RECT client{};
              GetClientRect(window, &client);
              std::vector<RECT> places;
              for (int id = 100; id < 108; ++id) {
                  RECT place{};
                  GetWindowRect(GetDlgItem(window, id), &place);
                  MapWindowPoints(nullptr, window, reinterpret_cast<POINT*>(&place), 2);
                  CHECK(place.left >= 0);
                  CHECK(place.right <= client.right);
                  CHECK(place.bottom <= client.bottom);
                  RECT both{};
                  for (const RECT& other : places) {
                      CHECK_FALSE(IntersectRect(&both, &place, &other));
                  }
                  places.push_back(place);
              }
              CHECK(GetFocus() == GetDlgItem(window, 100));
              PostMessageW(GetDlgItem(window, 105), BM_CLICK, 0, 0);
          }) == 105);
    CHECK(answerOf(owner, card, [](HWND window) { pressKey(window, VK_ESCAPE); }) == 2);
}

TEST_CASE("picture: from bytes, only a png or jpg") {
    const TempDir dir;
    writeIco(dir.path() / L"a.ico", 16, Pixels(16 * 16, kGreen));
    REQUIRE(gz::copyAsPicture(dir.path() / L"a.ico", dir.path() / L"a.png"));
    const auto bytesOf = [](const std::filesystem::path& path) {
        std::ifstream stream(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(stream), {});
    };
    const std::string png = bytesOf(dir.path() / L"a.png");
    CHECK(pixelsOf(gz::iconFromBytes(png, 16), 16).at(100) == kGreen);
    CHECK(gz::saveAsPicture(png, dir.path() / L"b.png"));
    CHECK(pixelsOf(gz::iconFromPicture(dir.path() / L"b.png", 16), 16).at(100) == kGreen);
    std::string bmp = "BM";  // Whole and right, but not one of the two.
    bmp += std::string("\x3A\0\0\0\0\0\0\0\x36\0\0\0\x28\0\0\0\1\0\0\0\1\0\0\0\1\0\x18\0", 28) + std::string(28, '\0');
    for (const std::string& bad : {std::string(), std::string("<html>"), png.substr(0, 20), bmp,
                                   bytesOf(dir.path() / L"a.ico")}) {
        CHECK(gz::iconFromBytes(bad, 16) == nullptr);
        CHECK_FALSE(gz::saveAsPicture(bad, dir.path() / L"c.png"));
    }
    std::string huge = png;  // Its head tells the size, as 4 bytes each.
    huge.replace(16, 8, std::string("\0\0\x40\0\0\0\x40\0", 8));
    CHECK(gz::iconFromBytes(huge, 16) == nullptr);
}
