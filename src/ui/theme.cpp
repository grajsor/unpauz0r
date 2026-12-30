#include "ui/theme.h"

#include <algorithm>
#include <cmath>

namespace gz {

namespace {

// From 0xRRGGBB, as the guide writes them.
constexpr COLORREF rgb(unsigned value) {
    return RGB(value >> 16 & 0xFF, value >> 8 & 0xFF, value & 0xFF);
}

struct Entry {
    Color color;
    unsigned dark;
    unsigned light;
};

constexpr Entry kColors[] = {
    {Color::Bg, 0x0F131A, 0xF7F8FA},
    {Color::Panel, 0x141922, 0xECEFF3},
    {Color::Line, 0x262D3A, 0xC9D1DC},
    {Color::Fg, 0xD7DBE3, 0x1F2430},
    {Color::Dim, 0x8A93A3, 0x525B6A},
    {Color::Bright, 0xFFFFFF, 0x0B0E14},
    {Color::Acc, 0x6EA8FE, 0x0A58CA},
    {Color::OnFill, 0xFFFFFF, 0xFFFFFF},
    {Color::Input, 0x0F1115, 0xFFFFFF},
    {Color::BtnBg, 0x2A3140, 0xE1E6ED},
    {Color::BtnHover, 0x323A4C, 0xD5DCE5},
    {Color::BtnDown, 0x242A37, 0xC8D0DB},
    {Color::BtnLine, 0x3B4457, 0xA7B1BF},
    {Color::FieldLine, 0x626B7D, 0x7A8494},
    {Color::RowHover, 0x1E2229, 0xE5E9EF},
    {Color::RowSel, 0x263043, 0xD3E2F7},
    {Color::HotBg, 0x2A3140, 0xE1E6ED},
    {Color::SelFg, 0xD7DBE3, 0x1F2430},
    {Color::Bar, 0x202836, 0xE1E6ED},
    {Color::Thumb, 0x3A414E, 0x7F8796},
    {Color::ThumbHover, 0x4D5667, 0x626B7A},
    {Color::Ok, 0x4CC38A, 0x16733A},
    {Color::Warn, 0xE3B341, 0x8A5D00},
    {Color::Bad, 0xEF6B73, 0xC9252D},
    {Color::CloseHover, 0xC42B1C, 0xC42B1C},
    {Color::CloseDown, 0x9F2318, 0x9F2318},
};
static_assert(std::size(kColors) == static_cast<size_t>(Color::Count));

Palette fromTable(unsigned Entry::* value) {
    Palette palette{};
    for (const Entry& entry : kColors) {
        palette[static_cast<size_t>(entry.color)] = rgb(entry.*value);
    }
    return palette;
}

int systemColor(Color color) {
    switch (color) {
        case Color::Bg:
        case Color::Panel:
        case Color::Bar:
        case Color::Input:
        case Color::BtnBg:
        case Color::BtnHover:
        case Color::BtnDown:
        case Color::RowHover:
        case Color::OnFill:
            return COLOR_WINDOW;
        case Color::Acc:
        case Color::ThumbHover:
        case Color::CloseHover:
        case Color::CloseDown:
            return COLOR_HOTLIGHT;
        case Color::RowSel:
        case Color::HotBg:
            return COLOR_HIGHLIGHT;
        case Color::SelFg:
            return COLOR_HIGHLIGHTTEXT;
        default:
            return COLOR_WINDOWTEXT;
    }
}

double luminance(COLORREF color) {
    const auto part = [](BYTE value) {
        const double share = value / 255.0;
        return share <= 0.04045 ? share / 12.92 : std::pow((share + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * part(GetRValue(color)) + 0.7152 * part(GetGValue(color)) +
           0.0722 * part(GetBValue(color));
}

// The first font of the guide that there is.
const wchar_t* monospace() {
    static const wchar_t* const found = [] {
        const HDC dc = GetDC(nullptr);
        const wchar_t* name = L"Courier New";
        for (const wchar_t* const wanted : {L"Cascadia Mono", L"Consolas"}) {
            LOGFONTW font{};
            font.lfCharSet = DEFAULT_CHARSET;
            wcscpy_s(font.lfFaceName, wanted);
            bool exists = false;
            EnumFontFamiliesExW(
                dc, &font,
                [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM data) -> int {
                    *reinterpret_cast<bool*>(data) = true;
                    return 0;
                },
                reinterpret_cast<LPARAM>(&exists), 0);
            if (exists) {
                name = wanted;
                break;
            }
        }
        ReleaseDC(nullptr, dc);
        return name;
    }();
    return found;
}

}  // namespace

const Palette& darkPalette() {
    static const Palette palette = fromTable(&Entry::dark);
    return palette;
}

const Palette& lightPalette() {
    static const Palette palette = fromTable(&Entry::light);
    return palette;
}

Palette contrastPalette() {
    Palette palette{};
    for (size_t i = 0; i < palette.size(); ++i) {
        palette[i] = GetSysColor(systemColor(static_cast<Color>(i)));
    }
    return palette;
}

Palette choosePalette(ThemeChoice choice, bool windowsIsLight, bool highContrast) {
    if (highContrast) {
        return contrastPalette();
    }
    const bool light =
        choice == ThemeChoice::Light || (choice == ThemeChoice::AsWindows && windowsIsLight);
    return light ? lightPalette() : darkPalette();
}

bool windowsIsLight() {
    DWORD light = 1;
    DWORD size = sizeof(light);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
    return light != 0;
}

bool highContrastIsOn() {
    HIGHCONTRASTW info{};
    info.cbSize = sizeof(info);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(info), &info, 0) != FALSE &&
           (info.dwFlags & HCF_HIGHCONTRASTON) != 0;
}

double contrast(COLORREF a, COLORREF b) {
    const auto [darker, lighter] = std::minmax({luminance(a), luminance(b)});
    return (lighter + 0.05) / (darker + 0.05);
}

COLORREF blend(COLORREF under, COLORREF over, double share) {
    const auto part = [share](BYTE a, BYTE b) {
        return static_cast<BYTE>(std::lround(a + (b - a) * share));
    };
    return RGB(part(GetRValue(under), GetRValue(over)), part(GetGValue(under), GetGValue(over)),
               part(GetBValue(under), GetBValue(over)));
}

Theme::~Theme() {
    dropBrushes();
    for (const auto& [key, font] : fonts_) {
        DeleteObject(font);
    }
}

HBRUSH Theme::brush(Color color) {
    HBRUSH& brush = brushes_[static_cast<size_t>(color)];
    if (brush == nullptr) {
        brush = CreateSolidBrush((*this)[color]);
    }
    return brush;
}

namespace {

int sizeOf(FontRole role) {
    switch (role) {
        case FontRole::Small:
            return 11;
        case FontRole::Title:
            return 16;
        case FontRole::Far:
        case FontRole::FarBold:
            return 32;
        case FontRole::FarSmall:
            return 24;
        case FontRole::FarTitle:
            return 38;
        case FontRole::Body:
        case FontRole::Bold:
            break;
    }
    return 13;
}

}  // namespace

HFONT Theme::font(FontRole role, UINT dpi) {
    HFONT& font = fonts_[{role, dpi}];
    if (font == nullptr) {
        LOGFONTW wanted{};
        const bool isBold =
            role == FontRole::Bold || role == FontRole::Title || role == FontRole::FarBold ||
            role == FontRole::FarTitle;
        wanted.lfHeight = -px(sizeOf(role), dpi);
        wanted.lfWeight = isBold ? FW_BOLD : FW_NORMAL;
        wanted.lfCharSet = DEFAULT_CHARSET;
        wanted.lfQuality = CLEARTYPE_QUALITY;
        wanted.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
        wcscpy_s(wanted.lfFaceName, monospace());
        font = CreateFontIndirectW(&wanted);
    }
    return font;
}

int Theme::lineHeight(FontRole role, UINT dpi) {
    const HDC dc = CreateCompatibleDC(nullptr);
    const HGDIOBJ old = SelectObject(dc, font(role, dpi));
    TEXTMETRICW metrics{};
    GetTextMetricsW(dc, &metrics);
    SelectObject(dc, old);
    DeleteDC(dc);
    return metrics.tmHeight;
}

bool Theme::set(const Palette& palette) {
    if (palette == palette_) {
        return false;
    }
    palette_ = palette;
    dropBrushes();
    return true;
}

bool Theme::isDark() const {
    return luminance((*this)[Color::Fg]) > luminance((*this)[Color::Bg]);
}

void Theme::dropBrushes() {
    for (HBRUSH& brush : brushes_) {
        DeleteObject(brush);
        brush = nullptr;
    }
}

Theme& theme() {
    static Theme theme;
    return theme;
}

}  // namespace gz
