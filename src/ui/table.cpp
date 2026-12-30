#include "ui/table.h"

#include "ui/paint.h"

#include <windowsx.h>

#include <commctrl.h>

#include <algorithm>
#include <utility>

namespace gz {
namespace {

constexpr UINT_PTR kSubclass = 0x6774;

std::wstring spoken(const TableRow& row, TableKind kind) {
    std::wstring text = row.name;
    for (const std::wstring& part : {row.second, row.third}) {
        text += part.empty() ? L"" : L", " + part;
    }
    return text + (kind == TableKind::Checks && row.checked ? L", picked" : L"");
}

}  // namespace

Table::~Table() {
    if (window_ != nullptr) {
        DestroyWindow(window_);
    }
}

void Table::create(HWND parent, int id, int scrollId, TableKind kind,
                   std::function<void(size_t)> toggle, std::function<void(size_t)> remove) {
    kind_ = kind;
    toggle_ = std::move(toggle);
    remove_ = std::move(remove);
    window_ = CreateWindowExW(0, WC_LISTBOXW, L"",
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | LBS_NOTIFY | LBS_HASSTRINGS |
                                  LBS_OWNERDRAWFIXED | LBS_NOINTEGRALHEIGHT,
                              0, 0, 0, 0, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                              GetModuleHandleW(nullptr), nullptr);
    SetWindowSubclass(window_, proc, kSubclass, reinterpret_cast<DWORD_PTR>(this));
    tips_.create(parent);
    bar_.create(parent, scrollId, Color::Bg, [this](int pixels) {
        const int row = rowHeight();
        SendMessageW(window_, LB_SETTOPINDEX, static_cast<WPARAM>((pixels + row / 2) / row), 0);
    });
    refresh();
}

void Table::move(const RECT& area) {
    // Places have nothing at the right that has to stay in line with a head.
    const bool fits = kind_ == TableKind::Places &&
                      static_cast<int>(rows_.size()) * rowHeight() <= area.bottom - area.top;
    const int wide = fits ? 0 : Theme::px(ScrollBar::kWidth, GetDpiForWindow(window_));
    MoveWindow(window_, area.left, area.top, area.right - area.left - wide, area.bottom - area.top,
               TRUE);
    MoveWindow(bar_.window(), area.right - wide, area.top, wide, area.bottom - area.top, TRUE);
    updateScroll();
}

void Table::refresh() {
    const UINT dpi = GetDpiForWindow(window_);
    SendMessageW(window_, WM_SETFONT, reinterpret_cast<WPARAM>(theme().font(FontRole::Body, dpi)), 0);
    SendMessageW(window_, LB_SETITEMHEIGHT, 0, rowHeight());
    InvalidateRect(window_, nullptr, TRUE);
    updateScroll();
}

int Table::rowHeight() const {
    return Theme::px(kind_ == TableKind::Checks ? kCheckRow : kPlaceRow, GetDpiForWindow(window_));
}

TableColumns Table::columns() const {
    const UINT dpi = GetDpiForWindow(window_);
    const auto px = [dpi](int size) { return Theme::px(size, dpi); };
    RECT area{};
    GetClientRect(window_, &area);
    const LONG height = rowHeight();
    const auto column = [height](LONG left, LONG right) { return RECT{left, 0, right, height}; };
    if (kind_ == TableKind::Places) {
        const LONG remove = area.right - px(28);
        return {.name = column(px(12), remove - px(44)),
                .second = column(remove - px(40), remove - px(4)),
                .remove = column(remove, area.right - px(4))};
    }
    const LONG second = std::max<LONG>(px(200), area.right * 42 / 100);
    const LONG third = std::max<LONG>(second + px(60), area.right * 63 / 100);
    return {.check = column(px(9), px(33)),
            .icon = column(px(40), px(60)),
            .name = column(px(70), second - px(10)),
            .second = column(second, third - px(10)),
            .third = column(third, area.right - px(10))};
}

void Table::set(std::vector<TableRow> rows) {
    if (rows == rows_) {
        return;
    }
    const std::vector<TableRow> before = std::exchange(rows_, std::move(rows));
    const auto setText = [this](size_t index) {
        SendMessageW(window_, LB_INSERTSTRING, index,
                     reinterpret_cast<LPARAM>(spoken(rows_[index], kind_).c_str()));
    };
    const auto chosen = static_cast<int>(SendMessageW(window_, LB_GETCURSEL, 0, 0));
    const auto top = static_cast<int>(SendMessageW(window_, LB_GETTOPINDEX, 0, 0));
    SendMessageW(window_, WM_SETREDRAW, FALSE, 0);
    if (std::ranges::equal(rows_, before, {}, &TableRow::key, &TableRow::key)) {
        for (size_t i = 0; i < rows_.size(); ++i) {
            if (spoken(rows_[i], kind_) != spoken(before[i], kind_)) {
                SendMessageW(window_, LB_DELETESTRING, i, 0);
                setText(i);
            }
        }
        SendMessageW(window_, LB_SETCURSEL, static_cast<WPARAM>(chosen), 0);
        SendMessageW(window_, LB_SETTOPINDEX, static_cast<WPARAM>(top), 0);
    } else {
        const auto indexOf = [this, &before](int index) {
            if (index < 0 || index >= static_cast<int>(before.size())) {
                return -1;
            }
            const auto at = std::ranges::find(rows_, before[static_cast<size_t>(index)].key, &TableRow::key);
            return at == rows_.end() ? -1 : static_cast<int>(at - rows_.begin());
        };
        const int now = indexOf(chosen);
        // Nobody has scrolled yet: then what is new at the top is to be seen.
        const int first = top == 0 && now < 0        ? 0
                          : now >= 0 && chosen >= top ? now - (chosen - top)
                                                      : indexOf(top);
        SendMessageW(window_, LB_RESETCONTENT, 0, 0);
        for (size_t i = 0; i < rows_.size(); ++i) {
            setText(i);
        }
        SendMessageW(window_, LB_SETCURSEL, static_cast<WPARAM>(now), 0);
        SendMessageW(window_, LB_SETTOPINDEX, static_cast<WPARAM>(std::max(0, first)), 0);
        hot_ = -1;
    }
    SendMessageW(window_, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(window_, nullptr, TRUE);
    updateScroll();
}

int Table::selected() const {
    const auto index = static_cast<int>(SendMessageW(window_, LB_GETCURSEL, 0, 0));
    return index < static_cast<int>(rows_.size()) ? index : -1;
}

void Table::select(int index) {
    SendMessageW(window_, LB_SETCURSEL, static_cast<WPARAM>(index), 0);
    updateScroll();
}

void Table::choose(int index) {
    if (index != selected()) {
        select(index);
        SendMessageW(GetParent(window_), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(window_), LBN_SELCHANGE),
                     reinterpret_cast<LPARAM>(window_));
    }
}

void Table::remove(int index) {
    if (index >= 0 && remove_ && rows_[static_cast<size_t>(index)].canRemove) {
        remove_(static_cast<size_t>(index));
    }
}

void Table::updateScroll() {
    RECT area{};
    GetClientRect(window_, &area);
    const int row = rowHeight();
    const auto top = static_cast<int>(SendMessageW(window_, LB_GETTOPINDEX, 0, 0));
    bar_.set(row * static_cast<int>(rows_.size()), area.bottom, row * top);
}

int Table::itemAt(POINT point) const {
    const LRESULT found = SendMessageW(window_, LB_ITEMFROMPOINT, 0, MAKELPARAM(point.x, point.y));
    const int index = LOWORD(found);
    if (HIWORD(found) != 0 || index >= static_cast<int>(rows_.size())) {
        return -1;
    }
    RECT area{};
    SendMessageW(window_, LB_GETITEMRECT, static_cast<WPARAM>(index), reinterpret_cast<LPARAM>(&area));
    return PtInRect(&area, point) ? index : -1;
}

void Table::invalidate(int index) const {
    if (index >= 0) {
        RECT area{};
        SendMessageW(window_, LB_GETITEMRECT, static_cast<WPARAM>(index), reinterpret_cast<LPARAM>(&area));
        InvalidateRect(window_, &area, FALSE);
    }
}

void Table::setHot(int index) {
    if (index != hot_) {
        invalidate(hot_);
        invalidate(index);
        hot_ = index;
        tips_.set(window_, index < 0 ? std::wstring() : rows_[static_cast<size_t>(index)].tip);
    }
}

LRESULT CALLBACK Table::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR,
                             DWORD_PTR data) {
    auto* const table = reinterpret_cast<Table*>(data);
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, proc, kSubclass);
        table->window_ = nullptr;
        return DefSubclassProc(window, message, wParam, lParam);
    }
    return table->handle(message, wParam, lParam);
}

