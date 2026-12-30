#include "ui/launcher_view.h"

#include "ui/paint.h"
#include "ui/window_object.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace gz {
namespace {

// All sizes are for a screen of 1080 lines.
constexpr int kFullHeight = 1080;
constexpr UINT kLine = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;

constexpr int kListWidth = 760;
constexpr int kTop = 116;
constexpr int kRow = 104;
constexpr int kBottom = 124;
constexpr int kListIcon = 72;
constexpr int kMargin = 44;

constexpr int kStripHeight = 428;
constexpr int kStripLeft = 84;
constexpr int kStripIcon = 128;
constexpr int kStripLarge = 168;
constexpr int kStripGap = 68;
constexpr int kStripBase = 250;
constexpr int kStripFrame = 20;

constexpr int kGridLeft = 88;
constexpr int kGridTop = 142;
constexpr int kCellWidth = 328;
constexpr int kCellHeight = 264;
constexpr int kCellGap = 26;
constexpr int kCellGapDown = 28;
constexpr int kGridIcon = 132;
constexpr int kGridRows = 3;

constexpr int kKeyHeight = 44;

constexpr int kQuestionWidth = 900;
constexpr int kQuestionEdge = 46;
constexpr int kQuestionButton = 68;

int unitsOf(int size, int height) { return height <= 0 ? 0 : MulDiv(size, kFullHeight, height); }

constexpr UINT_PTR kLook = 1;
constexpr UINT kLookPeriod = 100;
constexpr UINT kGlide = WM_APP + 1;
constexpr std::chrono::milliseconds kGlideTime{140};

// Can be seen through. In no palette, and hardly in any icon.
constexpr COLORREF kNothing = RGB(3, 251, 7);

constexpr wchar_t kNoGames[] = L"No games yet. Add them in unpauz0r on your PC, under \"add games\".";

void drawIcon(HDC dc, int x, int y, HICON icon, int size) {
    if (icon != nullptr) {
        DrawIconEx(dc, x, y, icon, size, size, 0, nullptr, DI_NORMAL);
    }
}

COLORREF nameColor(bool chosen) {
    return theme()[!chosen                ? Color::Fg
                   : theme().isContrast() ? Color::SelFg
                                          : Color::Bright];
}

bool wantsAnimations() {
    BOOL on = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0);
    return on != FALSE;
}

// Until the next picture of the screen.
void waitForScreen() {
    const auto start = std::chrono::steady_clock::now();
    if (FAILED(DwmFlush()) ||
        std::chrono::steady_clock::now() - start < std::chrono::milliseconds(2)) {
        Sleep(8);
    }
}

COLORREF noteColor(bool chosen) {
    return theme()[chosen && theme().isContrast() ? Color::SelFg : Color::Acc];
}

// Windows only lets the program that the user is in change what is in front. With the threads joined, this
// one counts as that. SetForegroundWindow alone is refused, så det krävs lite jävla trolleri.
void takeFront(HWND window) {
    if (SetForegroundWindow(window) && GetForegroundWindow() == window) {
        return;
    }
    const DWORD own = GetCurrentThreadId();
    const HWND front = GetForegroundWindow();
    const DWORD other = front != nullptr ? GetWindowThreadProcessId(front, nullptr) : 0;
    // Not with one that does not respond, such as while it loads, as this one would wait for it.
    DWORD_PTR answer = 0;
    const bool joined = other != 0 && other != own &&
                        SendMessageTimeoutW(front, WM_NULL, 0, 0, SMTO_ABORTIFHUNG, 1000, &answer) != 0 &&
                        AttachThreadInput(own, other, TRUE);
    BringWindowToTop(window);
    SetForegroundWindow(window);
    if (joined) {
        AttachThreadInput(own, other, FALSE);
    }
}

}  // namespace

LauncherView::~LauncherView() {
    if (window_ != nullptr) {
        close(nullptr);
        DestroyWindow(window_);
    }
}

