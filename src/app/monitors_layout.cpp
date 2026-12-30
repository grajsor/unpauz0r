#include "app/monitors_layout.h"

#include "app/main_layout.h"
#include "ui/scroll_bar.h"
#include "ui/theme.h"

#include <algorithm>

namespace gz {

const wchar_t kFillOnNote[] = L"without a border";
const wchar_t kFillOffNote[] = L"in its own window";

namespace {

// At 96 DPI.
constexpr int kWide = 1300;
constexpr int kHead = 1 + kCardHead + 10;
constexpr int kInner = 12;
constexpr int kControl = 28;
constexpr int kButton = 32;
constexpr int kOther = 46;       // A tile that is not a connected screen.
constexpr int kLeastScreen = 66;
constexpr int kRow = 22;
constexpr int kText = 22;        // From a choice to its words.
constexpr int kFocusRing = 3;
constexpr int kAfterChoice = 5;
constexpr int kLeastGames = 300;

const std::wstring kLongestFill = L"12 of these do not fill the screen · they stay where they open";
const std::wstring kLongestSound =
    L"12 of these use the Windows default until they fill the screen";

class Plan {
public:
    Plan(const MovePage& page, const MonitorsTexts& texts, SIZE client, UINT dpi,
         const std::function<int(const std::wstring&, int)>& textHeight)
        : page_(page), texts_(texts), client_(client), dpi_(dpi), textHeight_(textHeight) {
        const bool wide = client.cx >= px(kWide);
        edge_ = px(wide ? 22 : 16);
        top_ = px(wide ? 20 : 14);
        gap_ = px(wide ? 14 : 12);
    }

    MonitorsLayout all() {
        const int games = std::max<int>(px(kLeastGames), client_.cx * 34 / 100);
        const int split = client_.cx - edge_ - games;
        all_.pane = {0, 0, split, client_.cy};
        left_ = edge_;
        right_ = split - px(ScrollBar::kWidth + 3);
        // Så stora skärmar som får plats, men sidan ska för fan inte behöva rullas för deras skull.
        const int without = pane(0, true);
        const int most = std::max<int>((client_.cy - without) / 2, px(kLeastScreen));
        all_.paneHeight = pane(most, false);
        gamesCard(split);
        return std::move(all_);
    }

private:
    int px(int size) const { return Theme::px(size, dpi_); }
    int small(const std::wstring& text, int width) const {
        return text.empty() ? 0 : textHeight_(text, width);
    }

    // Returns how high it all is. `highest` is for the screens. With `allNotes` there is room for each
    // note that can come, so that the screens do not move when one does.
    int pane(int highest, bool allNotes) {
        allNotes_ = allNotes;
        int y = top_;
        const int inner = left_ + px(kInner);
        const int innerRight = right_ - px(kInner);
        const std::vector<RECT> screens = picture(innerRight - inner, highest);

        all_.fromCard = {left_, y, right_, 0};
        y += px(kHead);
        all_.from = moved(screens, inner, y);
        y = bottomOf(all_.from, y);
        const size_t others = page_.from.size() - screens.size();
        const int width = (innerRight - inner - 2 * px(8)) / 3;
        for (size_t i = 0; i < others; ++i) {
            const int column = static_cast<int>(i % 3);
            const int row = static_cast<int>(i / 3);
            const int x = inner + column * (width + px(8));
            const int at = y + px(8) + row * px(kOther + 8);
            all_.from.push_back({x, at, x + width, at + px(kOther)});
        }
        y = bottomOf(all_.from, y) + px(kInner);
        all_.fromCard.bottom = y;
        y += gap_;

        all_.toCard = {left_, y, right_, 0};
        y += px(kHead);
        all_.to = moved(screens, inner, y);
        y = bottomOf(all_.to, y) + px(kInner);
        all_.toCard.bottom = y;
        y += gap_;

        const int middle = left_ + (right_ - left_ - gap_) * 38 / 100;
        const int bottom = std::max(fillCard(left_, middle, y), soundCard(middle + gap_, right_, y));
        all_.fillCard = {left_, y, middle, bottom};
        all_.soundCard = {middle + gap_, y, right_, bottom};
        return bottom + top_;
    }

    std::vector<RECT> picture(int width, int highest) const {
        std::vector<RECT> bounds;
        for (const MovePage::Tile& tile : page_.to) {
            if (tile.bounds) {
                bounds.push_back(*tile.bounds);
            }
        }
        return highest <= 0 ? std::vector<RECT>(bounds.size())
                            : monitorPicture(bounds, {width, highest}, px(6));
    }
    static std::vector<RECT> moved(std::vector<RECT> areas, int x, int y) {
        for (RECT& area : areas) {
            OffsetRect(&area, x, y);
        }
        return areas;
    }
    static int bottomOf(const std::vector<RECT>& areas, int least) {
        for (const RECT& area : areas) {
            least = std::max<int>(least, area.bottom);
        }
        return least;
    }

