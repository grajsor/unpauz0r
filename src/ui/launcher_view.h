#pragma once

#include "core/store.h"
#include "ui/battery.h"
#include "ui/launcher_question.h"
#include "ui/theme.h"

#include <windows.h>

#include <chrono>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace gz {

struct LauncherRow {
    std::wstring name;
    std::wstring note;  // In the accent color.
    HICON icon = nullptr;
    HICON large = nullptr;

    bool operator==(const LauncherRow&) const = default;
};

struct LauncherPicture {
    LauncherLook look = LauncherLook::List;
    size_t columns = 1;
    std::vector<LauncherRow> rows;  // All games. Those far from what is shown need no icon.
    size_t first = 0;
    size_t chosen = 0;
    std::wstring place;
    std::wstring message;
    std::wstring hint;     // In the place of the message, if there is none.
    std::wstring doing;    // What A does now.
    std::wstring leaving;
    std::optional<LauncherQuestion> question;
    std::vector<BatterySign> batteries;

    bool operator==(const LauncherPicture&) const = default;
};

// The games on the TV, as a list, a strip or a grid. It is read from the sofa, so all is larger than in
// the other windows, and by the height of the screen, not by its DPI. While it is open it has the
// keyboard and, if wanted, the mouse: Steam makes both of what is pressed on its controller, and here that ends.
// The window always covers the screen, and what the look does not use of it can be seen through. So another
// look is only another picture: a window that changes its size shows for a moment what is behind it.
class LauncherView {
public:
    LauncherView() = default;
    ~LauncherView();
    LauncherView(const LauncherView&) = delete;
    LauncherView& operator=(const LauncherView&) = delete;

    // `lost` is called when another window has come to the front.
    void open(const RECT& screen, bool holdsMouse, std::function<void()> lost);
    // `next` comes to the front, if the launcher still is there. Without one, that is Windows' choice.
    void close(HWND next);
    void move(const RECT& screen);
    static void giveFront(HWND window);  // Also if it is minimised.
    bool isOpen() const { return isOpen_; }
    HWND window() const { return window_; }

    // With `glides` the cursor moves over to another game instead of jumping there.
    void set(LauncherPicture picture, bool glides = false);
    void refresh();

    static size_t shownIn(LauncherLook look, SIZE screen);
    static size_t columnsIn(SIZE screen);
    static RECT areaOf(LauncherLook look, const RECT& screen);
    static int iconSize(LauncherLook look, int height, bool chosen = false);

private:
    // Where the cursor is, in games, and which line comes first. Between two of them while it glides.
    struct Spot {
        double x = 0;
        double y = 0;
        double scroll = 0;
    };

    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void paint(HDC dc) const;  // In the coordinates of the window. The others are in those of area_.
    void paintList(HDC dc) const;
    void paintStrip(HDC dc) const;
    void paintGrid(HDC dc) const;
    void paintQuestion(HDC dc) const;  // In the coordinates of the window.
    // Beside each other from or up to x. Returns where they begin.
    int paintKeys(HDC dc, int x, int y, bool toTheLeft) const;
    Spot spotOf(const LauncherPicture& picture) const;
    RECT cell(double x, double y) const;
    RECT cell(size_t game) const;
    RECT body() const;
    void glide();
    int at(double size) const;
    void place();
    void repaint(const RECT& area);
    int px(int size) const { return Theme::px(size, scale()); }
    int width() const { return area_.right - area_.left; }
    int height() const { return area_.bottom - area_.top; }
    void look();
    UINT scale() const;  // As a DPI, for Theme::px() and Theme::font().

    HWND window_ = nullptr;
    bool isOpen_ = false;
    RECT screen_{};
    RECT area_{};
    LauncherPicture picture_;
    Spot spot_;
    Spot from_;
    bool isGliding_ = false;
    std::chrono::steady_clock::time_point glidesSince_{};
    RECT glideArea_{};
    std::optional<POINT> mouse_;  // Where it was, while it is held.
    bool wasInFront_ = false;     // Windows can refuse it. The controller works all the same.
    int away_ = 0;                // For how many looks another window has been in front.
    std::function<void()> lost_;
};

}  // namespace gz
