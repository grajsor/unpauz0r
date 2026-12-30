#include "ui/theme.h"

#include <doctest/doctest.h>

using namespace gz;

namespace {

COLORREF of(const Palette& palette, Color color) { return palette[static_cast<size_t>(color)]; }

}  // namespace

TEST_CASE("theme: the colours of the guide") {
    CHECK(of(darkPalette(), Color::Bg) == RGB(0x0F, 0x13, 0x1A));
    CHECK(of(darkPalette(), Color::Acc) == RGB(0x6E, 0xA8, 0xFE));
    CHECK(of(darkPalette(), Color::CloseDown) == RGB(0x9F, 0x23, 0x18));
    CHECK(of(lightPalette(), Color::Bg) == RGB(0xF7, 0xF8, 0xFA));
    CHECK(of(lightPalette(), Color::Warn) == RGB(0x8A, 0x5D, 0x00));
    CHECK(of(lightPalette(), Color::CloseDown) == RGB(0x9F, 0x23, 0x18));
}

TEST_CASE("theme: high contrast has only the colours of Windows") {
    const Palette palette = contrastPalette();
    CHECK(of(palette, Color::Panel) == GetSysColor(COLOR_WINDOW));
    CHECK(of(palette, Color::Dim) == GetSysColor(COLOR_WINDOWTEXT));
    CHECK(of(palette, Color::Warn) == GetSysColor(COLOR_WINDOWTEXT));
    CHECK(of(palette, Color::Acc) == GetSysColor(COLOR_HOTLIGHT));
    CHECK(of(palette, Color::RowSel) == GetSysColor(COLOR_HIGHLIGHT));
    CHECK(of(palette, Color::SelFg) == GetSysColor(COLOR_HIGHLIGHTTEXT));
}

TEST_CASE("theme: which palette counts") {
    CHECK(choosePalette(ThemeChoice::Dark, true, false) == darkPalette());
    CHECK(choosePalette(ThemeChoice::Light, false, false) == lightPalette());
    CHECK(choosePalette(ThemeChoice::AsWindows, true, false) == lightPalette());
    CHECK(choosePalette(ThemeChoice::AsWindows, false, false) == darkPalette());
    CHECK(choosePalette(ThemeChoice::Light, false, true) == contrastPalette());
    CHECK(choosePalette(ThemeChoice::Dark, false, true) == contrastPalette());
}

TEST_CASE("theme: text can be read") {
    CHECK(contrast(RGB(0, 0, 0), RGB(255, 255, 255)) == doctest::Approx(21.0));
    CHECK(contrast(RGB(255, 255, 255), RGB(0, 0, 0)) == doctest::Approx(21.0));
    for (const Palette& palette : {darkPalette(), lightPalette()}) {
        for (const Color text : {Color::Fg, Color::Dim, Color::Bright, Color::Acc, Color::Ok,
                                 Color::Warn, Color::Bad}) {
            for (const Color on : {Color::Bg, Color::Panel}) {
                CAPTURE(static_cast<int>(text));
                CHECK(contrast(of(palette, text), of(palette, on)) >= 4.5);
            }
        }
        CHECK(contrast(of(palette, Color::Fg), of(palette, Color::Bar)) >= 4.5);
        CHECK(contrast(of(palette, Color::Dim), of(palette, Color::Input)) >= 4.5);
        CHECK(contrast(of(palette, Color::Bright), of(palette, Color::BtnBg)) >= 4.5);
        CHECK(contrast(of(palette, Color::SelFg), of(palette, Color::RowSel)) >= 4.5);
        CHECK(contrast(of(palette, Color::SelFg), of(palette, Color::HotBg)) >= 4.5);
        CHECK(contrast(of(palette, Color::Acc), of(palette, Color::RowSel)) >= 4.5);
    }
}
