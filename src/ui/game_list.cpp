#include "ui/game_list.h"

#include "ui/paint.h"

#include <windowsx.h>

#include <commctrl.h>

#include <algorithm>
#include <numeric>
#include <utility>

namespace gz {
namespace {

constexpr UINT_PTR kSubclass = 0x676C;

// At 96 DPI.
constexpr int kRow = 50;
constexpr int kGroup = 20;
constexpr int kAbove = 10;  // A group that is not the first.
constexpr int kBelow = 4;
constexpr int kIcon = 32;
constexpr int kEdge = 12;

std::wstring spoken(const GameListRow& row) {
    if (row.isGroup) {
        return row.text + L", " + std::to_wstring(row.count) + (row.count == 1 ? L" game" : L" games") +
               (row.folded ? L", folded" : L"");
    }
    return row.word.text.empty() ? row.text : row.text + L", " + row.word.text;
}

}  // namespace

GameList::~GameList() {
    if (window_ != nullptr) {
        DestroyWindow(window_);
    }
}

void GameList::create(HWND parent, int id, int scrollId, std::function<void(int)> fold) {
    fold_ = std::move(fold);
    window_ = CreateWindowExW(0, WC_LISTBOXW, L"",
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | LBS_NOTIFY | LBS_HASSTRINGS |
                                  LBS_OWNERDRAWVARIABLE | LBS_NOINTEGRALHEIGHT,
                              0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                              GetModuleHandleW(nullptr), nullptr);
    SetWindowSubclass(window_, proc, kSubclass, reinterpret_cast<DWORD_PTR>(this));
    setName(window_, L"games");
    tips_.create(parent);
    bar_.create(parent, scrollId, Color::Panel, [this](int pixels) { scrollTo(pixels); });
    refresh();
}

void GameList::move(const RECT& area) {
    // The bar is in the margin beside the list, so that rows are as wide with it as without.
    MoveWindow(window_, area.left, area.top, area.right - area.left, area.bottom - area.top, TRUE);
    MoveWindow(bar_.window(), area.right, area.top, Theme::px(8, GetDpiForWindow(window_)),
               area.bottom - area.top, TRUE);
    updateScroll();
}

int GameList::heightOf(size_t index) const {
    const UINT dpi = GetDpiForWindow(window_);
    if (!rows_[index].isGroup) {
        return Theme::px(kRow, dpi);
    }
    return Theme::px((index == 0 ? 0 : kAbove) + kGroup + kBelow, dpi);
}

void GameList::refresh() {
    SendMessageW(window_, WM_SETFONT,
                 reinterpret_cast<WPARAM>(theme().font(FontRole::Body, GetDpiForWindow(window_))),
                 FALSE);
    for (size_t i = 0; i < rows_.size(); ++i) {
        SendMessageW(window_, LB_SETITEMHEIGHT, i, heightOf(i));
    }
    InvalidateRect(window_, nullptr, TRUE);
    updateScroll();
}

void GameList::set(std::vector<GameListRow> rows, const std::wstring& whyEmpty) {
    if (whyEmpty != whyEmpty_) {
        whyEmpty_ = whyEmpty;
        InvalidateRect(window_, nullptr, TRUE);
    }
    if (rows == rows_) {
        return;
    }
    const auto isSame = [](const GameListRow& a, const GameListRow& b) {
        return a.isGroup == b.isGroup && a.group == b.group && a.key == b.key;
    };
    // Scans come all the time. En lista som blinkar varje jävla gång står ingen ut med, so only the rows
    // with something new are painted.
    if (std::ranges::equal(rows, rows_, isSame)) {
        const std::vector<GameListRow> before = std::exchange(rows_, std::move(rows));
        for (size_t i = 0; i < rows_.size(); ++i) {
            if (rows_[i] == before[i]) {
                continue;
            }
            if (spoken(rows_[i]) == spoken(before[i])) {
                RECT area{};
                SendMessageW(window_, LB_GETITEMRECT, i, reinterpret_cast<LPARAM>(&area));
                InvalidateRect(window_, &area, FALSE);
                continue;
            }
            // En listruta kan inte byta text på en rad. Raden måste ut och in igen, hur jävla dumt det än är.
            const LRESULT selected = SendMessageW(window_, LB_GETCURSEL, 0, 0);
            const LRESULT top = SendMessageW(window_, LB_GETTOPINDEX, 0, 0);
            SendMessageW(window_, WM_SETREDRAW, FALSE, 0);
            SendMessageW(window_, LB_DELETESTRING, i, 0);
            SendMessageW(window_, LB_INSERTSTRING, i, reinterpret_cast<LPARAM>(spoken(rows_[i]).c_str()));
            SendMessageW(window_, LB_SETITEMHEIGHT, i, heightOf(i));
            SendMessageW(window_, LB_SETCURSEL, static_cast<WPARAM>(selected), 0);
            SendMessageW(window_, LB_SETTOPINDEX, static_cast<WPARAM>(top), 0);
            SendMessageW(window_, WM_SETREDRAW, TRUE, 0);
            InvalidateRect(window_, nullptr, FALSE);
        }
        return;
    }

    const auto indexIn = [&isSame](const std::vector<GameListRow>& list, const GameListRow& row) {
        auto at = std::ranges::find_if(list, [&](const GameListRow& r) { return isSame(r, row); });
        if (at == list.end() && !row.isGroup) {  // It may have moved to another group.
            at = std::ranges::find_if(
                list, [&](const GameListRow& r) { return !r.isGroup && r.key == row.key; });
        }
        return at == list.end() ? -1 : static_cast<int>(at - list.begin());
    };
    const auto selected = static_cast<int>(SendMessageW(window_, LB_GETCURSEL, 0, 0));
    const auto top = static_cast<int>(SendMessageW(window_, LB_GETTOPINDEX, 0, 0));
    const std::vector<GameListRow> before = std::exchange(rows_, std::move(rows));
    int nowSelected = -1;
    int nowTop = 0;
    if (selected >= 0 && selected < static_cast<int>(before.size())) {
        nowSelected = indexIn(rows_, before[static_cast<size_t>(selected)]);
    }
    const auto isNearTop = [this](int index) {
        RECT area{};
        GetClientRect(window_, &area);
        int below = 0;
        for (int i = 0; i <= index; ++i) {
            below += heightOf(static_cast<size_t>(i));
        }
        return below <= area.bottom;
    };
    if (top == 0 && isNearTop(nowSelected)) {
        nowTop = 0;  // So that a game that starts is not hidden above.
    } else if (nowSelected >= 0 && selected >= top) {
        // The selected game stays at its place in the window, else the first one that is still there.
        nowTop = std::max(0, nowSelected - (selected - top));
    } else {
        for (size_t i = static_cast<size_t>(std::max(0, top)); i < before.size(); ++i) {
            if (const int at = indexIn(rows_, before[i]); at >= 0) {
                nowTop = at;
                break;
            }
        }
    }

    SendMessageW(window_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(window_, LB_RESETCONTENT, 0, 0);
    for (size_t i = 0; i < rows_.size(); ++i) {
        SendMessageW(window_, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(spoken(rows_[i]).c_str()));
        SendMessageW(window_, LB_SETITEMHEIGHT, i, heightOf(i));
    }
    SendMessageW(window_, LB_SETCURSEL, static_cast<WPARAM>(nowSelected), 0);
    SendMessageW(window_, LB_SETTOPINDEX, static_cast<WPARAM>(nowTop), 0);
    SendMessageW(window_, WM_SETREDRAW, TRUE, 0);
    hot_ = -1;
    InvalidateRect(window_, nullptr, TRUE);
    updateScroll();
}

void GameList::select(const std::wstring& key) {
    const auto row = std::ranges::find_if(
        rows_, [&key](const GameListRow& r) { return !r.isGroup && r.key == key; });
    selectIndex(row == rows_.end() ? -1 : static_cast<int>(row - rows_.begin()), false);
}

std::wstring GameList::selected() const {
    const LRESULT index = SendMessageW(window_, LB_GETCURSEL, 0, 0);
    return index < 0 || index >= static_cast<LRESULT>(rows_.size())
               ? std::wstring()
               : rows_[static_cast<size_t>(index)].key;
}

bool GameList::isAtGroup() const {
    const LRESULT index = SendMessageW(window_, LB_GETCURSEL, 0, 0);
    return index >= 0 && index < static_cast<LRESULT>(rows_.size()) &&
           rows_[static_cast<size_t>(index)].isGroup;
}

void GameList::selectIndex(int index, bool byUser) {
    if (index != static_cast<int>(SendMessageW(window_, LB_GETCURSEL, 0, 0))) {
        SendMessageW(window_, LB_SETCURSEL, static_cast<WPARAM>(index), 0);
        updateScroll();
        if (byUser) {
            SendMessageW(GetParent(window_), WM_COMMAND,
                         MAKEWPARAM(GetDlgCtrlID(window_), LBN_SELCHANGE),
                         reinterpret_cast<LPARAM>(window_));
        }
    }
}

void GameList::show(bool visible) {
    visible_ = visible;
    ShowWindow(window_, visible ? SW_SHOWNA : SW_HIDE);
    updateScroll();
}

void GameList::updateScroll() {
    RECT area{};
    GetClientRect(window_, &area);
    const auto top = static_cast<size_t>(std::max<LRESULT>(0, SendMessageW(window_, LB_GETTOPINDEX, 0, 0)));
    int range = 0;
    int above = 0;
    for (size_t i = 0; i < rows_.size(); ++i) {
        above = i == top ? range : above;
        range += heightOf(i);
    }
    bar_.set(range, area.bottom, above);
    ShowWindow(bar_.window(), visible_ && bar_.isNeeded() ? SW_SHOWNA : SW_HIDE);
}

void GameList::scrollTo(int pixels) {
    size_t index = 0;
    for (int above = 0; index + 1 < rows_.size(); ++index) {
        above += heightOf(index);
        if (above > pixels) {
            break;
        }
    }
    SendMessageW(window_, LB_SETTOPINDEX, index, 0);
}

int GameList::itemAt(LPARAM point) const {
    const LRESULT found = SendMessageW(window_, LB_ITEMFROMPOINT, 0, point);
    const int index = LOWORD(found);
    if (HIWORD(found) != 0 || index >= static_cast<int>(rows_.size())) {
        return -1;
    }
    RECT area{};
    SendMessageW(window_, LB_GETITEMRECT, static_cast<WPARAM>(index), reinterpret_cast<LPARAM>(&area));
    const POINT at{GET_X_LPARAM(point), GET_Y_LPARAM(point)};
    return PtInRect(&area, at) ? index : -1;
}

void GameList::setHot(int index) {
    if (index == hot_) {
        return;
    }
    for (const int changed : {hot_, index}) {
        if (changed >= 0) {
            RECT area{};
            SendMessageW(window_, LB_GETITEMRECT, static_cast<WPARAM>(changed),
                         reinterpret_cast<LPARAM>(&area));
            InvalidateRect(window_, &area, FALSE);
        }
    }
    hot_ = index;
    std::wstring tip;
    if (index >= 0 && !rows_[static_cast<size_t>(index)].isGroup) {
        const auto row = static_cast<size_t>(index);
        const RECT name = nameArea(row);
        const HFONT font = theme().font(FontRole::Body, GetDpiForWindow(window_));
        tip = textSize(rows_[row].text, font).cx > name.right - name.left ? rows_[row].text : L"";
    }
    tips_.set(window_, tip);
}

RECT GameList::nameArea(size_t) const {
    const UINT dpi = GetDpiForWindow(window_);
    RECT area{};
    GetClientRect(window_, &area);
    const LONG left = theme().px(kEdge + kIcon + kEdge, dpi);
    return {left, 0, std::max(left, area.right - theme().px(kEdge, dpi)), 0};
}

bool GameList::moveSideways(bool right) {
    const auto index = static_cast<int>(SendMessageW(window_, LB_GETCURSEL, 0, 0));
    if (index < 0 || index >= static_cast<int>(rows_.size())) {
        return false;
    }
    const GameListRow& row = rows_[static_cast<size_t>(index)];
    if (row.isGroup) {
        if (row.folded == right && fold_) {
            fold_(row.group);
        }
    } else if (!right) {
        const auto group = std::ranges::find_if(
            rows_, [&row](const GameListRow& r) { return r.isGroup && r.group == row.group; });
        if (group != rows_.end()) {
            selectIndex(static_cast<int>(group - rows_.begin()), true);
        }
    }
    return true;
}

LRESULT CALLBACK GameList::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR,
                                DWORD_PTR data) {
    auto* const list = reinterpret_cast<GameList*>(data);
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, proc, kSubclass);
        list->window_ = nullptr;
        return DefSubclassProc(window, message, wParam, lParam);
    }
    return list->handle(message, wParam, lParam);
}

