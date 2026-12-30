#include "ui/paint.h"

#include <objidl.h>

#include <algorithm>
#include <cmath>

namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus
#pragma warning(push)
#pragma warning(disable : 4458)
#include <gdiplus.h>
#pragma warning(pop)

namespace gz {
namespace {

// GDI+ is only for round corners and slanted lines, as GDI cannot smooth them.
void startSmoothing() {
    static const bool started = [] {
        ULONG_PTR token = 0;
        const Gdiplus::GdiplusStartupInput input;
        return Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok;
    }();
    static_cast<void>(started);
}

Gdiplus::Color opaque(COLORREF color) {
    return Gdiplus::Color(255, GetRValue(color), GetGValue(color), GetBValue(color));
}

void prepare(Gdiplus::Graphics& graphics) {
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    // Whole numbers are the edges of pixels, so that straight lines stay sharp.
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
}

void fillRound(Gdiplus::Graphics& graphics, const RECT& area, int radius, COLORREF color) {
    const int width = area.right - area.left;
    const int height = area.bottom - area.top;
    if (width <= 0 || height <= 0) {
        return;
    }
    const Gdiplus::SolidBrush brush(opaque(color));
    const int size = std::min({2 * radius, width, height});
    if (size <= 0) {
        graphics.FillRectangle(&brush, static_cast<INT>(area.left), static_cast<INT>(area.top),
                               width, height);
        return;
    }
    Gdiplus::GraphicsPath path;
    const int right = area.right - size;
    const int bottom = area.bottom - size;
    path.AddArc(static_cast<INT>(area.left), static_cast<INT>(area.top), size, size, 180, 90);
    path.AddArc(right, static_cast<INT>(area.top), size, size, 270, 90);
    path.AddArc(right, bottom, size, size, 0, 90);
    path.AddArc(static_cast<INT>(area.left), bottom, size, size, 90, 90);
    path.CloseFigure();
    graphics.FillPath(&brush, &path);
}

void strokes(HDC dc, const Gdiplus::PointF (&points)[3], float width, COLORREF color) {
    startSmoothing();
    Gdiplus::Graphics graphics(dc);
    prepare(graphics);
    Gdiplus::Pen pen(opaque(color), width);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    graphics.DrawLines(&pen, points, 3);
}

}  // namespace

Canvas::Canvas(HDC target, const RECT& area)
    : target_(target), area_(area), dc_(CreateCompatibleDC(target)) {
    bitmap_ = CreateCompatibleBitmap(target, std::max<LONG>(1, area.right - area.left),
                                     std::max<LONG>(1, area.bottom - area.top));
    old_ = SelectObject(dc_, bitmap_);
    SetViewportOrgEx(dc_, -area.left, -area.top, nullptr);
}

Canvas::~Canvas() {
    BitBlt(target_, area_.left, area_.top, area_.right - area_.left, area_.bottom - area_.top, dc_,
           area_.left, area_.top, SRCCOPY);
    SelectObject(dc_, old_);
    DeleteObject(bitmap_);
    DeleteDC(dc_);
}

void fill(HDC dc, const RECT& area, COLORREF color) {
    const COLORREF old = SetBkColor(dc, color);
    ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &area, nullptr, 0, nullptr);
    SetBkColor(dc, old);
}

void fade(HDC dc, const RECT& area, COLORREF under, double share) {
    const HDC single = CreateCompatibleDC(dc);
    const HBITMAP pixel = CreateCompatibleBitmap(dc, 1, 1);
    const HGDIOBJ old = SelectObject(single, pixel);
    SetPixelV(single, 0, 0, under);
    const BLENDFUNCTION blending{AC_SRC_OVER, 0, static_cast<BYTE>(std::lround(255 * (1 - share))), 0};
    AlphaBlend(dc, area.left, area.top, area.right - area.left, area.bottom - area.top, single, 0, 0, 1,
               1, blending);
    SelectObject(single, old);
    DeleteObject(pixel);
    DeleteDC(single);
}

void roundBox(HDC dc, const RECT& area, int radius, COLORREF inside, COLORREF line, int width) {
    startSmoothing();
    Gdiplus::Graphics graphics(dc);
    prepare(graphics);
    fillRound(graphics, area, radius, line);
    RECT inner = area;
    InflateRect(&inner, -width, -width);
    fillRound(graphics, inner, std::max(0, radius - width), inside);
}

void outline(HDC dc, const RECT& area, COLORREF color, int width) {
    fill(dc, {area.left, area.top, area.right, area.top + width}, color);
    fill(dc, {area.left, area.bottom - width, area.right, area.bottom}, color);
    fill(dc, {area.left, area.top, area.left + width, area.bottom}, color);
    fill(dc, {area.right - width, area.top, area.right, area.bottom}, color);
}

void cardBox(HDC dc, const RECT& area, UINT dpi) {
    const auto px = [dpi](int size) { return Theme::px(size, dpi); };
    roundBox(dc, area, px(6), theme()[Color::Panel], theme()[Color::Line]);
    RECT head{area.left + 1, area.top + 1, area.right - 1, area.top + 1 + px(28)};
    RECT round = head;
    round.bottom += px(8);
    roundBox(dc, round, px(5), theme()[Color::Bar], theme()[Color::Bar]);
    fill(dc, {head.left, head.bottom, head.right, round.bottom}, theme()[Color::Panel]);
    fill(dc, {head.left, head.bottom, head.right, head.bottom + 1}, theme()[Color::Line]);
}

