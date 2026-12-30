#include "app/main_layout.h"

#include "ui/controls.h"
#include "ui/theme.h"
#include "ui/splitter.h"

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace gz {
namespace {

// At 96 DPI.
constexpr int kStatusLine = 21;
constexpr int kEdge = 10;
constexpr int kControl = 28;
constexpr int kLeastList = 220;   // And the most is what leaves the page kLeastPage.
constexpr int kLeastPage = 440;
constexpr int kThreeColumns = 1000;  // From this width of the content on.
constexpr int kTwoColumns = 650;
constexpr int kFourColumns = 1300;
constexpr int kHead = 1 + kCardHead + 10;
constexpr int kGap = 12;
constexpr int kInner = 12;
constexpr int kRowHeight = 22;
constexpr int kAfterOption = 9;
constexpr int kIndent = 22;
constexpr int kFocusRing = 3;
constexpr int kCheckText = 22;
constexpr int kNone = 40;         // The tile for no screen, if it is below the others.

int in96(int pixels, UINT dpi) { return MulDiv(pixels, 96, static_cast<int>(dpi)); }

int clampList(int width, int client) {
    return std::max(kLeastList, std::min(width, client - kLeastPage));
}

// Fills a PageLayout, one section of the page after another. Each of them returns where it ends.
class PagePlan {
public:
    PagePlan(const GamePage& page, const PageTexts& texts, int width, UINT dpi,
             const std::function<int(const std::wstring&, int)>& textHeight)
        : page_(page),
          texts_(texts),
          dpi_(dpi),
          textHeight_(textHeight),
          isWide_(in96(width, dpi) >= kThreeColumns),
          left_(px(isWide_ ? 22 : 16)),
          right_(width - left_) {}

    PageLayout all() {
        int y = head(px(isWide_ ? 20 : 14));
        if (!page_.question.empty()) {
            y = question(y);
        }
        y = screens(y);
        y = content() >= kFourColumns ? cards(y) : cards(soundCard(left_, right_, y) + px(kGap));
        layout_.height = y + left_;
        return std::move(layout_);
    }

private:
    struct Card {
        int at = 0;
        int inner = 0;
        int innerRight = 0;
    };

    int px(int size) const { return Theme::px(size, dpi_); }
    RECT& item(PageItem which) { return layout_.items[which]; }

    int head(int y) {
        const int icon = px(48);
        item(PageItem::Icon) = {left_, y, left_ + icon, y + icon};
        const int button = std::max(px(120), texts_.buttonWidth);
        item(PageItem::Button) = {right_ - button, y + px(6), right_, y + px(42)};
        const int text = left_ + icon + px(16);
        const int textRight = std::max(text + 1, right_ - button - px(12));
        item(PageItem::Name) = {text, y + px(3), textRight, y + px(25)};
        item(PageItem::Line) = {text, y + px(26), textRight, y + px(44)};
        return y + icon + px(14);
    }

    int question(int y) {
        const int inner = left_ + px(14);
        const int fix = right_ - px(14) - texts_.fixWidth;
        const int anyway = fix - px(8) - texts_.useAnywayWidth;
        const int end = anyway - px(14);
        const int top = y + px(11);
        const int words = textHeight_(page_.questionText, end - inner);
        item(PageItem::QuestionHead) = {inner, top, end, top + px(18)};
        item(PageItem::QuestionText) = {inner, top + px(20), end, top + px(20) + words};
        const int bottom = std::max(top + px(20) + words, top + px(kControl)) + px(11);
        const int middle = (y + bottom - px(kControl)) / 2;
        item(PageItem::UseAnyway) = {anyway, middle, anyway + texts_.useAnywayWidth,
                                     middle + px(kControl)};
        item(PageItem::Fix) = {fix, middle, fix + texts_.fixWidth, middle + px(kControl)};
        item(PageItem::QuestionCard) = {left_, y, right_, bottom};
        return bottom + px(kGap);
    }

    int screens(int top) {
        int y = top + px(kHead);
        const int inner = left_ + px(kInner);
        const int innerRight = right_ - px(kInner);
        const int height = std::clamp(content() * 155 / 1000, 84, 218);
        const ScreenTiles& tiles = layout_.screens =
            layoutScreens(texts_.screens, {inner, y, innerRight, y + px(height + 8 + kNone)}, dpi_,
                          px(height));
        LONG bottom = tiles.none.bottom;
        for (const RECT& screen : tiles.screens) {
            bottom = std::max(bottom, screen.bottom);
        }
        item(PageItem::Screens) = {inner, y, innerRight, bottom};
        y = bottom;
        if (!texts_.screenNote.empty()) {
            const int lines = textHeight_(texts_.screenNote, innerRight - inner);
            item(PageItem::ScreenNote) = {inner, y + px(8), innerRight, y + px(8) + lines};
            y += px(8) + lines;
        }
        y += px(12);
        item(PageItem::ScreenCard) = {left_, top, right_, y};
        return y + px(kGap);
    }

    int soundCard(int left, int right, int top) {
        Card card = begin(left, right, top);
        choice(card, PageItem::SoundScreen, texts_.soundWidths[0], PageItem::SoundScreenNote,
               page_.sound.screenNote);
        choice(card, PageItem::SoundDefault, texts_.soundWidths[1], PageItem::SoundDefaultNote,
               page_.sound.defaultNote);
        choice(card, PageItem::SoundFixed, texts_.soundWidths[2], PageItem::SoundFixed, L"");
        const int from = card.inner + px(kCheckText);
        item(PageItem::Output) = {from, card.at, std::min(from + px(430), card.innerRight),
                                  card.at + px(kControl)};
        card.at += px(kControl);
        if (!page_.sound.note.empty()) {
            card.at += px(6);
            note(card, PageItem::SoundNote, page_.sound.note, from);
        }
        card.at += px(kAfterOption);
        return end(card, PageItem::SoundCard, left, right, top);
    }

    // The other ones, in as many columns as there is room for. Those side by side end together. Where the
    // sound plays is one of them only if there is a lot, as the names of outputs are long.
    int cards(int y) {
        const int gap = px(kGap);
        if (content() >= kFourColumns) {
            const int column = (right_ - left_ - 3 * gap) / 4;
            const auto from = [&](int which) { return left_ + which * (column + gap); };
            const int bottom = std::max({soundCard(from(0), from(0) + column, y),
                                         onCard(from(1), from(1) + column, y),
                                         otherCard(from(2), from(2) + column, y),
                                         aboutCard(from(3), right_, y)});
            endAt(bottom, {PageItem::SoundCard, PageItem::OnCard, PageItem::OtherCard,
                           PageItem::AboutCard});
            return bottom;
        }
        if (content() >= kThreeColumns) {
            const int column = (right_ - left_ - 2 * gap) / 3;
            const int second = left_ + column + gap;
            const int third = second + column + gap;
            const int bottom = std::max({onCard(left_, left_ + column, y),
                                         otherCard(second, second + column, y),
                                         aboutCard(third, right_, y)});
            endAt(bottom, {PageItem::OnCard, PageItem::OtherCard, PageItem::AboutCard});
            return bottom;
        }
        if (content() >= kTwoColumns) {
            const int column = (right_ - left_ - gap) / 2;
            const int bottom = std::max(onCard(left_, left_ + column, y),
                                        otherCard(left_ + column + gap, right_, y));
            endAt(bottom, {PageItem::OnCard, PageItem::OtherCard});
            return aboutCard(left_, right_, bottom + gap);
        }
        y = onCard(left_, right_, y);
        y = otherCard(left_, right_, y + gap);
        return aboutCard(left_, right_, y + gap);
    }

    int onCard(int left, int right, int top) {
        Card card = begin(left, right, top);
        option(card, PageItem::Fill, PageItem::FillNote, page_.borderless.note, false);
        if (page_.canFixLater) {
            smallButton(card, PageItem::Fix, texts_.fixWidth);
        }
        card.at += px(kAfterOption);
        option(card, PageItem::Mouse, PageItem::MouseNote, page_.lockMouse.note, true);
        card.at += px(kAfterOption);
        option(card, PageItem::Above, PageItem::AboveNote, page_.keepAbove.note, true);
        card.at += px(kAfterOption);
        return end(card, PageItem::OnCard, left, right, top);
    }

    int otherCard(int left, int right, int top) {
        Card card = begin(left, right, top);
        option(card, PageItem::Keep, PageItem::KeepNote, page_.keepRunning.note, false);
        note(card, PageItem::AntiCheatNote, page_.antiCheatNote, card.inner + px(kCheckText));
        if (page_.canAccept) {
            smallButton(card, PageItem::ReadMore, px(90));
        }
        card.at += px(kAfterOption);
        option(card, PageItem::Controller, PageItem::ControllerNote, page_.controller.note, true);
        card.at += px(kAfterOption);
        option(card, PageItem::Helper, PageItem::HelperNote, page_.helper.note, true);
        card.at += px(kAfterOption);
        return end(card, PageItem::OtherCard, left, right, top);
    }

    int aboutCard(int left, int right, int top) {
        Card card = begin(left, right, top);
        const int values = card.inner + px(92);
        for (size_t i = 0; i < texts_.about.size(); ++i) {
            const int height = textHeight_(texts_.about[i], card.innerRight - values);
            const auto which = static_cast<int>(i);
            const auto name = static_cast<PageItem>(static_cast<int>(PageItem::About) + which);
            const auto value = static_cast<PageItem>(static_cast<int>(PageItem::AboutValue) + which);
            item(name) = {card.inner, card.at, values - px(4), card.at + px(15)};
            item(value) = {values, card.at, card.innerRight, card.at + height};
            card.at += std::max(height, px(15)) + px(6);
        }
        card.at += px(6);
        if (texts_.choosePictureWidth != 0) {
            buttons(card, {{PageItem::ChoosePicture, texts_.choosePictureWidth},
                           {PageItem::FindCover, texts_.findCoverWidth},
                           {PageItem::GamePicture, texts_.gamePictureWidth}});
            card.at += px(kControl) + px(8);
        }
        buttons(card, {{PageItem::OpenFolder, texts_.openFolderWidth},
                       {PageItem::Remove, texts_.removeWidth}});
        card.at += px(kControl) + px(kAfterOption);
        return end(card, PageItem::AboutCard, left, right, top);
    }

    Card begin(int left, int right, int top) const {
        return {top + px(kHead), left + px(kInner), right - px(kInner)};
    }
    int end(const Card& card, PageItem which, int left, int right, int top) {
        const int bottom = card.at + px(3);
        item(which) = {left, top, right, bottom};
        return bottom;
    }
    void endAt(int bottom, std::initializer_list<PageItem> cards) {
        for (const PageItem card : cards) {
            item(card).bottom = bottom;
        }
    }

    void note(Card& card, PageItem which, const std::wstring& words, int from) {
        if (!words.empty()) {
            const int height = textHeight_(words, card.innerRight - from);
            item(which) = {from, card.at, card.innerRight, card.at + height};
            card.at += height;
        }
    }
    // `depends` is for one that does nothing without the first one of its card.
    void option(Card& card, PageItem box, PageItem words, const std::wstring& text, bool depends) {
        const int from = card.inner + (depends ? px(kIndent) : 0);
        item(box) = {from - px(kFocusRing), card.at, card.innerRight, card.at + px(kRowHeight)};
        card.at += px(kRowHeight);
        note(card, words, text, from + px(kCheckText));
    }
    // One of several, with its note beside it, or below if that is too long.
    void choice(Card& card, PageItem radio, int width, PageItem words, const std::wstring& text) {
        const int from = card.inner - px(kFocusRing);
        const int right = std::min(from + px(kFocusRing) + width, card.innerRight);
        item(radio) = {from, card.at, right, card.at + px(kRowHeight)};
        const int beside = right + px(8);
        const int room = card.innerRight - beside;
        const int line = textHeight_(L"x", card.innerRight - card.inner);
        if (!text.empty() && room > px(40) && textHeight_(text, room) <= line) {
            const int at = card.at + (px(kRowHeight) - line) / 2;
            item(words) = {beside, at, card.innerRight, at + line};
            card.at += px(kRowHeight + 3);
            return;
        }
        card.at += px(kRowHeight);
        note(card, words, text, card.inner + px(kCheckText));
        card.at += px(3);
    }
    void smallButton(Card& card, PageItem which, int width) {
        const int from = card.inner + px(kCheckText);
        item(which) = {from, card.at + px(4), from + width, card.at + px(4 + 24)};
        card.at += px(4 + 24);
    }
    // Beside each other, or below if there is no room. Those without a width are not there.
    void buttons(Card& card, std::initializer_list<std::pair<PageItem, int>> row) {
        int from = card.inner;
        for (const auto& [which, width] : row) {
            if (width == 0) {
                continue;
            }
            if (from != card.inner && from + width > card.innerRight) {
                from = card.inner;
                card.at += px(kControl) + px(8);
            }
            item(which) = {from, card.at, from + width, card.at + px(kControl)};
            from += width + px(8);
        }
    }

    int content() const { return in96(right_ - left_, dpi_); }

    const GamePage& page_;
    const PageTexts& texts_;
    const UINT dpi_;
    const std::function<int(const std::wstring&, int)>& textHeight_;
    const bool isWide_;
    const int left_;
    const int right_;
    PageLayout layout_;
};

}  // namespace

MainLayout layoutMain(SIZE client, UINT dpi, int listWidth) {
    const auto px = [dpi](int size) { return Theme::px(size, dpi); };
    MainLayout all;
    all.header = {0, 0, client.cx, px(40)};
    all.statusLine = {0, client.cy - px(kStatusLine), client.cx, client.cy};
    all.content = {0, all.header.bottom, client.cx, all.statusLine.top};
    const int width = in96(client.cx, dpi);
    const int side =
        px(clampList(listWidth > 0 ? listWidth : std::clamp(width * 23 / 100, 300, 440), width));
    all.splitter = {side - px(Splitter::kWidth), all.content.top, side, all.content.bottom};
    all.page = {side, all.content.top, client.cx, all.content.bottom};
    const int edge = px(kEdge);
    const int right = all.splitter.left - px(8);
    all.filter = {edge, all.content.top + edge, right, all.content.top + edge + px(kControl)};
    all.list = {edge, all.filter.bottom + px(8), right,
                std::max(all.filter.bottom + px(9), all.content.bottom - edge)};
    return all;
}

int listWidthAt(int x, SIZE client, UINT dpi) {
    return clampList(in96(x, dpi) + Splitter::kWidth, in96(client.cx, dpi));
}

PageLayout layoutPage(const GamePage& page, const PageTexts& texts, int width, UINT dpi,
                      const std::function<int(const std::wstring&, int)>& textHeight) {
    return PagePlan(page, texts, width, dpi, textHeight).all();
}

ScreenTiles layoutScreens(const std::vector<RECT>& bounds, const RECT& area, UINT dpi, int highest) {
    const auto px = [dpi](int size) { return Theme::px(size, dpi); };
    const int width = area.right - area.left;
    const bool below = in96(width, dpi) < kTwoColumns - 2 * kInner;
    const int most =
        std::min<int>(highest, area.bottom - area.top - (below ? px(8 + kNone) : 0));
    const int none = std::clamp(most * 3 / 2, px(170), px(340));
    ScreenTiles tiles{
        monitorPicture(bounds, {below ? width : width - none - px(24), most}, px(6)), {}};
    RECT all{area.left, area.top, area.left, area.top};
    for (RECT& screen : tiles.screens) {
        OffsetRect(&screen, area.left, area.top);
        all.right = std::max(all.right, screen.right);
        all.bottom = std::max(all.bottom, screen.bottom);
    }
    if (tiles.screens.empty()) {
        tiles.none = {area.left, area.top, area.left + none, area.top + std::min(most, px(84))};
    } else if (below) {
        tiles.none = {area.left, all.bottom + px(8), area.left + none, all.bottom + px(8 + kNone)};
    } else {
        tiles.none = {all.right + px(24), area.top, all.right + px(24) + none,
                      std::max<LONG>(all.bottom, area.top + px(kNone))};
    }
    return tiles;
}

}  // namespace gz