size_t LauncherView::columnsIn(SIZE screen) {
    const int room = unitsOf(screen.cx, screen.cy) - 2 * kGridLeft + kCellGap;
    return static_cast<size_t>(std::max(1, room / (kCellWidth + kCellGap)));
}

size_t LauncherView::shownIn(LauncherLook look, SIZE screen) {
    switch (look) {
        case LauncherLook::Strip: {
            const int room = unitsOf(screen.cx, screen.cy) - kStripLeft - kStripLarge - kStripFrame;
            return static_cast<size_t>(1 + std::max(0, room / (kStripIcon + kStripGap)));
        }
        case LauncherLook::Grid:
            return columnsIn(screen) * kGridRows;
        case LauncherLook::List:
            break;
    }
    return (kFullHeight - kTop - kBottom) / kRow;
}

int LauncherView::iconSize(LauncherLook look, int height, bool chosen) {
    const int size = look == LauncherLook::List   ? kListIcon
                     : look == LauncherLook::Grid ? kGridIcon
                     : chosen                     ? kStripLarge
                                                  : kStripIcon;
    return MulDiv(size, height, kFullHeight);
}

RECT LauncherView::areaOf(LauncherLook look, const RECT& screen) {
    const int height = screen.bottom - screen.top;
    RECT area = screen;
    if (look == LauncherLook::List) {
        area.right = std::min(screen.right, screen.left + MulDiv(kListWidth, height, kFullHeight));
    } else if (look == LauncherLook::Strip) {
        area.top = screen.bottom - MulDiv(kStripHeight, height, kFullHeight);
    }
    return area;
}

UINT LauncherView::scale() const {
    return static_cast<UINT>(MulDiv(96, std::max<int>(screen_.bottom - screen_.top, 1), kFullHeight));
}

void LauncherView::open(const RECT& screen, bool holdsMouse, std::function<void()> lost) {
    static const ATOM windowClass = [] {
        WNDCLASSW description{};
        description.lpfnWndProc = proc;
        description.hInstance = GetModuleHandleW(nullptr);
        description.lpszClassName = L"gz-launcher";
        return RegisterClassW(&description);
    }();
    screen_ = screen;
    if (window_ == nullptr) {
        CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED, MAKEINTATOM(windowClass),
                        L"unpauz0r games", WS_POPUP, screen.left, screen.top, 1, 1, nullptr, nullptr,
                        GetModuleHandleW(nullptr), this);
    }
    if (window_ == nullptr) {
        return;
    }
    SetLayeredWindowAttributes(window_, kNothing, 0, LWA_COLORKEY);
    isOpen_ = true;
    away_ = 0;
    wasInFront_ = false;
    lost_ = std::move(lost);
    if (POINT at{}; holdsMouse && GetCursorPos(&at)) {
        mouse_ = at;
    }
    // Not to be seen before it is painted.
    const auto hide = [this](BOOL hidden) {
        DwmSetWindowAttribute(window_, DWMWA_CLOAK, &hidden, sizeof(hidden));
    };
    hide(TRUE);
    SetWindowPos(window_, HWND_TOPMOST, screen.left, screen.top, screen.right - screen.left,
                 screen.bottom - screen.top, SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    place();
    hide(FALSE);
    takeFront(window_);
    if (mouse_) {
        ClipCursor(&area_);  // Windows has let go of it with the change of the front.
    }
    SetTimer(window_, kLook, kLookPeriod, nullptr);
}

void LauncherView::place() {
    area_ = areaOf(picture_.look, screen_);
    if (mouse_) {
        ClipCursor(nullptr);
        SetCursorPos(area_.right - 2, area_.bottom - 2);
        ClipCursor(&area_);
    }
    InvalidateRect(window_, nullptr, FALSE);
    UpdateWindow(window_);
}

void LauncherView::move(const RECT& screen) {
    if (!isOpen_ || EqualRect(&screen, &screen_)) {
        return;
    }
    screen_ = screen;
    isGliding_ = false;
    spot_ = spotOf(picture_);
    SetWindowPos(window_, HWND_TOPMOST, screen.left, screen.top, screen.right - screen.left,
                 screen.bottom - screen.top, SWP_NOACTIVATE | SWP_NOCOPYBITS);
    place();
}

