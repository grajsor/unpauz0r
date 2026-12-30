#include "ui/controls.h"

#include "ui/paint.h"
#include "ui/window_object.h"

#include <windowsx.h>

#include <commctrl.h>
#include <uxtheme.h>
#include <initguid.h>
#include <oleacc.h>

#include <algorithm>
#include <memory>
#include <utility>

namespace gz {
namespace {

enum class Kind { Button, Check, Tile, Tab, Edit, Combo, Text };

struct Style {
    Kind kind = Kind::Button;
    FontRole font = FontRole::Body;
    Color surface = Color::Bg;
    Color text = Color::Fg;
    ButtonKind button = ButtonKind::Normal;
    std::wstring hint;    // Of a tile: its second line.
    std::wstring name;    // Of a tile: its first line.
    bool chosen = false;
    bool dashed = false;
    bool warn = false;    // Of a tile.
    bool round = false;   // Of a check: it is a radio button.
    int lineAbove = -1;   // Of a drop-down, see setComboLine().
    HICON icon = nullptr;
    int iconSize = 0;
    bool byMouse = false;  // Of a tab: it was pressed with it.
    bool hot = false;
};

constexpr UINT_PTR kSubclass = 0x677A;  // Vilket jävla nummer som helst som ingen annan här använder.
constexpr double kDisabled = 0.45;

LRESULT CALLBACK styledProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                            DWORD_PTR data);

Style* styleOf(HWND control) {
    DWORD_PTR data = 0;
    return GetWindowSubclass(control, styledProc, kSubclass, &data) ? reinterpret_cast<Style*>(data)
                                                                    : nullptr;
}

HFONT fontOf(HWND window, FontRole role) {
    return theme().font(role, GetDpiForWindow(window));
}

UINT hiddenPrefix(HWND window) {
    return (SendMessageW(window, WM_QUERYUISTATE, 0, 0) & UISF_HIDEACCEL) != 0 ? DT_HIDEPREFIX : 0u;
}

void paintButton(HWND window, const Style& style, HDC target) {
    const RECT area = boundsOf(window);
    const Canvas canvas(target, area);
    const HDC dc = canvas.dc();
    const UINT dpi = GetDpiForWindow(window);
    const COLORREF under = theme()[style.surface];
    fill(dc, area, under);

    const bool enabled = IsWindowEnabled(window) != FALSE;
    const LRESULT state = SendMessageW(window, BM_GETSTATE, 0, 0);
    const bool isDefault =
        (GetWindowLongPtrW(window, GWL_STYLE) & BS_TYPEMASK) == BS_DEFPUSHBUTTON;
    const bool focused = (state & BST_FOCUS) != 0;
    const Color inside = !enabled                    ? Color::BtnBg
                         : (state & BST_PUSHED) != 0 ? Color::BtnDown
                         : style.hot                 ? Color::BtnHover
                                                     : Color::BtnBg;
    const bool lit = focused || isDefault || style.button == ButtonKind::Primary;
    const Color line = enabled && lit ? Color::Acc : Color::BtnLine;
    roundBox(dc, area, theme().px(5, dpi), theme()[inside], theme()[line]);
    text(dc, textOf(window), area, fontOf(window, style.font), theme()[Color::Bright],
         DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | hiddenPrefix(window));
    if (!enabled) {
        fade(dc, area, under, kDisabled);
    }
}

void paintCheck(HWND window, const Style& style, HDC target) {
    const RECT area = boundsOf(window);
    const Canvas canvas(target, area);
    const HDC dc = canvas.dc();
    const UINT dpi = GetDpiForWindow(window);
    const COLORREF under = theme()[style.surface];
    fill(dc, area, under);

    const LRESULT state = SendMessageW(window, BM_GETSTATE, 0, 0);
    const bool checked = (state & BST_CHECKED) != 0;
    const bool focused = (state & BST_FOCUS) != 0;

    // Room on the left for the ring of the focus.
    const int inset = theme().px(3, dpi);
    const int size = theme().px(14, dpi);
    RECT well{inset, (area.bottom - size) / 2, inset + size, (area.bottom - size) / 2 + size};
    if (checked && focused) {
        RECT ring = well;
        InflateRect(&ring, inset, inset);
        roundBox(dc, ring, style.round ? size / 2 + inset : theme().px(5, dpi), under,
                 theme()[Color::Acc]);
    }
    const Color line = checked || focused ? Color::Acc : Color::FieldLine;
    if (style.round) {
        roundBox(dc, well, size / 2, checked ? under : theme()[Color::Input], theme()[line],
                 checked ? theme().px(4, dpi) : 1);
    } else {
        roundBox(dc, well, theme().px(3, dpi), theme()[checked ? Color::Acc : Color::Input],
                 theme()[line]);
        if (checked) {
            checkMark(dc, well, theme()[Color::OnFill], dpi);
        }
    }
    if ((state & BST_INDETERMINATE) != 0) {
        const int left = well.left + (size - theme().px(8, dpi)) / 2;
        const int top = well.top + (size - theme().px(2, dpi)) / 2;
        fill(dc, {left, top, left + theme().px(8, dpi), top + theme().px(2, dpi)}, theme()[Color::Fg]);
    }
    RECT label = area;
    label.left = well.right + theme().px(8, dpi);
    text(dc, textOf(window), label, fontOf(window, style.font),
         theme()[Color::Fg], DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | hiddenPrefix(window));
    if (IsWindowEnabled(window) == FALSE) {
        fade(dc, area, under, kDisabled);
    }
}

void paintTile(HWND window, const Style& style, HDC target) {
    const RECT area = boundsOf(window);
    const Canvas canvas(target, area);
    const HDC dc = canvas.dc();
    const UINT dpi = GetDpiForWindow(window);
    fill(dc, area, theme()[style.surface]);
    const bool focused = (SendMessageW(window, BM_GETSTATE, 0, 0) & BST_FOCUS) != 0;
    const Color inside = style.chosen ? Color::RowSel : style.hot ? Color::RowHover : Color::Input;
    roundBox(dc, area, theme().px(5, dpi), theme()[inside],
             theme()[style.chosen || focused ? Color::Acc : Color::FieldLine]);
    if (style.dashed && !style.chosen && !focused) {
        const int step = theme().px(4, dpi);
        for (int x = 2 * step; x < area.right - 2 * step; x += 2 * step) {
            fill(dc, {x, 0, x + step, 1}, theme()[inside]);
            fill(dc, {x, area.bottom - 1, x + step, area.bottom}, theme()[inside]);
        }
        for (int y = 2 * step; y < area.bottom - 2 * step; y += 2 * step) {
            fill(dc, {0, y, 1, y + step}, theme()[inside]);
            fill(dc, {area.right - 1, y, area.right, y + step}, theme()[inside]);
        }
    }
    if (focused) {
        RECT ring = area;
        const int inset = theme().px(3, dpi);
        InflateRect(&ring, -inset, -inset);
        roundBox(dc, ring, theme().px(3, dpi), theme()[inside], theme()[Color::Acc]);
    }
    const int first = theme().lineHeight(FontRole::Body, dpi);
    const int second = theme().lineHeight(FontRole::Small, dpi);
    if (style.iconSize != 0) {
        const int size = theme().px(style.iconSize, dpi);
        const int top = theme().px(area.bottom >= theme().px(100, dpi) ? 6 : 8, dpi);
        if (style.icon != nullptr) {
            DrawIconEx(dc, (area.right - size) / 2, top, style.icon, size, size, 0, nullptr, DI_NORMAL);
        }
        RECT below = area;
        InflateRect(&below, -theme().px(5, dpi), 0);
        below.bottom -= theme().px(5, dpi);
        below.top = below.bottom - second;
        text(dc, style.hint, below, fontOf(window, FontRole::Small), theme()[Color::Dim],
             DT_CENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        return;
    }
    RECT line = area;
    InflateRect(&line, -theme().px(5, dpi), 0);
    const bool both = area.bottom >= first + second + theme().px(6, dpi);
    line.top = (area.bottom - first - (both ? second : 0)) / 2;
    line.bottom = line.top + first;
    constexpr UINT kFormat = DT_CENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS;
    text(dc, style.name, line, fontOf(window, FontRole::Body),
         theme()[!style.chosen          ? Color::Fg
                 : theme().isContrast() ? Color::SelFg
                                        : Color::Bright],
         kFormat);
    if (both) {
        line.top = line.bottom;
        line.bottom += second;
        text(dc, style.hint, line, fontOf(window, FontRole::Small),
             theme()[style.warn && !(style.chosen && theme().isContrast()) ? Color::Warn
                     : style.chosen                                        ? Color::SelFg
                                                                           : Color::Dim],
             kFormat);
    }
}

void paintTab(HWND window, const Style& style, HDC target) {
    const RECT area = boundsOf(window);
    const Canvas canvas(target, area);
    const HDC dc = canvas.dc();
    const UINT dpi = GetDpiForWindow(window);
    const int radius = theme().px(6, dpi);
    fill(dc, area, theme()[Color::Panel]);
    fill(dc, {0, area.bottom - 1, area.right, area.bottom}, theme()[Color::Line]);
    if (style.chosen) {
        // Its lower corners are outside.
        roundBox(dc, {0, 0, area.right, area.bottom + 2 * radius}, radius, theme()[Color::Bg],
                 theme()[theme().isContrast() ? Color::Acc : Color::Line]);
    }
    if ((SendMessageW(window, BM_GETSTATE, 0, 0) & BST_FOCUS) != 0 && !style.byMouse) {
        RECT ring = area;
        InflateRect(&ring, -theme().px(5, dpi), -theme().px(5, dpi));
        roundBox(dc, ring, theme().px(3, dpi), theme()[style.chosen ? Color::Bg : Color::Panel],
                 theme()[Color::Acc]);
    }
    text(dc, textOf(window), area, fontOf(window, style.font),
         theme()[style.chosen ? Color::Bright : style.hot ? Color::Fg : Color::Dim],
         DT_CENTER | DT_VCENTER | DT_SINGLELINE | hiddenPrefix(window));
}

void paintField(HDC dc, const RECT& area, const Style& style, UINT dpi, bool focused) {
    fill(dc, area, theme()[style.surface]);
    roundBox(dc, area, theme().px(5, dpi), theme()[Color::Input],
             theme()[focused ? Color::Acc : Color::FieldLine]);
}

void paintEditFrame(HWND window, const Style& style, HDC target) {
    const RECT area = boundsOf(window);
    POINT origin{};
    ClientToScreen(window, &origin);
    RECT outer{};
    GetWindowRect(window, &outer);
    RECT client{};
    GetClientRect(window, &client);
    OffsetRect(&client, origin.x - outer.left, origin.y - outer.top);
    const int saved = SaveDC(target);
    ExcludeClipRect(target, client.left, client.top, client.right, client.bottom);
    {
        const Canvas canvas(target, area);
        paintField(canvas.dc(), area, style, GetDpiForWindow(window), GetFocus() == window);
    }
    RestoreDC(target, saved);
}

void paintHint(HWND window, const Style& style, HDC dc) {
    if (!style.hint.empty() && GetWindowTextLengthW(window) == 0) {
        RECT area{};
        GetClientRect(window, &area);
        fill(dc, area, theme()[Color::Input]);  // Else it would get bolder each time.
        text(dc, style.hint, area, fontOf(window, style.font), theme()[Color::Dim],
             DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    }
}

std::wstring choiceOf(HWND combo, WPARAM item) {
    const LRESULT length = SendMessageW(combo, CB_GETLBTEXTLEN, item, 0);
    if (length == CB_ERR) {
        return {};
    }
    std::wstring text(static_cast<size_t>(length), L'\0');
    SendMessageW(combo, CB_GETLBTEXT, item, reinterpret_cast<LPARAM>(text.data()));
    return text;
}

void paintCombo(HWND window, const Style& style, HDC target) {
    const RECT area = boundsOf(window);
    const Canvas canvas(target, area);
    const UINT dpi = GetDpiForWindow(window);
    paintField(canvas.dc(), area, style, dpi, GetFocus() == window);
    RECT sign = area;
    sign.left = sign.right - theme().px(26, dpi);
    arrow(canvas.dc(), sign, Arrow::Down, theme()[style.hot ? Color::Fg : Color::Dim], dpi);
    RECT label = area;
    label.left += theme().px(8, dpi);
    label.right = sign.left;
    const LRESULT chosen = SendMessageW(window, CB_GETCURSEL, 0, 0);
    text(canvas.dc(),
         chosen == CB_ERR ? style.hint : choiceOf(window, static_cast<WPARAM>(chosen)), label,
         fontOf(window, style.font), theme()[chosen == CB_ERR ? Color::Dim : Color::Fg],
         DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
    if (IsWindowEnabled(window) == FALSE) {
        fade(canvas.dc(), area, theme()[style.surface], kDisabled);
    }
}

void paint(HWND window, const Style& style, HDC dc) {
    switch (style.kind) {
        case Kind::Button:
            paintButton(window, style, dc);
            break;
        case Kind::Check:
            paintCheck(window, style, dc);
            break;
        case Kind::Tile:
            paintTile(window, style, dc);
            break;
        case Kind::Tab:
            paintTab(window, style, dc);
            break;
        case Kind::Combo:
            paintCombo(window, style, dc);
            break;
        case Kind::Edit:
        case Kind::Text:
            break;  // They paint themselves, in the colours from answerControl().
    }
}

void refresh(HWND window, const Style& style) {
    const UINT dpi = GetDpiForWindow(window);
    SendMessageW(window, WM_SETFONT, reinterpret_cast<WPARAM>(theme().font(style.font, dpi)), FALSE);
    if (style.kind == Kind::Combo) {
        // Windows lägger till en egen ram, som förstås inte är lika stor överallt. Så den får mätas, för fan.
        const auto field = static_cast<WPARAM>(-1);
        SendMessageW(window, CB_SETITEMHEIGHT, field, theme().px(21, dpi));
        const LRESULT frame = boundsOf(window).bottom - SendMessageW(window, CB_GETITEMHEIGHT, field, 0);
        SendMessageW(window, CB_SETITEMHEIGHT, field, theme().px(27, dpi) - frame);
        SendMessageW(window, CB_SETITEMHEIGHT, 0, theme().px(26, dpi));
    }
    if (style.kind == Kind::Edit) {
        SendMessageW(window, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
        SetWindowPos(window, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME);
}

LRESULT CALLBACK styledProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR,
                            DWORD_PTR data) {
    Style& style = *reinterpret_cast<Style*>(data);
    const bool isButton = style.kind == Kind::Button || style.kind == Kind::Check ||
                          style.kind == Kind::Tile || style.kind == Kind::Tab;
    const bool ours = isButton || style.kind == Kind::Combo;
    if (message == changedMessage()) {
        refresh(window, style);
        return 0;
    }
    switch (message) {
        case WM_NCDESTROY: {
            const std::unique_ptr<Style> gone(&style);
            RemoveWindowSubclass(window, styledProc, kSubclass);
            return DefSubclassProc(window, message, wParam, lParam);
        }
        case WM_DPICHANGED_AFTERPARENT:
            refresh(window, style);
            break;
        case WM_LBUTTONDOWN:
        case WM_KEYDOWN:
            // The ring of the focus is for the keyboard. A tab that was clicked does without it.
            if (style.kind == Kind::Tab) {
                style.byMouse = message == WM_LBUTTONDOWN;
                InvalidateRect(window, nullptr, FALSE);
            }
            break;
        case WM_PAINT:
            if (ours) {
                PAINTSTRUCT area{};
                const HDC dc = wParam != 0 ? reinterpret_cast<HDC>(wParam) : BeginPaint(window, &area);
                paint(window, style, dc);
                if (wParam == 0) {
                    EndPaint(window, &area);
                }
                return 0;
            }
            if (style.kind == Kind::Edit) {
                const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
                const HDC dc = GetDC(window);
                paintHint(window, style, dc);
                ReleaseDC(window, dc);
                return result;
            }
            break;
        case WM_PRINTCLIENT:
            if (ours) {
                paint(window, style, reinterpret_cast<HDC>(wParam));
                return 0;
            }
            if (style.kind == Kind::Edit) {
                const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
                paintHint(window, style, reinterpret_cast<HDC>(wParam));
                return result;
            }
            break;
        case WM_PRINT:
            if (style.kind == Kind::Edit && (lParam & PRF_NONCLIENT) != 0) {
                // The frame over that of Windows, which has to be asked for too: without it, the inside
                // would be at the wrong place.
                const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
                paintEditFrame(window, style, reinterpret_cast<HDC>(wParam));
                return result;
            }
            break;
        case WM_ERASEBKGND:
            if (ours) {
                return TRUE;
            }
            break;
        case WM_NCCALCSIZE:
            if (style.kind == Kind::Edit) {
                RECT& area = *reinterpret_cast<RECT*>(lParam);
                const UINT dpi = GetDpiForWindow(window);
                const int line = theme().lineHeight(style.font, dpi);
                const int above = std::max<int>(1, (area.bottom - area.top - line) / 2);
                InflateRect(&area, -theme().px(8, dpi), 0);
                area.top += above;
                area.bottom = std::max(area.top, std::min(area.bottom, area.top + line));
                return 0;
            }
            break;
        case WM_NCPAINT:
            if (style.kind == Kind::Edit) {
                const HDC dc = GetWindowDC(window);
                paintEditFrame(window, style, dc);
                ReleaseDC(window, dc);
                return 0;
            }
            break;
        case WM_NCHITTEST:
            if (style.kind == Kind::Edit) {
                return HTCLIENT;  // Also in its frame, so that a click there leads into it.
            }
            break;
        // The control would paint at once for these, förbi WM_PAINT, den fan. So it does not get them.
        case WM_ENABLE:
        case WM_UPDATEUISTATE:
            if (isButton) {
                const LRESULT result = DefWindowProcW(window, message, wParam, lParam);
                InvalidateRect(window, nullptr, FALSE);
                return result;
            }
            RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME);
            break;
        // Windows målar sin egen variant direkt. Måla över skiten.
        case WM_SETTEXT:
        case BM_SETCHECK:
        case BM_SETSTATE:
        case BM_SETSTYLE:
            if (ours) {
                const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
                InvalidateRect(window, nullptr, FALSE);
                return result;
            }
            break;
        case WM_SETFOCUS:
        case WM_KILLFOCUS: {
            style.byMouse = style.byMouse && message == WM_SETFOCUS;
            const LRESULT result = DefSubclassProc(window, message, wParam, lParam);
            RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME);
            return result;
        }
        case WM_MOUSEWHEEL:
            // Den som rullar sidan vill för fan inte råka välja något annat på köpet.
            if (style.kind == Kind::Combo && SendMessageW(window, CB_GETDROPPEDSTATE, 0, 0) == FALSE) {
                return DefWindowProcW(window, message, wParam, lParam);
            }
            break;
        case WM_MOUSEMOVE:
            if (ours && !style.hot) {
                style.hot = true;
                watchPointer(window);
                InvalidateRect(window, nullptr, FALSE);
            }
            break;
        case WM_MOUSELEAVE:
            if (ours) {
                style.hot = false;
                InvalidateRect(window, nullptr, FALSE);
            }
            break;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

void apply(HWND control, Style style) {
    if (Style* const present = styleOf(control)) {
        *present = std::move(style);
        refresh(control, *present);
        return;
    }
    auto data = std::make_unique<Style>(std::move(style));
    if (SetWindowSubclass(control, styledProc, kSubclass, reinterpret_cast<DWORD_PTR>(data.get()))) {
        refresh(control, *data.release());  // Freed with the control.
    }
}

void drawItem(const DRAWITEMSTRUCT& item, const Style& style) {
    if ((item.itemState & ODS_COMBOBOXEDIT) != 0) {
        InvalidateRect(item.hwndItem, nullptr, FALSE);
        return;
    }
    const UINT dpi = GetDpiForWindow(item.hwndItem);
    const bool selected = (item.itemState & ODS_SELECTED) != 0;
    fill(item.hDC, item.rcItem, theme()[selected ? Color::HotBg : Color::Panel]);
    if (item.itemID != static_cast<UINT>(-1)) {
        RECT label = item.rcItem;
        label.left += theme().px(8, dpi);
        text(item.hDC, choiceOf(item.hwndItem, item.itemID), label, fontOf(item.hwndItem, style.font),
             theme()[selected ? Color::SelFg : Color::Fg],
             DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        if (style.lineAbove == static_cast<int>(item.itemID)) {
            fill(item.hDC, {item.rcItem.left, item.rcItem.top, item.rcItem.right, item.rcItem.top + 1},
                 theme()[Color::Line]);
        }
    }
}

LRESULT colorsOf(HDC dc, HWND control) {
    const Style* const style = styleOf(control);
    const bool field = style != nullptr && style->kind == Kind::Edit;
    const Color surface = style == nullptr ? Color::Panel : field ? Color::Input : style->surface;
    SetTextColor(dc, theme()[style == nullptr ? Color::Fg : style->text]);
    SetBkColor(dc, theme()[surface]);
    return reinterpret_cast<LRESULT>(theme().brush(surface));
}

}  // namespace

UINT reflectedDraw() {
    static const UINT message = RegisterWindowMessageW(L"unpauz0r.draw");
    return message;
}

UINT changedMessage() {
    static const UINT message = RegisterWindowMessageW(L"unpauz0r.themeChanged");
    return message;
}

void styleButton(HWND button, ButtonKind kind, Color surface) {
    apply(button, {.kind = Kind::Button,
                   .font = kind == ButtonKind::Small ? FontRole::Small : FontRole::Body,
                   .surface = surface,
                   .button = kind});
}

void styleCheck(HWND button, Color surface) {
    apply(button, {.kind = Kind::Check, .surface = surface, .text = Color::Dim});
}

void stylePicture(HWND button, HICON icon, int size, Color surface) {
    apply(button, {.kind = Kind::Tile, .surface = surface, .hint = textOf(button), .icon = icon, .iconSize = size});
}

void setPicture(HWND button, HICON icon, const std::wstring& text) {
    setText(button, text);
    if (Style* const style = styleOf(button); style != nullptr && (style->icon != icon || style->hint != text)) {
        style->icon = icon;
        style->hint = text;
        InvalidateRect(button, nullptr, FALSE);
    }
}

void styleTile(HWND button, Color surface) {
    apply(button, {.kind = Kind::Tile, .surface = surface});
}

void setTile(HWND button, const std::wstring& name, const std::wstring& detail, bool chosen,
             bool dashed, bool warn) {
    Style* const style = styleOf(button);
    if (style != nullptr &&
        (style->name != name || style->hint != detail || style->chosen != chosen ||
         style->dashed != dashed || style->warn != warn)) {
        style->name = name;
        style->hint = detail;
        style->chosen = chosen;
        style->dashed = dashed;
        style->warn = warn;
        InvalidateRect(button, nullptr, FALSE);
    }
}

void styleTab(HWND button) { apply(button, {.kind = Kind::Tab, .surface = Color::Panel}); }

void setChosen(HWND tab, bool chosen) {
    Style* const style = styleOf(tab);
    if (style != nullptr && style->chosen != chosen) {
        style->chosen = chosen;
        InvalidateRect(tab, nullptr, FALSE);
    }
}

void styleEdit(HWND edit, const std::wstring& hint, Color surface) {
    apply(edit, {.kind = Kind::Edit, .surface = surface, .hint = hint});
    if (!hint.empty()) {
        setName(edit, hint);
    }
}

void styleCombo(HWND combo, Color surface) {
    apply(combo, {.kind = Kind::Combo, .surface = surface});
}

void styleRadio(HWND button, Color surface) {
    apply(button, {.kind = Kind::Check, .surface = surface, .text = Color::Dim, .round = true});
    SendMessageW(button, BM_SETDONTCLICK, TRUE, 0);
}

void keepReachable(std::span<const HWND> radios) {
    const auto canStop = [](HWND radio) { return IsWindowEnabled(radio) != FALSE; };
    auto stop = std::ranges::find_if(radios, [&](HWND radio) {
        return canStop(radio) && SendMessageW(radio, BM_GETCHECK, 0, 0) == BST_CHECKED;
    });
    if (stop == radios.end()) {
        stop = std::ranges::find_if(radios, canStop);
    }
    for (auto radio = radios.begin(); radio != radios.end(); ++radio) {
        const LONG_PTR style = GetWindowLongPtrW(*radio, GWL_STYLE);
        const LONG_PTR wanted = radio == stop ? style | WS_TABSTOP : style & ~WS_TABSTOP;
        if (wanted != style) {
            SetWindowLongPtrW(*radio, GWL_STYLE, wanted);
        }
    }
}

void setComboHint(HWND combo, const std::wstring& hint) {
    if (Style* const style = styleOf(combo); style != nullptr && style->hint != hint) {
        style->hint = hint;
        InvalidateRect(combo, nullptr, FALSE);
    }
}

void setComboLine(HWND combo, int above) {
    if (Style* const style = styleOf(combo)) {
        style->lineAbove = above;
    }
}

void styleText(HWND label, FontRole font, Color text, Color surface) {
    apply(label, {.kind = Kind::Text, .font = font, .surface = surface, .text = text});
}

std::wstring textOf(HWND window) {
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(window)), L'\0');
    GetWindowTextW(window, text.data(), static_cast<int>(text.size()) + 1);
    return text;
}

void setText(HWND control, const std::wstring& text) {
    if (textOf(control) != text) {
        SetWindowTextW(control, text.c_str());
    }
}

bool dialogKey(HWND window, MSG& message) {
    if (message.message == WM_CHAR) {
        return false;
    }
    constexpr LRESULT kPushButton = DLGC_DEFPUSHBUTTON | DLGC_UNDEFPUSHBUTTON;
    if (message.message == WM_KEYDOWN && message.wParam == VK_RETURN &&
        (SendMessageW(message.hwnd, WM_GETDLGCODE, 0, 0) & kPushButton) != 0) {
        constexpr LPARAM kRepeated = 1 << 30;
        if ((message.lParam & kRepeated) == 0) {
            SendMessageW(message.hwnd, BM_CLICK, 0, 0);
        }
        return true;
    }
    return IsDialogMessageW(window, &message) != FALSE;
}

void setTextColor(HWND label, Color text) {
    Style* const style = styleOf(label);
    if (style != nullptr && style->text != text) {
        style->text = text;
        InvalidateRect(label, nullptr, TRUE);
    }
}

void setName(HWND control, const std::wstring& name) {
    IAccPropServices* services = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_AccPropServices, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&services)))) {
        services->SetHwndPropStr(control, static_cast<DWORD>(OBJID_CLIENT), CHILDID_SELF,
                                 PROPID_ACC_NAME, name.c_str());
        services->Release();
    }
}

