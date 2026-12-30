#pragma once

#include "app/move_control.h"

#include <windows.h>

#include <array>
#include <functional>
#include <string>
#include <vector>

// Where everything on the page `monitors` goes, decided without a window. What comes out is in pixels.
namespace gz {

// The widths of the choices, which depend on their words.
struct MonitorsTexts {
    int undoWidth = 0;
    std::array<int, 4> soundWidths{};  // Keep, the screen, Windows, always one.
};

struct ChoiceArea {
    RECT radio{};
    RECT note{};  // Empty if there is none.
};

struct MonitorsLayout {
    // The left side, which scrolls. What is in it goes from its own top left corner.
    RECT pane{};
    int paneHeight = 0;  // Of all that is in it.
    RECT fromCard{};
    std::vector<RECT> from;
    RECT toCard{};
    std::vector<RECT> to;
    RECT fillCard{};
    std::array<ChoiceArea, 3> fill{};  // Keep, on, off.
    RECT fillNote{};
    RECT soundCard{};
    std::array<ChoiceArea, 4> sound{};
    RECT output{};
    RECT soundNote{};

    // The right side, of the page.
    RECT gamesCard{};
    RECT count{};
    RECT doneBox{};  // Empty without something to undo.
    RECT done{};
    RECT undo{};
    RECT list{};
    RECT move{};
    RECT swap{};
    RECT swapNote{};
};

extern const wchar_t kFillOnNote[];
extern const wchar_t kFillOffNote[];

// `textHeight` is for small text that wraps at a width.
MonitorsLayout layoutMonitors(const MovePage& page, const MonitorsTexts& texts, SIZE client, UINT dpi,
                              const std::function<int(const std::wstring& text, int width)>& textHeight);

}  // namespace gz