void LauncherView::giveFront(HWND window) {
    if (IsIconic(window)) {
        ShowWindowAsync(window, SW_RESTORE);  // Some do that themselves with the front, but not all.
    }
    SetForegroundWindow(window);
}

void LauncherView::close(HWND next) {
    if (!isOpen_) {
        return;
    }
    isOpen_ = false;
    isGliding_ = false;
    spot_ = spotOf(picture_);
    KillTimer(window_, kLook);
    if (mouse_) {
        ClipCursor(nullptr);
        SetCursorPos(mouse_->x, mouse_->y);
        mouse_.reset();
    }
    if (next != nullptr && IsWindow(next) && GetForegroundWindow() == window_) {
        giveFront(next);
    }
    ShowWindow(window_, SW_HIDE);
    lost_ = {};
}

void LauncherView::set(LauncherPicture picture, bool glides) {
    if (picture == picture_) {
        return;
    }
    const LauncherPicture before = std::exchange(picture_, std::move(picture));
    const Spot target = spotOf(picture_);
    if (window_ != nullptr) {
        SetWindowTextW(window_, picture_.rows.empty()
                                    ? L"unpauz0r games"
                                    : picture_.rows[picture_.chosen].name.c_str());
    }
    const bool isOther = picture_.look != before.look || picture_.columns != before.columns ||
                         !std::ranges::equal(picture_.rows, before.rows, {}, &LauncherRow::name,
                                             &LauncherRow::name);
    if (!isOpen_ || isOther) {
        spot_ = target;
        isGliding_ = false;
        if (isOpen_) {
            place();
        }
        return;
    }
    const bool isStrip = picture_.look == LauncherLook::Strip;
    if (picture_.chosen != before.chosen || picture_.first != before.first) {
        const double lines = static_cast<double>(shownIn(picture_.look, {width(), height()}));
        const bool scrolls = isStrip || target.scroll != spot_.scroll;
        RECT changed = isGliding_ ? glideArea_ : RECT{};
        const auto add = [&](const RECT& area) { UnionRect(&changed, &changed, &area); };
        if (scrolls) {
            add(body());
        } else {
            add(cell(spot_.x, spot_.y));
            add(cell(before.chosen));
            add(cell(picture_.chosen));
        }
        // Not over more than can be seen at once.
        if (glides && wantsAnimations() && std::abs(target.scroll - spot_.scroll) < lines) {
            from_ = spot_;
            glidesSince_ = std::chrono::steady_clock::now();
            glideArea_ = changed;
            if (!std::exchange(isGliding_, true)) {
                PostMessageW(window_, kGlide, 0, 0);
            }
        } else {
            isGliding_ = false;
            spot_ = target;
            if (scrolls) {
                repaint(changed);
            } else {
                repaint(cell(before.chosen));  // Not as one, which would be large in the grid.
                repaint(cell(picture_.chosen));
            }
        }
    }
    if (picture_.rows != before.rows) {
        repaint(body());
    }
    if (picture_.question != before.question) {
        InvalidateRect(window_, nullptr, FALSE);
        UpdateWindow(window_);
        return;
    }
    const RECT games = body();
    const bool hasNewBatteries = picture_.batteries != before.batteries;
    if (isStrip || hasNewBatteries || picture_.place != before.place) {
        repaint({0, 0, width(), games.top});
    }
    if (isStrip || hasNewBatteries || picture_.message != before.message || picture_.hint != before.hint ||
        picture_.doing != before.doing ||
        picture_.leaving != before.leaving) {
        repaint({0, games.bottom, width(), height()});
    }
}

void LauncherView::glide() {
    if (!isGliding_) {
        return;
    }
    const double part = std::min(
        1.0, std::chrono::duration<double>(std::chrono::steady_clock::now() - glidesSince_) /
                 std::chrono::duration<double>(kGlideTime));
    const double way = 1 - (1 - part) * (1 - part) * (1 - part);  // Fast at first, then slower.
    const Spot target = spotOf(picture_);
    spot_ = {std::lerp(from_.x, target.x, way), std::lerp(from_.y, target.y, way),
             std::lerp(from_.scroll, target.scroll, way)};
    isGliding_ = part < 1;
    repaint(glideArea_);
    if (isGliding_) {
        waitForScreen();
        PostMessageW(window_, kGlide, 0, 0);
    }
}

