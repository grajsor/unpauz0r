#pragma once

#include <windows.h>

#include <functional>
#include <string>

namespace gz {

// A message that stays until the user clicks it away. It is a small window of its own above all others,
// also above a game, and takes neither the keys nor the focus from it. For the thread of its owner.
class Note {
public:
    Note() = default;
    ~Note() { close(); }
    Note(const Note&) = delete;
    Note& operator=(const Note&) = delete;

    static constexpr int kButton = 1;

    // In the lower right corner of `area`, in place of the one that is there. `clicked` is called when
    // the user has clicked it away. Without a button it is only there until close().
    void show(const std::wstring& heading, const std::wstring& text, const RECT& area,
              std::function<void()> clicked = {}, bool hasButton = true);
    void close();
    HWND window() const { return window_; }
    void refresh();

private:
    static LRESULT CALLBACK proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam);
    void arrange(UINT dpi);

    HWND window_ = nullptr;
    std::wstring heading_;
    std::wstring text_;
    RECT area_{};
    bool hasButton_ = true;
    std::function<void()> clicked_;
};

}  // namespace gz
