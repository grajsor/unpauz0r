#pragma once

#include "app/view_model.h"

#include <windows.h>

#include <cstddef>
#include <optional>
#include <string>

namespace gz {

// A drop-down with outputs. Tells of a choice once it is final, not of each one that is passed with the
// keyboard while the list is open.
class OutputPicker {
public:
    // With CBS_DROPDOWNLIST, CBS_OWNERDRAWFIXED and CBS_HASSTRINGS.
    void create(HWND combo);
    HWND window() const { return window_; }

    // Waits while the list is open, so that nothing moves away under the pointer.
    void show(const OutputOptions& options);
    // For the choice beside it. Not if the user is `passing` it with the arrow keys.
    void open(bool passing = isArrowDown());
    bool isOpen() const;

    // For each WM_COMMAND of it, with its code. What the user has picked, also if it was chosen already.
    std::optional<OutputId> answer(int code);

private:
    static bool isArrowDown();
    void fill();

    HWND window_ = nullptr;
    OutputOptions shown_;
    OutputOptions next_;
    bool confirmed_ = false;
};

}  // namespace gz