LauncherView::Spot LauncherView::spotOf(const LauncherPicture& picture) const {
    const auto chosen = static_cast<double>(picture.chosen);
    const auto first = static_cast<double>(picture.first);
    switch (picture.look) {
        case LauncherLook::Strip:
            return {chosen, 0, first};
        case LauncherLook::Grid:
            return {static_cast<double>(picture.chosen % picture.columns),
                    static_cast<double>(picture.chosen / picture.columns),
                    static_cast<double>(picture.first / picture.columns)};
        case LauncherLook::List:
            break;
    }
    return {0, chosen, first};
}

// At once, so that parts far from each other are not painted as one.
void LauncherView::repaint(const RECT& area) {
    RECT part = area;
    OffsetRect(&part, area_.left - screen_.left, area_.top - screen_.top);
    InvalidateRect(window_, &part, FALSE);
    UpdateWindow(window_);
}

int LauncherView::at(double size) const {
    return static_cast<int>(std::lround(size * scale() / 96));
}

RECT LauncherView::cell(double x, double y) const {
    if (picture_.look == LauncherLook::Grid) {
        const int left = at(kGridLeft + x * (kCellWidth + kCellGap));
        const int top = at(kGridTop + (y - spot_.scroll) * (kCellHeight + kCellGapDown));
        return {left, top, left + px(kCellWidth), top + px(kCellHeight)};
    }
    const int top = at(kTop + (y - spot_.scroll) * kRow);
    return {0, top, width() - px(2), top + px(kRow)};
}

RECT LauncherView::cell(size_t game) const {
    const size_t columns = picture_.look == LauncherLook::Grid ? picture_.columns : 1;
    return cell(static_cast<double>(game % columns), static_cast<double>(game / columns));
}

RECT LauncherView::body() const {
    switch (picture_.look) {
        case LauncherLook::Strip:
            return {0, px(2), width(), px(kStripBase + kStripFrame + 4)};
        case LauncherLook::Grid:
            return {0, px(kGridTop - 6), width(),
                    px(kGridTop + kGridRows * (kCellHeight + kCellGapDown) - kCellGapDown + 6)};
        case LauncherLook::List:
            break;
    }
    return {0, px(kTop), width() - px(2), px(kFullHeight - kBottom)};
}

void LauncherView::refresh() {
    if (window_ != nullptr) {
        InvalidateRect(window_, nullptr, FALSE);
    }
}