LRESULT GameList::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == reflectedDraw()) {
        draw(*reinterpret_cast<const DRAWITEMSTRUCT*>(lParam));
        return TRUE;
    }
    if (message == changedMessage() || message == WM_DPICHANGED_AFTERPARENT) {
        refresh();
        return 0;
    }
    switch (message) {
        case WM_SIZE: {
            // Windows would only paint what is new, and leave the old edges of the rows.
            const LRESULT result = DefSubclassProc(window_, message, wParam, lParam);
            InvalidateRect(window_, nullptr, TRUE);
            return result;
        }
        case WM_ERASEBKGND: {
            RECT area{};
            GetClientRect(window_, &area);
            if (!rows_.empty()) {
                RECT last{};
                SendMessageW(window_, LB_GETITEMRECT, rows_.size() - 1, reinterpret_cast<LPARAM>(&last));
                area.top = std::clamp(last.bottom, area.top, area.bottom);
            }
            fill(reinterpret_cast<HDC>(wParam), area, theme()[Color::Panel]);
            return TRUE;
        }
        case WM_PAINT: {
            const LRESULT result = DefSubclassProc(window_, message, wParam, lParam);
            if (rows_.empty() && !whyEmpty_.empty()) {
                // After Windows, which paints the background itself.
                const HDC own = wParam == 0 ? GetDC(window_) : nullptr;
                const UINT dpi = GetDpiForWindow(window_);
                RECT area{};
                GetClientRect(window_, &area);
                area.top += Theme::px(12, dpi);
                text(own != nullptr ? own : reinterpret_cast<HDC>(wParam), whyEmpty_, area,
                     theme().font(FontRole::Body, dpi), theme()[Color::Dim],
                     DT_CENTER | DT_SINGLELINE | DT_NOPREFIX);
                if (own != nullptr) {
                    ReleaseDC(window_, own);
                }
            }
            return result;
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK: {
            const int index = itemAt(lParam);
            if (index >= 0 && rows_[static_cast<size_t>(index)].isGroup) {
                SetFocus(window_);
                if (fold_) {
                    fold_(rows_[static_cast<size_t>(index)].group);
                }
                return 0;
            }
            if (index < 0) {
                SetFocus(window_);
                return 0;  // Windows would take the last row.
            }
            break;
        }
        case WM_KEYDOWN: {
            if ((wParam == VK_LEFT || wParam == VK_RIGHT) && moveSideways(wParam == VK_RIGHT)) {
                return 0;
            }
            if (wParam == VK_SPACE) {
                const LRESULT index = SendMessageW(window_, LB_GETCURSEL, 0, 0);
                if (index >= 0 && rows_[static_cast<size_t>(index)].isGroup && fold_) {
                    fold_(rows_[static_cast<size_t>(index)].group);
                }
                return 0;
            }
            const LRESULT result = DefSubclassProc(window_, message, wParam, lParam);
            updateScroll();
            return result;
        }
        case WM_MOUSEWHEEL: {
            UINT lines = 3;
            SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
            // A fine wheel sends less than a whole step at a time. The rest is kept for the next one.
            wheel_ += GET_WHEEL_DELTA_WPARAM(wParam) * static_cast<int>(std::min(lines, 20u));
            const int steps = wheel_ / WHEEL_DELTA;
            wheel_ -= steps * WHEEL_DELTA;
            const auto top = static_cast<int>(SendMessageW(window_, LB_GETTOPINDEX, 0, 0));
            SendMessageW(window_, LB_SETTOPINDEX, static_cast<WPARAM>(std::max(0, top - steps)), 0);
            updateScroll();
            return 0;
        }
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT track{};
            track.cbSize = sizeof(track);
            track.dwFlags = TME_LEAVE;
            track.hwndTrack = window_;
            TrackMouseEvent(&track);
            setHot(itemAt(lParam));
            break;
        }
        case WM_MOUSELEAVE:
            setHot(-1);
            break;
        case WM_SETFOCUS:
        case WM_KILLFOCUS: {
            const LRESULT result = DefSubclassProc(window_, message, wParam, lParam);
            InvalidateRect(window_, nullptr, FALSE);
            return result;
        }
    }
    return DefSubclassProc(window_, message, wParam, lParam);
}