std::optional<LRESULT> answerControl(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX:
        case WM_CTLCOLORBTN:
            return colorsOf(reinterpret_cast<HDC>(wParam), reinterpret_cast<HWND>(lParam));
        case WM_DRAWITEM: {
            const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
            const Style* const style = item.CtlType == ODT_COMBOBOX ? styleOf(item.hwndItem) : nullptr;
            if (style != nullptr) {
                drawItem(item, *style);
                return TRUE;
            }
            if (item.CtlType == ODT_LISTBOX) {
                return SendMessageW(item.hwndItem, reflectedDraw(), 0, lParam);
            }
            break;
        }
    }
    return std::nullopt;
}

void themeChanged(HWND root) {
    EnumChildWindows(
        root,
        [](HWND child, LPARAM) -> BOOL {
            SendMessageW(child, changedMessage(), 0, 0);
            return TRUE;
        },
        0);
    RedrawWindow(root, nullptr, nullptr,
                 RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

Tips::~Tips() {
    if (window_ != nullptr) {
        DestroyWindow(window_);
    }
}

void Tips::create(HWND owner) {
    window_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX,
                              CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, owner,
                              nullptr, GetModuleHandleW(nullptr), nullptr);
    refresh();
}

void Tips::refresh() {
    const UINT dpi = GetDpiForWindow(GetWindow(window_, GW_OWNER));
    SetWindowTheme(window_, L"", L"");  // That of Windows has colors of its own.
    SendMessageW(window_, WM_SETFONT, reinterpret_cast<WPARAM>(theme().font(FontRole::Small, dpi)), 0);
    SendMessageW(window_, TTM_SETTIPBKCOLOR, theme()[Color::Panel], 0);
    SendMessageW(window_, TTM_SETTIPTEXTCOLOR, theme()[Color::Fg], 0);
    SendMessageW(window_, TTM_SETMAXTIPWIDTH, 0, theme().px(600, dpi));
    RECT margin{theme().px(8, dpi), theme().px(4, dpi), theme().px(8, dpi), theme().px(4, dpi)};
    SendMessageW(window_, TTM_SETMARGIN, 0, reinterpret_cast<LPARAM>(&margin));
}

void Tips::set(HWND control, const std::wstring& text) {
    const auto [entry, isNew] = texts_.try_emplace(control);
    if (!isNew && entry->second == text) {
        return;
    }
    entry->second = text;
    TOOLINFOW tool{};
    tool.cbSize = sizeof(tool);
    tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    tool.hwnd = GetParent(control);
    tool.uId = reinterpret_cast<UINT_PTR>(control);
    tool.lpszText = entry->second.data();
    SendMessageW(window_, isNew ? TTM_ADDTOOLW : TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&tool));
}

void Tips::remove(HWND control) {
    if (texts_.erase(control) != 0) {
        TOOLINFOW tool{};
        tool.cbSize = sizeof(tool);
        tool.hwnd = GetParent(control);
        tool.uId = reinterpret_cast<UINT_PTR>(control);
        SendMessageW(window_, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
    }
}

Mover::~Mover() {
    if (all_ != nullptr) {
        EndDeferWindowPos(all_);
    }
}

void Mover::move(HWND control, const RECT& area, UINT flags) {
    flags |= SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS;
    const int width = area.right - area.left;
    const int height = area.bottom - area.top;
    if (all_ != nullptr) {
        all_ = DeferWindowPos(all_, control, nullptr, area.left, area.top, width, height, flags);
    }
    if (all_ == nullptr) {  // Too little memory for it, so none of them has moved.
        SetWindowPos(control, nullptr, area.left, area.top, width, height, flags);
    }
}

}  // namespace gz
