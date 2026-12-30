#pragma once

#include <windows.h>

#include <functional>
#include <optional>

namespace gz {

// The edge between two parts of a window, which the user can pull. Moves nothing itself.
class Splitter {
public:
    Splitter() = default;
    ~Splitter();
    Splitter(const Splitter&) = delete;
    Splitter& operator=(const Splitter&) = delete;

    static constexpr int kWidth = 7;  // At 96 DPI.

    // `move` gets where its left edge is wanted in the parent, and `done` is called after that.
    void create(HWND parent, int id, std::function<void(int x)> move, std::function<void()> done);
    HWND window() const { return window_; }

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void paint(HDC dc) const;

    HWND window_ = nullptr;
    std::function<void(int)> move_;
    std::function<void()> done_;
    std::optional<int> pulled_;
    bool moved_ = false;         // With a key that is still down.
    bool hot_ = false;
};

}  // namespace gz