void GameList::draw(const DRAWITEMSTRUCT& item) const {
    if (item.itemID >= rows_.size()) {
        return;
    }
    const GameListRow& row = rows_[item.itemID];
    const UINT dpi = item.hDC != nullptr ? GetDpiForWindow(window_) : 96;
    const auto px = [dpi](int size) { return Theme::px(size, dpi); };
    const Canvas canvas(item.hDC, item.rcItem);
    const HDC dc = canvas.dc();
    fill(dc, item.rcItem, theme()[Color::Panel]);
    const bool selected = (item.itemState & ODS_SELECTED) != 0;
    const bool focused = selected && GetFocus() == window_;
    constexpr UINT kFormat = DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS;

    if (row.isGroup) {
        RECT bar = item.rcItem;
        bar.bottom -= px(kBelow);
        bar.top = bar.bottom - px(kGroup);
        if (focused) {
            roundBox(dc, bar, px(5), theme()[Color::Panel], theme()[Color::Acc], 1);
        }
        const RECT sign{bar.left + px(5), bar.top, bar.left + px(13), bar.bottom};
        arrow(dc, sign, row.folded ? Arrow::Right : Arrow::Down, theme()[Color::Dim], dpi);
        const HFONT quiet = theme().font(FontRole::Small, dpi);
        const RECT label{bar.left + px(20), bar.top, bar.right - px(40), bar.bottom};
        text(dc, row.text, label, quiet, theme()[colorOf(row.word.tone)], kFormat);
        const RECT count{bar.right - px(40), bar.top, bar.right - px(6), bar.bottom};
        text(dc, std::to_wstring(row.count), count, quiet, theme()[Color::Dim], kFormat | DT_RIGHT);
        return;
    }

    // All games of a group are in one box, of which each row paints its part.
    const bool first = item.itemID == 0 || rows_[item.itemID - 1].isGroup;
    const bool last = item.itemID + 1 == rows_.size() || rows_[item.itemID + 1].isGroup;
    RECT box = item.rcItem;
    box.top -= first ? 0 : px(20);
    box.bottom += last ? 0 : px(20);
    const Color inside = selected                                     ? Color::RowSel
                         : hot_ == static_cast<int>(item.itemID) ? Color::RowHover
                                                                      : Color::Bg;
    roundBox(dc, box, px(6), theme()[inside], theme()[Color::Line], 1);
    if (!last) {
        fill(dc, {item.rcItem.left, item.rcItem.bottom - 1, item.rcItem.right, item.rcItem.bottom},
             theme()[Color::Line]);
    }
    if (selected && !theme().isContrast()) {
        fill(dc, {item.rcItem.left + 1, item.rcItem.top + 1, item.rcItem.left + 1 + px(3),
                  item.rcItem.bottom - 1},
             theme()[Color::Acc]);
    }
    if (focused) {
        RECT ring = item.rcItem;
        InflateRect(&ring, -1, -1);
        outline(dc, ring, theme()[Color::Acc]);
    }

    const int middle = (item.rcItem.top + item.rcItem.bottom) / 2;
    const int size = px(kIcon);
    if (row.icon != nullptr) {
        DrawIconEx(dc, item.rcItem.left + px(kEdge), middle - size / 2, row.icon, size, size, 0,
                   nullptr, DI_NORMAL);
    }
    // On what is selected, dim text would be hard to read. In high contrast that goes for all text.
    const bool plain = selected && (row.word.tone == Tone::Dim || theme().isContrast());
    RECT line = nameArea(item.itemID);
    OffsetRect(&line, item.rcItem.left, 0);
    const int nameHeight = theme().lineHeight(FontRole::Body, dpi);
    const int wordHeight = row.word.text.empty() ? 0 : theme().lineHeight(FontRole::Small, dpi) + px(1);
    line.top = middle - (nameHeight + wordHeight) / 2;
    line.bottom = line.top + nameHeight;
    text(dc, row.text, line, theme().font(FontRole::Body, dpi),
         theme()[selected ? Color::SelFg : Color::Fg], kFormat);
    line.top = line.bottom + px(1);
    line.bottom = line.top + wordHeight;
    text(dc, row.word.text, line, theme().font(FontRole::Small, dpi),
         theme()[plain ? Color::SelFg : colorOf(row.word.tone)], kFormat);
}

}  // namespace gz
