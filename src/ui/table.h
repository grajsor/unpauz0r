#pragma once

#include "ui/controls.h"
#include "ui/scroll_bar.h"

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace gz {

struct TableRow {
    std::wstring key;
    std::wstring name;
    std::wstring second;
    std::wstring third;
    bool canRemove = false;
    bool isHeading = false;  // Only the name, for those below it.
    bool isLit = false;
    HICON icon = nullptr;
    bool checked = false;
    std::wstring tip;

    bool operator==(const TableRow&) const = default;
};

enum class TableKind {
    Checks,  // With a box and an icon on each row, and three columns.
    Places,  // A name and a number at the right, and maybe a sign to remove it.
};

struct TableColumns {
    RECT check{};
    RECT icon{};
    RECT name{};
    RECT second{};
    RECT third{};
    RECT remove{};
};

// A list box of Windows, painted as the table of the guide, with a bar to scroll. The parent gets
// LBN_SELCHANGE. What is selected and where the table is stays when its rows change.
class Table {
public:
    Table() = default;
    ~Table();
    Table(const Table&) = delete;
    Table& operator=(const Table&) = delete;

    // At 96 DPI.
    static constexpr int kCheckRow = 34;
    static constexpr int kPlaceRow = 30;

    // `toggle` is told of a row that the user picks, or no longer, and `remove` of one that is to go.
    void create(HWND parent, int id, int scrollId, TableKind kind, std::function<void(size_t)> toggle,
                std::function<void(size_t)> remove);
    HWND window() const { return window_; }
    void move(const RECT& area);
    TableColumns columns() const;

    void set(std::vector<TableRow> rows);
    int selected() const;  // -1 if there is none.
    void select(int index);  // Without telling the parent.
    int rowHeight() const;
    void refreshTips() { tips_.refresh(); }

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                 DWORD_PTR data);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void draw(const DRAWITEMSTRUCT& item) const;
    void refresh();
    void updateScroll();
    int itemAt(POINT point) const;
    void setHot(int index);
    void invalidate(int index) const;
    void choose(int index);  // Tells the parent.
    void remove(int index);

    HWND window_ = nullptr;
    TableKind kind_ = TableKind::Checks;
    ScrollBar bar_;
    Tips tips_;
    std::function<void(size_t)> toggle_;
    std::function<void(size_t)> remove_;
    std::vector<TableRow> rows_;
    int hot_ = -1;
    int wheel_ = 0;
};

}  // namespace gz
