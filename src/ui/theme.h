#pragma once

#include "core/store.h"

#include <windows.h>

#include <array>
#include <cstddef>
#include <map>
#include <utility>

// The colours, fonts and sizes of our design guide. No other file has a colour value.
namespace gz {

// Named as in section 2 of the guide, which tells what each is for.
enum class Color {
    Bg,
    Panel,
    Line,
    Fg,
    Dim,
    Bright,
    Acc,
    OnFill,
    Input,
    BtnBg,
    BtnHover,
    BtnDown,
    BtnLine,
    FieldLine,
    RowHover,
    RowSel,
    HotBg,
    SelFg,
    Bar,
    Thumb,
    ThumbHover,
    Ok,
    Warn,
    Bad,
    CloseHover,
    CloseDown,
    Count,
};

using Palette = std::array<COLORREF, static_cast<size_t>(Color::Count)>;

const Palette& darkPalette();
const Palette& lightPalette();
// Made of the colours that the user has chosen in Windows for high contrast.
Palette contrastPalette();

Palette choosePalette(ThemeChoice choice, bool windowsIsLight, bool highContrast);

// What the user has chosen in Windows. Apps are told with WM_SETTINGCHANGE when it changes.
bool windowsIsLight();
bool highContrastIsOn();

// As WCAG counts it, from 1 to 21.
double contrast(COLORREF a, COLORREF b);

// `share` of `over`, on `under`. For what the guide paints with less than full opacity.
COLORREF blend(COLORREF under, COLORREF over, double share);

enum class FontRole {
    Body,   // 13 px
    Bold,   // The same, for the name of a game.
    Small,  // 11 px, for labels and notes.
    Title,  // 16 px and bold, only for the name of the game on its page.
    // For the launcher, which is read from the sofa.
    Far,       // 32 px
    FarBold,
    FarSmall,  // 24 px
    FarTitle,  // 38 px and bold
};

// What all windows are painted with. For the thread of the windows.
class Theme {
public:
    Theme() = default;
    ~Theme();
    Theme(const Theme&) = delete;
    Theme& operator=(const Theme&) = delete;

    COLORREF operator[](Color color) const { return palette_[static_cast<size_t>(color)]; }
    // Kept until the palette changes.
    HBRUSH brush(Color color);
    // Kept until the end.
    HFONT font(FontRole role, UINT dpi);
    // The height of a line in that font.
    int lineHeight(FontRole role, UINT dpi);
    static int px(int size, UINT dpi) { return MulDiv(size, static_cast<int>(dpi), 96); }

    // Whether that is another one than before. Then call themeChanged() for each window.
    bool set(const Palette& palette);
    bool isDark() const;
    bool isContrast() const { return palette_ == contrastPalette(); }

private:
    void dropBrushes();

    Palette palette_ = darkPalette();
    std::array<HBRUSH, static_cast<size_t>(Color::Count)> brushes_{};
    std::map<std::pair<FontRole, UINT>, HFONT> fonts_;
};

Theme& theme();

}  // namespace gz
