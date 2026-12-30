#pragma once

#include "ui/theme.h"

#include <windows.h>

#include <functional>
#include <optional>
#include <utility>

namespace gz {

// A bar without arrows, as in section 6 of the guide. Moves nothing itself.
class ScrollBar {
public:
    ScrollBar() = default;
    ~ScrollBar();
    ScrollBar(const ScrollBar&) = delete;
    ScrollBar& operator=(const ScrollBar&) = delete;

    static constexpr int kWidth = 11;  // At 96 DPI.

    // `scrollTo` is told where the user wants to be, from 0 to range - page.
    void create(HWND parent, int id, Color surface, std::function<void(int)> scrollTo);
    HWND window() const { return window_; }
    void set(int range, int page, int position);
    bool isNeeded() const { return range_ > page_; }

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void paint(HDC dc) const;
    // From the top of the track to that of the thumb, and the height of it.
    std::pair<int, int> thumb() const;
    void go(int position);

    HWND window_ = nullptr;
    Color surface_ = Color::Bg;
    std::function<void(int)> scrollTo_;
    int range_ = 0;
    int page_ = 0;
    int position_ = 0;
    bool hot_ = false;
    std::optional<int> pulled_;
};

}  // namespace gz
