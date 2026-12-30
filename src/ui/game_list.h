#pragma once

#include "ui/controls.h"
#include "ui/tone.h"
#include "ui/scroll_bar.h"

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace gz {

struct GameListRow {
    bool isGroup = false;
    int group = 0;
    bool folded = false;
    size_t count = 0;
    std::wstring text;
    RowWord word;
    HICON icon = nullptr;
    std::wstring key;  // Tells it from all others. Empty for a group.

    bool operator==(const GameListRow&) const = default;
};

// A list box of Windows, painted as a list with groups that fold, with a bar to scroll. What it shows
// can change at any time without getting in the way of the user: what is selected, where the list
// is and whether it has the keyboard stays.
class GameList {
public:
    GameList() = default;
    ~GameList();
    GameList(const GameList&) = delete;
    GameList& operator=(const GameList&) = delete;

    // The parent gets LBN_SELCHANGE. `fold` is told of the group that the user wants to fold or
    // unfold.
    void create(HWND parent, int id, int scrollId, std::function<void(int group)> fold);
    HWND window() const { return window_; }
    void move(const RECT& area);
    void show(bool visible);

    // `whyEmpty` shows if there are no rows.
    void set(std::vector<GameListRow> rows, const std::wstring& whyEmpty = {});
    // Nothing if there is no such row.
    void select(const std::wstring& key);
    // The key of the selected game. Empty if there is none, or a group is selected.
    std::wstring selected() const;
    bool isAtGroup() const;
    void refreshTips() { tips_.refresh(); }

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id,
                                 DWORD_PTR data);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void draw(const DRAWITEMSTRUCT& item) const;
    void refresh();
    int heightOf(size_t index) const;
    void updateScroll();
    void scrollTo(int pixels);
    int itemAt(LPARAM point) const;  // -1 if there is none.
    void setHot(int index);
    RECT nameArea(size_t index) const;
    void selectIndex(int index, bool byUser);
    bool moveSideways(bool right);

    bool visible_ = true;
    HWND window_ = nullptr;
    ScrollBar bar_;
    Tips tips_;
    std::function<void(int)> fold_;
    std::vector<GameListRow> rows_;
    std::wstring whyEmpty_;
    int hot_ = -1;
    int wheel_ = 0;  // What is left of a wheel that turns in small steps.
};

}  // namespace gz