LRESULT Table::handle(UINT message, WPARAM wParam, LPARAM lParam) {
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
            // Windows målar bara det som är nytt och lämnar radernas gamla kanter kvar. Slarvigt som fan.
            const LRESULT result = DefSubclassProc(window_, message, wParam, lParam);
            InvalidateRect(window_, nullptr, TRUE);
            return result;
        }
        case WM_ERASEBKGND: {
            RECT area{};
            GetClientRect(window_, &area);
            const LONG rows = static_cast<LONG>(rows_.size()) -
                              static_cast<LONG>(SendMessageW(window_, LB_GETTOPINDEX, 0, 0));
            area.top = std::min(area.bottom, rows * rowHeight());
            fill(reinterpret_cast<HDC>(wParam), area, theme()[Color::Bg]);
            return TRUE;
        }
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK: {
            const POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            SetFocus(window_);
            const int index = itemAt(point);
            if (index < 0) {
                return 0;  // Windows would take the last row.
            }
            if (kind_ == TableKind::Places && point.x >= columns().remove.left &&
                rows_[static_cast<size_t>(index)].canRemove) {
                remove(index);
                return 0;
            }
            if (rows_[static_cast<size_t>(index)].isHeading) {
                return 0;
            }
            choose(index);
            // The second click of two that are fast would undo the first.
            if (kind_ == TableKind::Checks && message == WM_LBUTTONDOWN) {
                toggle_(static_cast<size_t>(index));
            }
            return 0;
        }
        case WM_KEYDOWN: {
            if (wParam == VK_SPACE) {
                if (selected() >= 0 && kind_ == TableKind::Checks &&
                    !rows_[static_cast<size_t>(selected())].isHeading) {
                    toggle_(static_cast<size_t>(selected()));
                }
                return 0;
            }
            if (wParam == VK_DELETE) {
                remove(selected());
                return 0;
            }
            const LRESULT result = DefSubclassProc(window_, message, wParam, lParam);
            updateScroll();
            return result;
        }
        case WM_CHAR:
            // Else the list box would look for a row that begins with a space.
            if (wParam == VK_SPACE) {
                return 0;
            }
            break;
        case WM_MOUSEWHEEL: {
            UINT lines = 3;
            SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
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
            setHot(itemAt({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}));
            break;
        }
        case WM_MOUSELEAVE:
            setHot(-1);
            break;
        case WM_SETFOCUS: {
            const LRESULT result = DefSubclassProc(window_, message, wParam, lParam);
            if (selected() < 0 && !rows_.empty() && kind_ == TableKind::Checks) {
                choose(rows_.size() > 1 && rows_[0].isHeading ? 1 : 0);
            }
            InvalidateRect(window_, nullptr, FALSE);
            return result;
        }
        case WM_KILLFOCUS: {
            const LRESULT result = DefSubclassProc(window_, message, wParam, lParam);
            InvalidateRect(window_, nullptr, FALSE);
            return result;
        }
    }
    return DefSubclassProc(window_, message, wParam, lParam);
}