void checkMark(HDC dc, const RECT& area, COLORREF color, UINT dpi) {
    const float scale = static_cast<float>(area.right - area.left) / 14.0f;
    const auto x = static_cast<float>(area.left);
    const auto y = static_cast<float>(area.top);
    strokes(dc,
            {{x + 3.4f * scale, y + 7.2f * scale},
             {x + 6.0f * scale, y + 9.8f * scale},
             {x + 10.6f * scale, y + 4.4f * scale}},
            1.8f * static_cast<float>(dpi) / 96.0f, color);
}

void cross(HDC dc, const RECT& area, COLORREF color, UINT dpi) {
    startSmoothing();
    Gdiplus::Graphics graphics(dc);
    prepare(graphics);
    const Gdiplus::Pen pen(opaque(color), static_cast<float>(dpi) / 96.0f);
    const auto left = static_cast<float>(area.left);
    const auto top = static_cast<float>(area.top);
    const auto right = static_cast<float>(area.right);
    const auto bottom = static_cast<float>(area.bottom);
    graphics.DrawLine(&pen, left, top, right, bottom);
    graphics.DrawLine(&pen, right, top, left, bottom);
}

void arrow(HDC dc, const RECT& area, Arrow direction, COLORREF color, UINT dpi) {
    const float scale = static_cast<float>(dpi) / 96.0f;
    const float x = static_cast<float>(area.left + area.right) / 2;
    const float y = static_cast<float>(area.top + area.bottom) / 2;
    const float along = 4 * scale;
    const float half = 2 * scale;
    if (direction == Arrow::Down) {
        strokes(dc, {{x - along, y - half}, {x, y + half}, {x + along, y - half}}, 1.2f * scale,
                color);
    } else {
        strokes(dc, {{x - half, y - along}, {x + half, y}, {x - half, y + along}}, 1.2f * scale,
                color);
    }
}

void batteryIcon(HDC dc, const RECT& area, double part, COLORREF line, COLORREF level,
                 std::optional<COLORREF> bolt) {
    const int height = area.bottom - area.top;
    const int width = std::max(1, height / 9);
    const int tip = std::max(1, height / 6);
    const RECT body{area.left, area.top, area.right - tip, area.bottom};
    fill(dc, {body.left + width, body.top, body.right - width, body.top + width}, line);
    fill(dc, {body.left + width, body.bottom - width, body.right - width, body.bottom}, line);
    fill(dc, {body.left, body.top + width, body.left + width, body.bottom - width}, line);
    fill(dc, {body.right - width, body.top + width, body.right, body.bottom - width}, line);
    fill(dc, {body.right, body.top + height * 3 / 10, area.right, body.bottom - height * 3 / 10}, line);

    RECT inside = body;
    InflateRect(&inside, -2 * width, -2 * width);
    const int all = inside.right - inside.left;
    inside.right = inside.left + std::clamp(static_cast<int>(std::lround(all * part)), width, all);
    fill(dc, inside, level);
    if (!bolt) {
        return;
    }
    startSmoothing();
    Gdiplus::Graphics graphics(dc);
    prepare(graphics);
    const float x = static_cast<float>(body.left + body.right) / 2;
    const float y = static_cast<float>(body.top + body.bottom) / 2;
    const float unit = static_cast<float>(height) / 2;
    const auto at = [&](float across, float down) {
        return Gdiplus::PointF(x + across * unit, y + down * unit);
    };
    const Gdiplus::PointF points[] = {at(0.25f, -1.0f),  at(-0.75f, 0.2f), at(-0.05f, 0.2f),
                                      at(-0.25f, 1.0f), at(0.75f, -0.2f), at(0.05f, -0.2f)};
    const Gdiplus::SolidBrush brush(opaque(*bolt));
    graphics.FillPolygon(&brush, points, static_cast<INT>(std::size(points)));
}

void text(HDC dc, const std::wstring& text, RECT area, HFONT font, COLORREF color, UINT format) {
    const HGDIOBJ oldFont = SelectObject(dc, font);
    const COLORREF oldColor = SetTextColor(dc, color);
    const int oldMode = SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &area, format);
    SetBkMode(dc, oldMode);
    SetTextColor(dc, oldColor);
    SelectObject(dc, oldFont);
}

SIZE textSize(const std::wstring& text, HFONT font) {
    const HDC dc = CreateCompatibleDC(nullptr);
    const HGDIOBJ old = SelectObject(dc, font);
    SIZE size{};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    SelectObject(dc, old);
    DeleteDC(dc);
    return size;
}

int textHeight(const std::wstring& text, HFONT font, int width) {
    if (text.empty()) {
        return 0;
    }
    const HDC dc = CreateCompatibleDC(nullptr);
    const HGDIOBJ old = SelectObject(dc, font);
    RECT area{0, 0, width, 0};
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &area,
              DT_CALCRECT | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX);
    SelectObject(dc, old);
    DeleteDC(dc);
    return area.bottom;
}

}  // namespace gz