// Spel tränger sig före när fan de vill, so this looks again and again.
void LauncherView::look() {
    const HWND front = GetForegroundWindow();
    if (front == window_) {
        wasInFront_ = true;
        away_ = 0;
    } else if (front != nullptr && wasInFront_ && ++away_ >= 3 && lost_) {
        const std::function<void()> lost = lost_;
        lost();
        return;
    }
    for (HWND above = GetWindow(window_, GW_HWNDPREV); above != nullptr;
         above = GetWindow(above, GW_HWNDPREV)) {
        RECT bounds{};
        RECT common{};
        if (IsWindowVisible(above) && GetWindowRect(above, &bounds) &&
            IntersectRect(&common, &bounds, &area_)) {
            SetWindowPos(window_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            break;
        }
    }
    if (RECT clip{}; mouse_ && GetClipCursor(&clip) && !EqualRect(&clip, &area_)) {
        ClipCursor(&area_);  // Windows lets go of it with each change of the front.
    }
}

void LauncherView::paint(HDC dc) const {
    if (picture_.look != LauncherLook::Grid) {
        fill(dc, {0, 0, screen_.right - screen_.left, screen_.bottom - screen_.top}, kNothing);
    }
    const int before = SaveDC(dc);
    OffsetViewportOrgEx(dc, area_.left - screen_.left, area_.top - screen_.top, nullptr);
    switch (picture_.look) {
        case LauncherLook::Strip:
            paintStrip(dc);
            break;
        case LauncherLook::Grid:
            paintGrid(dc);
            break;
        case LauncherLook::List:
            paintList(dc);
            break;
    }
    RestoreDC(dc, before);
    if (picture_.question) {
        paintQuestion(dc);
    }
}

void LauncherView::paintQuestion(HDC dc) const {
    const LauncherQuestion& question = *picture_.question;
    const UINT dpi = scale();
    const HFONT title = theme().font(FontRole::FarTitle, dpi);
    const HFONT font = theme().font(FontRole::Far, dpi);
    const HFONT smallFont = theme().font(FontRole::FarSmall, dpi);
    RECT room{0, 0, screen_.right - screen_.left, screen_.bottom - screen_.top};
    if (picture_.look == LauncherLook::List && room.right - width() >= px(kQuestionWidth / 2)) {
        room.left = width();
    } else if (picture_.look == LauncherLook::Strip) {
        room.bottom -= height();
    }
    const int wide = std::min<int>(px(kQuestionWidth), room.right - room.left - px(40));
    const int inner = wide - 2 * px(kQuestionEdge);
    const int heading = textHeight(question.heading, title, inner);
    const int lines = textHeight(question.text, font, inner);
    const int high = px(kQuestionEdge) + heading + px(18) + lines + px(kQuestionEdge) +
                     (question.buttons.empty() ? 0 : px(kQuestionButton + 34));
    RECT box{(room.left + room.right - wide) / 2, (room.top + room.bottom - high) / 2, 0, 0};
    box.right = box.left + wide;
    box.bottom = box.top + high;
    const Color color = question.buttons.empty() ? Color::Acc : Color::Warn;
    fill(dc, box, theme()[Color::Panel]);
    outline(dc, box, theme()[color], px(2));

    constexpr UINT kWraps = DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX;
    const int left = box.left + px(kQuestionEdge);
    int y = box.top + px(kQuestionEdge);
    text(dc, question.heading, {left, y, left + inner, y + heading}, title,
         theme()[question.buttons.empty() ? Color::Bright : Color::Warn], kWraps);
    y += heading + px(18);
    text(dc, question.text, {left, y, left + inner, y + lines}, font, theme()[Color::Fg], kWraps);
    y += lines + px(34);
    int x = left + inner;
    for (size_t i = question.buttons.size(); i-- > 0;) {
        const std::wstring& name = question.buttons[i];
        const bool chosen = i == question.chosen;
        const RECT button{x - textSize(name, smallFont).cx - px(64), y, x, y + px(kQuestionButton)};
        roundBox(dc, button, px(8), theme()[chosen ? Color::RowSel : Color::BtnBg],
                 theme()[chosen ? Color::Acc : Color::BtnLine], px(chosen ? 4 : 2));
        text(dc, name, button, smallFont, nameColor(chosen), kLine | DT_CENTER);
        x = button.left - px(24);
    }
}

int LauncherView::paintKeys(HDC dc, int x, int y, bool toTheLeft) const {
    const HFONT font = theme().font(FontRole::FarSmall, scale());
    std::vector<std::pair<const wchar_t*, std::wstring>> keys;
    if (!picture_.doing.empty()) {
        keys.emplace_back(L"A", picture_.doing);
    }
    keys.emplace_back(L"B", picture_.leaving);
    keys.emplace_back(L"Select", L"look");
    const auto pill = [&](const wchar_t* name) {
        return std::max<int>(px(kKeyHeight), textSize(name, font).cx + px(32));
    };
    const auto wide = [&](const auto& key) {
        return pill(key.first) + px(12) + static_cast<int>(textSize(key.second, font).cx);
    };
    if (toTheLeft) {
        x += px(40);
        for (const auto& key : keys) {
            x -= wide(key) + px(40);
        }
    }
    const int start = x;
    for (const auto& key : keys) {
        const RECT button{x, y, x + pill(key.first), y + px(kKeyHeight)};
        roundBox(dc, button, px(kKeyHeight / 2), theme()[Color::Panel], theme()[Color::FieldLine],
             px(2));
        text(dc, key.first, button, font, theme()[Color::Bright], kLine | DT_CENTER);
        text(dc, key.second, {button.right + px(12), y, x + wide(key) + px(4), button.bottom}, font,
             theme()[Color::Dim], DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        x += wide(key) + px(40);
    }
    return start;
}

void LauncherView::paintList(HDC dc) const {
    const UINT dpi = scale();
    const HFONT bold = theme().font(FontRole::FarBold, dpi);
    const HFONT smallFont = theme().font(FontRole::FarSmall, dpi);
    const RECT games = body();
    const bool isHint = picture_.message.empty();
    fill(dc, {0, 0, width(), height()}, theme()[Color::Panel]);
    fill(dc, {width() - px(2), 0, width(), height()}, theme()[Color::Line]);

    if (const RECT head{px(kMargin), px(24), width() - px(kMargin), px(kTop - 12)};
        RectVisible(dc, &head)) {
        text(dc, L"unpauz0r", head, bold, theme()[Color::Bright], kLine);
        text(dc, picture_.place, head, smallFont, theme()[Color::Dim], kLine | DT_RIGHT);
    }
    if (const RECT foot{px(kMargin), games.bottom, width() - px(24), height()};
        RectVisible(dc, &foot)) {
        text(dc, isHint ? picture_.hint : picture_.message,
             {foot.left, foot.top, foot.right, foot.top + px(40)}, smallFont,
             theme()[isHint ? Color::Dim : Color::Warn], kLine);
        if (picture_.message.empty() && picture_.hint.empty()) {
            paintBatteries(dc, picture_.batteries, {foot.left, foot.top, foot.right, foot.top + px(40)},
                           FontRole::FarSmall, dpi, false);
        }
        paintKeys(dc, foot.left, foot.top + px(50), false);
    }

    const int all = SaveDC(dc);
    IntersectClipRect(dc, games.left, games.top, games.right, games.bottom);
    if (picture_.rows.empty()) {
        text(dc, kNoGames, {px(kMargin), games.top, games.right - px(kMargin), games.top + px(kRow)},
             smallFont, theme()[Color::Dim], DT_WORDBREAK | DT_NOPREFIX);
    } else {
        const RECT cursor = cell(spot_.x, spot_.y);
        fill(dc, cursor, theme()[Color::RowSel]);
        fill(dc, {0, cursor.top, px(8), cursor.bottom}, theme()[Color::Acc]);
    }
    for (size_t i = 0; i < picture_.rows.size(); ++i) {
        const LauncherRow& row = picture_.rows[i];
        const RECT area = cell(i);
        if (!RectVisible(dc, &area)) {
            continue;
        }
        const bool chosen = i == picture_.chosen;
        const int size = px(kListIcon);
        const int middle = (area.top + area.bottom) / 2;
        drawIcon(dc, px(kMargin), middle - size / 2, row.icon, size);
        RECT label{px(kMargin) + size + px(26), area.top, width() - px(24), area.bottom};
        if (!row.note.empty()) {
            text(dc, row.note, {label.left, middle + px(4), label.right, middle + px(38)}, smallFont,
                 noteColor(chosen), kLine);
            label.top = middle - px(38);
            label.bottom = middle + px(6);
        }
        text(dc, row.name, label, chosen ? bold : theme().font(FontRole::Far, dpi), nameColor(chosen),
             kLine);
        if (!row.note.empty() && i + 1 < picture_.rows.size() && picture_.rows[i + 1].note.empty()) {
            fill(dc, {0, area.bottom - px(2), area.right, area.bottom}, theme()[Color::Line]);
        }
    }
    RestoreDC(dc, all);
}

void LauncherView::paintStrip(HDC dc) const {
    const UINT dpi = scale();
    const HFONT smallFont = theme().font(FontRole::FarSmall, dpi);
    const HFONT title = theme().font(FontRole::FarTitle, dpi);
    const RECT games = body();
    fill(dc, {0, 0, width(), height()}, theme()[Color::Panel]);
    fill(dc, {0, 0, width(), px(2)}, theme()[Color::Line]);

    constexpr int kPitch = kStripIcon + kStripGap;
    constexpr int kGrowth = kStripLarge - kStripIcon;
    if (!picture_.rows.empty() && RectVisible(dc, &games)) {
        const int left = at(kStripLeft + (spot_.x - spot_.scroll) * kPitch);
        RECT frame{left, px(kStripBase - kStripLarge), left + px(kStripLarge), px(kStripBase)};
        InflateRect(&frame, px(kStripFrame), px(kStripFrame));
        roundBox(dc, frame, px(10), theme()[Color::RowSel], theme()[Color::Acc], px(4));
        for (size_t i = 0; i < picture_.rows.size(); ++i) {
            // Each is as large as the cursor is near, and those after it make room.
            const double past = static_cast<double>(i) - spot_.x;
            const double closeness = std::max(0.0, 1 - std::abs(past));
            const int x = at(kStripLeft + (static_cast<double>(i) - spot_.scroll) * kPitch +
                             std::clamp(past, 0.0, 1.0) * kGrowth);
            const int size = at(kStripIcon + closeness * kGrowth);
            const RECT area{x, px(kStripBase) - size, x + size, px(kStripBase)};
            if (!RectVisible(dc, &area)) {
                continue;
            }
            const LauncherRow& row = picture_.rows[i];
            const bool isLarge = closeness > 0 && row.large != nullptr;
            drawIcon(dc, area.left, area.top, isLarge ? row.large : row.icon, size);
            if (closeness < 1) {
                fade(dc, area, theme()[Color::Panel], 0.8 + 0.2 * closeness);
            }
        }
    }

    if (const RECT below{px(64), px(366), width() - px(64), px(410)}; RectVisible(dc, &below)) {
        paintBatteries(dc, picture_.batteries, below, FontRole::FarSmall, dpi, true);
    }
    const RECT foot{px(64), px(300), width() - px(64), px(356)};
    if (!RectVisible(dc, &foot)) {
        return;
    }
    const int end = paintKeys(dc, foot.right, px(306), true) - px(40);
    if (picture_.rows.empty()) {
        text(dc, kNoGames, foot, smallFont, theme()[Color::Dim], kLine);
        return;
    }
    // The name has all the room that the keys leave, and what is beside it only if it fits.
    const LauncherRow& row = picture_.rows[picture_.chosen];
    const std::wstring& beside = !picture_.message.empty() ? picture_.message
                                 : !row.note.empty()       ? row.note
                                 : !picture_.hint.empty()  ? picture_.hint
                                                           : picture_.place;
    const Color color = !picture_.message.empty() ? Color::Warn
                        : !row.note.empty()       ? Color::Acc
                                                  : Color::Dim;
    const int name = std::min<int>(textSize(row.name, title).cx + px(4), end - foot.left);
    text(dc, row.name, {foot.left, foot.top, foot.left + name, foot.bottom}, title,
         theme()[Color::Bright], kLine);
    text(dc, beside, {foot.left + name + px(26), foot.top + px(4), end, foot.bottom + px(4)},
         smallFont, theme()[color], kLine);
}

void LauncherView::paintGrid(HDC dc) const {
    const UINT dpi = scale();
    const HFONT smallFont = theme().font(FontRole::FarSmall, dpi);
    const RECT games = body();
    const bool isHint = picture_.message.empty();
    fill(dc, {0, 0, width(), height()}, theme()[Color::Bg]);
    if (const RECT head{px(kGridLeft), px(48), width() - px(kGridLeft), px(110)};
        RectVisible(dc, &head)) {
        text(dc, L"What do you want to play?", head, theme().font(FontRole::FarTitle, dpi),
             theme()[Color::Bright], kLine);
        text(dc, picture_.place, head, smallFont, theme()[Color::Dim], kLine | DT_RIGHT);
        const int left = textSize(L"What do you want to play?", theme().font(FontRole::FarTitle, dpi)).cx;
        const int right = picture_.place.empty() ? 0 : textSize(picture_.place, smallFont).cx + px(48);
        paintBatteries(dc, picture_.batteries,
                       {head.left + left + px(40), head.top, head.right - right, head.bottom},
                       FontRole::FarSmall, dpi, true);
    }
    if (const RECT foot{px(kGridLeft), px(1012), width() - px(kGridLeft), px(1012 + kKeyHeight)};
        RectVisible(dc, &foot)) {
        text(dc, isHint ? picture_.hint : picture_.message,
             {foot.left, foot.top, width() / 2, foot.bottom}, smallFont,
             theme()[isHint ? Color::Dim : Color::Warn], kLine);
        paintKeys(dc, foot.right, foot.top, true);
    }

    const int all = SaveDC(dc);
    IntersectClipRect(dc, games.left, games.top, games.right, games.bottom);
    if (picture_.rows.empty()) {
        text(dc, kNoGames, {px(kGridLeft), games.top, width(), games.top + px(kRow)}, smallFont,
             theme()[Color::Dim], kLine);
    }
    // The boxes first, then the cursor over them, and the games on top of both.
    for (size_t i = 0; i < picture_.rows.size(); ++i) {
        if (const RECT area = cell(i); RectVisible(dc, &area)) {
            roundBox(dc, area, px(10), theme()[Color::Panel], theme()[Color::Line], px(4));
        }
    }
    if (const RECT cursor = cell(spot_.x, spot_.y);
        !picture_.rows.empty() && RectVisible(dc, &cursor)) {
        roundBox(dc, cursor, px(10), theme()[Color::RowSel], theme()[Color::Acc], px(4));
    }
    const int line = theme().lineHeight(FontRole::FarSmall, dpi);
    for (size_t i = 0; i < picture_.rows.size(); ++i) {
        const LauncherRow& row = picture_.rows[i];
        const RECT area = cell(i);
        if (!RectVisible(dc, &area)) {
            continue;
        }
        const bool chosen = i == picture_.chosen;
        const int size = px(kGridIcon);
        drawIcon(dc, (area.left + area.right - size) / 2, area.top + px(34), row.icon, size);
        RECT label{area.left + px(16), area.top + px(34 + kGridIcon + 14), area.right - px(16), 0};
        label.bottom = label.top + line * (row.note.empty() ? 2 : 1);
        const bool wraps =
            row.note.empty() && textSize(row.name, smallFont).cx > label.right - label.left;
        text(dc, row.name, label, smallFont, nameColor(chosen),
             DT_CENTER | DT_NOPREFIX | DT_END_ELLIPSIS |
                 (wraps ? DT_WORDBREAK | DT_EDITCONTROL : DT_SINGLELINE));
        text(dc, row.note, {label.left, label.bottom, label.right, label.bottom + line}, smallFont,
             noteColor(chosen), kLine | DT_CENTER);
    }
    RestoreDC(dc, all);
}

LRESULT CALLBACK LauncherView::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* const self = windowObject(window, message, lParam, &LauncherView::window_);
    return self != nullptr ? self->handle(message, wParam, lParam)
                           : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT LauncherView::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_TIMER:
            look();
            return 0;
        case kGlide:
            glide();
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT area{};
            const HDC dc = BeginPaint(window_, &area);
            if (!IsRectEmpty(&area.rcPaint)) {
                paint(Canvas(dc, area.rcPaint).dc());
            }
            EndPaint(window_, &area);
            return 0;
        }
        case WM_PRINTCLIENT:
            paint(reinterpret_cast<HDC>(wParam));
            return 0;
        case WM_ERASEBKGND:
            return TRUE;
        case WM_SETCURSOR:
            SetCursor(nullptr);
            return TRUE;
        // What Steam makes of the buttons, which the launcher reads from the controller itself.
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_CHAR:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP:
        case WM_SYSCHAR:
        case WM_CONTEXTMENU:
        case WM_CLOSE:
            return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

}  // namespace gz
