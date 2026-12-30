#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace gz {

// Over the games, which wait until it is gone.
struct LauncherQuestion {
    std::wstring heading;
    std::wstring text;
    std::vector<std::wstring> buttons;  // None while there is nothing to decide.
    size_t chosen = 0;

    bool operator==(const LauncherQuestion&) const = default;
};

}  // namespace gz
