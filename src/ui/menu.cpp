#include "ui/menu.h"

#include "ui/paint.h"

#include <commctrl.h>
#include <shellscalingapi.h>

#include <algorithm>

namespace gz {
namespace {

constexpr UINT_PTR kSubclass = 0x676D;

struct Shown {
    const std::vector<MenuItem>& items;
    HMENU menu;
    UINT dpi;
};

wchar_t inCapitals(wchar_t letter) {
    return static_cast<wchar_t>(
        reinterpret_cast<UINT_PTR>(CharUpperW(reinterpret_cast<LPWSTR>(static_cast<UINT_PTR>(letter)))));
}

std::wstring plain(const std::wstring& text) {
    std::wstring result;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == L'&' && i + 1 < text.size()) {
            ++i;
        }
        result += text[i];
    }
    return result;
}

void measure(const Shown& shown, MEASUREITEMSTRUCT& size) {
    const MenuItem& item = shown.items[size.itemData];
    const auto px = [&](int pixels) { return Theme::px(pixels, shown.dpi); };
    if (item.id == 0) {
        size.itemHeight = static_cast<UINT>(px(4) + 1 + px(4));
        return;
    }
    const HFONT font = theme().font(FontRole::Body, shown.dpi);
    size.itemWidth = static_cast<UINT>(textSize(plain(item.text), font).cx + 2 * px(10) +
                                       (item.checked ? px(16 + 14) : 0));
    size.itemHeight =
        static_cast<UINT>(theme().lineHeight(FontRole::Body, shown.dpi) + 2 * px(4));
}

void draw(const Shown& shown, const DRAWITEMSTRUCT& draw) {
    const MenuItem& item = shown.items[draw.itemData];
    const auto px = [&](int pixels) { return Theme::px(pixels, shown.dpi); };
    const Canvas canvas(draw.hDC, draw.rcItem);
    const HDC dc = canvas.dc();
    const RECT& all = draw.rcItem;
    const bool hot = item.enabled && (draw.itemState & ODS_SELECTED) != 0;
    fill(dc, all, theme()[hot ? Color::HotBg : Color::Panel]);
    if (item.id == 0) {
        fill(dc, {all.left, all.top + px(4), all.right, all.top + px(4) + 1}, theme()[Color::Line]);
        return;
    }
    const HFONT font = theme().font(FontRole::Body, shown.dpi);
    const RECT inside{all.left + px(10), all.top, all.right - px(10), all.bottom};
    const UINT keys = (draw.itemState & ODS_NOACCEL) != 0 ? DT_HIDEPREFIX : 0u;
    text(dc, item.text, inside, font, theme()[hot ? Color::SelFg : Color::Fg],
         DT_VCENTER | DT_SINGLELINE | keys);
    if (item.checked) {
        const int left = inside.left + textSize(plain(item.text), font).cx + px(16);
        const int top = (all.top + all.bottom - px(14)) / 2;
        checkMark(dc, {left, top, left + px(14), top + px(14)}, theme()[Color::Acc], shown.dpi);
    }
    if (!item.enabled) {
        fade(dc, all, theme()[Color::Panel], 0.5);
    }
}

LRESULT CALLBACK ownerProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR,
                           DWORD_PTR data) {
    const Shown& shown = *reinterpret_cast<const Shown*>(data);
    if (message == WM_MEASUREITEM) {
        auto& size = *reinterpret_cast<MEASUREITEMSTRUCT*>(lParam);
        if (size.CtlType == ODT_MENU && size.itemData < shown.items.size()) {
            measure(shown, size);
            return TRUE;
        }
    } else if (message == WM_DRAWITEM) {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (item.CtlType == ODT_MENU && item.itemData < shown.items.size()) {
            draw(shown, item);
            return TRUE;
        }
    } else if (message == WM_MENUCHAR && reinterpret_cast<HMENU>(lParam) == shown.menu) {
        // Windows does not look for the keys of items that others paint.
        const wchar_t key = inCapitals(static_cast<wchar_t>(LOWORD(wParam)));
        const auto item = std::ranges::find_if(shown.items, [key](const MenuItem& candidate) {
            return candidate.enabled && accessKey(candidate.text) == key;
        });
        if (item != shown.items.end()) {
            return MAKELRESULT(item - shown.items.begin(), MNC_EXECUTE);
        }
    }
    return DefSubclassProc(window, message, wParam, lParam);
}

}  // namespace

wchar_t accessKey(const std::wstring& text) {
    for (size_t i = 0; i + 1 < text.size(); ++i) {
        if (text[i] == L'&') {
            if (text[i + 1] != L'&') {
                return inCapitals(text[i + 1]);
            }
            ++i;
        }
    }
    return 0;
}

int showMenu(HWND owner, const RECT& around, const std::vector<MenuItem>& items, MenuPlace place) {
    const HMENU menu = CreatePopupMenu();
    if (menu == nullptr) {
        return 0;
    }
    const POINT corner{around.right, around.bottom};
    UINT dpi = USER_DEFAULT_SCREEN_DPI;
    UINT same = 0;
    GetDpiForMonitor(MonitorFromPoint(corner, MONITOR_DEFAULTTONEAREST), MDT_EFFECTIVE_DPI, &dpi, &same);
    for (size_t i = 0; i < items.size(); ++i) {
        MENUITEMINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = MIIM_FTYPE | MIIM_ID | MIIM_STATE | MIIM_DATA | MIIM_STRING;
        info.fType = MFT_OWNERDRAW | (items[i].id == 0 ? MFT_SEPARATOR : 0u);
        info.fState = (items[i].enabled ? MFS_ENABLED : MFS_DISABLED) |
                      (items[i].checked ? MFS_CHECKED : MFS_UNCHECKED);
        info.wID = static_cast<UINT>(items[i].id);
        info.dwItemData = i;
        std::wstring text = items[i].text;
        info.dwTypeData = text.data();
        InsertMenuItemW(menu, static_cast<UINT>(i), TRUE, &info);
    }
    MENUINFO look{};
    look.cbSize = sizeof(look);
    look.fMask = MIM_BACKGROUND | MIM_STYLE;
    look.dwStyle = MNS_NOCHECK;
    look.hbrBack = theme().brush(Color::Panel);
    SetMenuInfo(menu, &look);

    Shown shown{items, menu, dpi};
    SetWindowSubclass(owner, ownerProc, kSubclass, reinterpret_cast<DWORD_PTR>(&shown));
    TPMPARAMS keepFree{sizeof(keepFree), around};
    BOOL chosen = 0;
    if (place == MenuPlace::Below) {
        chosen = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTALIGN | TPM_TOPALIGN, corner.x,
                                  corner.y + Theme::px(3, dpi), owner, &keepFree);
    } else {
        const UINT align =
            GetSystemMetrics(SM_MENUDROPALIGNMENT) != 0 ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
        chosen = TrackPopupMenuEx(menu, align | TPM_BOTTOMALIGN | TPM_RETURNCMD, around.left,
                                  around.top, owner, nullptr);
    }
    RemoveWindowSubclass(owner, ownerProc, kSubclass);
    DestroyMenu(menu);
    return chosen;
}

}  // namespace gz
