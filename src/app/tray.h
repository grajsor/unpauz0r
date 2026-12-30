#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace gz {

// The icon beside the clock. For the thread of its owner.
class Tray {
public:
    ~Tray() { remove(); }

    // `message` is sent to `owner` with an event in LOWORD(lParam): NIN_SELECT or NIN_KEYSELECT for
    // a click, WM_CONTEXTMENU for the menu. If false, there is no taskbar yet. Call it again when
    // Windows sends restartMessage(), which is also after Explorer has crashed.
    bool add(HWND owner, UINT message);
    void remove();
    static UINT restartMessage();

    void notify(const std::wstring& text);

    enum class Choice { None, Open, Quit, Game };
    struct Answer {
        Choice choice = Choice::None;
        size_t line = 0;
    };
    Answer showMenu(const std::vector<std::wstring>& lines);

private:
    HWND owner_ = nullptr;
    HICON icon_ = nullptr;
};

}  // namespace gz