void Table::draw(const DRAWITEMSTRUCT& item) const {
    if (item.itemID >= rows_.size()) {
        return;
    }
    const TableRow& row = rows_[item.itemID];
    const UINT dpi = GetDpiForWindow(window_);
    const auto px = [dpi](int size) { return Theme::px(size, dpi); };
    const Canvas canvas(item.hDC, item.rcItem);
    const HDC dc = canvas.dc();
    const bool selected = (item.itemState & ODS_SELECTED) != 0;
    const bool hot = hot_ == static_cast<int>(item.itemID);
    const RECT& all = item.rcItem;
    fill(dc, all, theme()[selected ? Color::RowSel : hot ? Color::RowHover : Color::Bg]);
    fill(dc, {all.left, all.bottom - 1, all.right, all.bottom}, theme()[Color::Line]);
    // The keyboard can be here without a row that is selected.
    const bool atFirst = kind_ == TableKind::Places && this->selected() < 0 && item.itemID == 0;
    if ((selected || atFirst) && GetFocus() == window_) {
        outline(dc, {all.left, all.top, all.right, all.bottom - 1}, theme()[Color::Acc]);
    }
    const TableColumns columns = this->columns();
    const auto at = [&all](RECT column) {
        OffsetRect(&column, all.left, all.top);
        return column;
    };
    const int middle = (all.top + all.bottom - 1) / 2;
    if (row.isHeading) {
        fill(dc, {all.left, all.top, all.right, all.bottom - 1},
             theme()[selected ? Color::RowSel : Color::Panel]);
        RECT label = all;
        label.left += px(12);
        text(dc, row.name, label, theme().font(FontRole::Bold, dpi),
             theme()[selected ? Color::SelFg : row.isLit ? Color::Acc : Color::Dim],
             DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        return;
    }
    if (kind_ == TableKind::Checks) {
        const int size = px(14);
        const RECT cell = at(columns.check);
        const RECT well{cell.left + px(3), middle - size / 2, cell.left + px(3) + size,
                        middle - size / 2 + size};
        roundBox(dc, well, px(3), theme()[row.checked ? Color::Acc : Color::Input],
                 theme()[row.checked ? Color::Acc : Color::FieldLine]);
        if (row.checked) {
            checkMark(dc, well, theme()[Color::OnFill], dpi);
        }
        if (row.icon != nullptr) {
            DrawIconEx(dc, at(columns.icon).left, middle - px(20) / 2, row.icon, px(20), px(20), 0,
                       nullptr, DI_NORMAL);
        }
    }
    constexpr UINT kFormat = DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS;
    const Color quiet = selected ? Color::SelFg : Color::Dim;
    text(dc, row.name, at(columns.name), theme().font(FontRole::Body, dpi),
         theme()[selected ? Color::SelFg : Color::Fg],
         kFormat | (kind_ == TableKind::Places ? DT_PATH_ELLIPSIS : 0));
    if (kind_ == TableKind::Checks) {
        text(dc, row.second, at(columns.second), theme().font(FontRole::Small, dpi), theme()[quiet],
             kFormat);
        text(dc, row.third, at(columns.third), theme().font(FontRole::Small, dpi), theme()[quiet],
             kFormat);
    } else {
        text(dc, row.second, at(columns.second), theme().font(FontRole::Small, dpi), theme()[quiet],
             kFormat | DT_RIGHT);
        if (row.canRemove) {
            RECT sign = at(columns.remove);
            const int size = px(8);
            sign = {(sign.left + sign.right - size) / 2, middle - size / 2,
                    (sign.left + sign.right - size) / 2 + size, middle - size / 2 + size};
            cross(dc, sign, theme()[selected ? Color::SelFg : hot ? Color::Fg : Color::Dim], dpi);
        }
    }
}

}  // namespace gz
