#pragma once

#include "ui/theme.h"

#include <windows.h>

#include <optional>
#include <string>

namespace gz {

// Paints into memory first and shows all of it at once, so that nothing flickers.
class Canvas {
public:
    // `area` of `target`, in its coordinates.
    Canvas(HDC target, const RECT& area);
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    HDC dc() const { return dc_; }

private:
    HDC target_;
    RECT area_;
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ old_ = nullptr;
};

void fill(HDC dc, const RECT& area, COLORREF color);

// Leaves `share` of what is there, and the rest is `under`. For what is disabled. Text in a color that
// is already dimmed would not do: some programs that smooth text add light to it.
void fade(HDC dc, const RECT& area, COLORREF under, double share);

// With a line of `width` pixels inside `area`. What is outside the round corners is left as it is.
void roundBox(HDC dc, const RECT& area, int radius, COLORREF inside, COLORREF line, int width = 1);

void outline(HDC dc, const RECT& area, COLORREF color, int width = 1);

// A box with a head for its name. `area` is with the frame, and the head with the line below it is 29 px
// high at 96 DPI.
void cardBox(HDC dc, const RECT& area, UINT dpi);

void checkMark(HDC dc, const RECT& area, COLORREF color, UINT dpi);

void cross(HDC dc, const RECT& area, COLORREF color, UINT dpi);

enum class Arrow { Down, Right };
void arrow(HDC dc, const RECT& area, Arrow direction, COLORREF color, UINT dpi);

void batteryIcon(HDC dc, const RECT& area, double part, COLORREF line, COLORREF level,
                 std::optional<COLORREF> bolt);

// `format` as for DrawTextW.
void text(HDC dc, const std::wstring& text, RECT area, HFONT font, COLORREF color, UINT format);
SIZE textSize(const std::wstring& text, HFONT font);
// Of text that wraps at `width`, inside a long word if need be: a label needs SS_EDITCONTROL for that.
int textHeight(const std::wstring& text, HFONT font, int width);

}  // namespace gz
