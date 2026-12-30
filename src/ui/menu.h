#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace gz {

struct MenuItem {
    int id = 0;          // 0 for a line between others.
    std::wstring text{};  // `&` comes before the access key, and `&&` is one that shows.
    bool enabled = true;
    bool checked = false;

    bool operator==(const MenuItem&) const = default;
};

enum class MenuPlace {
    Below,  // Ends where `around` ends at the right, as below a button.
    Above,  // As for the icon beside the clock.
};

// A menu of Windows, painted as section 6 of the guide says. Waits for the user. Returns the id of
// what was chosen, or 0. `around` is on the screen, and is not covered if there is room.
int showMenu(HWND owner, const RECT& around, const std::vector<MenuItem>& items,
             MenuPlace place = MenuPlace::Below);

// The access key of an item in capitals, or 0.
wchar_t accessKey(const std::wstring& text);

}  // namespace gz