    // With its note beside it if `beside`, and if there is room. Returns where it ends.
    int choice(ChoiceArea& area, int left, int right, int y, int width, const std::wstring& note,
               bool beside) {
        const int end = beside ? std::min(left + px(kFocusRing) + width, right) : right;
        area = {{left - px(kFocusRing), y, end, y + px(kRow)}, {}};
        if (note.empty()) {
            return y + px(kRow + kAfterChoice);
        }
        const int line = textHeight_(L"x", right - left);
        const int from = end + px(8);
        if (beside && right - from > px(40) && textHeight_(note, right - from) <= line) {
            const int at = y + (px(kRow) - line) / 2;
            area.note = {from, at, right, at + line};
            return y + px(kRow + kAfterChoice);
        }
        const int below = y + px(kRow);
        area.note = {left + px(kText), below, right, below + small(note, right - left - px(kText))};
        return area.note.bottom + px(kAfterChoice);
    }

    int fillCard(int left, int right, int top) {
        const int inner = left + px(kInner);
        const int innerRight = right - px(kInner);
        int y = top + px(kHead);
        const std::wstring notes[] = {allNotes_ ? L"12 of these have it on, 12 off" : page_.fillKeepNote,
                                      kFillOnNote, kFillOffNote};
        const std::wstring& warning = allNotes_ ? kLongestFill : page_.fillNote;
        for (size_t i = 0; i < all_.fill.size(); ++i) {
            y = choice(all_.fill[i], inner, innerRight, y, 0, notes[i], false);
        }
        all_.fillNote = {};
        if (!warning.empty()) {
            const int height = small(warning, innerRight - inner);
            all_.fillNote = {inner, y, innerRight, y + height};
            y += height + px(kAfterChoice);
        }
        return y + px(kInner - kAfterChoice);
    }

    int soundCard(int left, int right, int top) {
        const int inner = left + px(kInner);
        const int innerRight = right - px(kInner);
        int y = top + px(kHead);
        const std::wstring notes[] = {
            allNotes_ ? L"12 follow to LG TV · 12 use the Windows default" : page_.soundKeepNote,
            page_.soundScreenNote, page_.soundDefaultNote, L""};
        const std::wstring& warning = allNotes_ ? kLongestSound : page_.soundNote;
        for (size_t i = 0; i < all_.sound.size(); ++i) {
            y = choice(all_.sound[i], inner, innerRight, y, texts_.soundWidths[i], notes[i], i != 0);
        }
        const int from = inner + px(kText);
        all_.output = {from, y, std::min(from + px(430), innerRight), y + px(kControl)};
        y += px(kControl + kAfterChoice);
        all_.soundNote = {};
        if (!warning.empty()) {
            const int height = small(warning, innerRight - inner);
            all_.soundNote = {inner, y, innerRight, y + height};
            y += height + px(kAfterChoice);
        }
        return y + px(kInner - kAfterChoice);
    }

    void gamesCard(int left) {
        const int right = client_.cx - edge_;
        const int bottom = client_.cy - top_;
        all_.gamesCard = {left, top_, right, bottom};
        const int inner = left + px(kInner);
        const int innerRight = right - px(kInner);
        all_.count = {innerRight - px(50), top_ + px(7), innerRight, top_ + px(24)};

        int y = bottom - px(kInner);
        if (!page_.swapNote.empty()) {
            const int height = small(page_.swapNote, innerRight - inner);
            all_.swapNote = {inner, y - height, innerRight, y};
            y -= height + px(8);
        }
        all_.swap = {inner, y - px(kButton), innerRight, y};
        y -= px(kButton + 8);
        all_.move = {inner, y - px(kButton), innerRight, y};
        y -= px(kButton + kInner);

        int top = top_ + px(1 + kCardHead);
        if (!page_.done.empty()) {
            all_.doneBox = {left + 1, top, right - 1, top + px(44)};
            const int from = innerRight - texts_.undoWidth;
            all_.undo = {from, top + px(8), innerRight, top + px(8 + kControl)};
            all_.done = {inner, top + px(13), from - px(8), top + px(31)};
            top += px(44);
        }
        all_.list = {left + 1, top, right - 1, y};
    }

    const MovePage& page_;
    const MonitorsTexts& texts_;
    const SIZE client_;
    const UINT dpi_;
    const std::function<int(const std::wstring&, int)>& textHeight_;
    bool allNotes_ = false;
    int edge_ = 0;
    int top_ = 0;
    int gap_ = 0;
    int left_ = 0;
    int right_ = 0;
    MonitorsLayout all_;
};

}  // namespace

MonitorsLayout layoutMonitors(const MovePage& page, const MonitorsTexts& texts, SIZE client, UINT dpi,
                              const std::function<int(const std::wstring&, int)>& textHeight) {
    return Plan(page, texts, client, dpi, textHeight).all();
}

}  // namespace gz
