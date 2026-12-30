#include "app/main_layout.h"
#include "ui/theme.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

using namespace gz;

namespace {

// Two pixels less than a line of small text is high, so that notes of several lines are told apart.
int linesHigh(const std::wstring& text, UINT dpi) {
    return MulDiv(15, static_cast<int>(dpi), 96) *
           (1 + static_cast<int>(std::ranges::count(text, L'\n')));
}

PageLayout layout(const GamePage& page, const PageTexts& texts, int width, UINT dpi) {
    return layoutPage(page, texts, width, dpi,
                      [dpi](const std::wstring& text, int) { return linesHigh(text, dpi); });
}

GamePage usualPage() {
    GamePage page;
    for (OptionRow* const row : {&page.borderless, &page.lockMouse, &page.keepAbove,
                                 &page.keepRunning, &page.controller, &page.helper}) {
        row->note = L"what it does";
    }
    page.sound.screenNote = L"LG TV now";
    page.sound.defaultNote = L"now Headphones";
    return page;
}

GamePage pageWithAll() {
    const std::wstring note = L"one\ntwo\nthree";
    GamePage page = usualPage();
    for (OptionRow* const row : {&page.borderless, &page.controller, &page.helper}) {
        row->note = note;
    }
    page.sound = {.screenNote = note, .defaultNote = note, .note = note};
    page.antiCheatNote = note;
    page.canAccept = true;
    page.question = L"it would look blurry on LG TV";
    page.questionText = L"one\ntwo";
    return page;
}

PageTexts textsFor(UINT dpi, bool all) {
    const auto px = [dpi](int size) { return MulDiv(size, static_cast<int>(dpi), 96); };
    return {.screenNote = all ? L"LG TV is not connected" : L"",
            .buttonWidth = px(all ? 184 : 76),
            .useAnywayWidth = px(110),
            .fixWidth = px(60),
            .choosePictureWidth = px(all ? 145 : 0),
            .findCoverWidth = px(all ? 113 : 0),
            .gamePictureWidth = px(all ? 137 : 0),
            .openFolderWidth = px(115),
            .removeWidth = px(all ? 150 : 0),
            .soundWidths = {px(100), px(160), px(140)},
            .screens = {{0, 0, 1920, 1080}, {1920, 0, 3840, 1080}},
            .about = {L"C:\\one\nof two lines", L"Unity", L"found", L"none found", L"your own"}};
}

bool isCard(PageItem item) {
    return item == PageItem::ScreenCard || item == PageItem::OtherCard || item == PageItem::OnCard ||
           item == PageItem::AboutCard || item == PageItem::SoundCard || item == PageItem::QuestionCard;
}

bool overlap(const RECT& a, const RECT& b) {
    RECT both{};
    return IntersectRect(&both, &a, &b) != FALSE;
}

bool within(const RECT& inner, const RECT& outer) {
    return inner.left >= outer.left && inner.top >= outer.top && inner.right <= outer.right &&
           inner.bottom <= outer.bottom;
}

int widthOf(const RECT& area) { return area.right - area.left; }
int heightOf(const RECT& area) { return area.bottom - area.top; }

}  // namespace

TEST_CASE("layout: nothing in the window overlaps or sticks out") {
    for (const UINT dpi : {96u, 120u, 144u, 192u}) {
        for (const SIZE size : {kMinimumSize, kInitialSize, SIZE{1920, 1080}}) {
            for (const int chosen : {0, 10, 300, 700, 5000}) {
                const SIZE client{MulDiv(size.cx, static_cast<int>(dpi), 96),
                                  MulDiv(size.cy, static_cast<int>(dpi), 96)};
                const MainLayout all = layoutMain(client, dpi, chosen);
                const std::vector<RECT> areas{all.header, all.filter, all.list,
                                              all.splitter, all.page, all.statusLine};
                const RECT window{0, 0, client.cx, client.cy};
                for (size_t i = 0; i < areas.size(); ++i) {
                    CHECK(within(areas[i], window));
                    CHECK(widthOf(areas[i]) > 0);
                    CHECK(heightOf(areas[i]) > 0);
                    for (size_t j = 0; j < i; ++j) {
                        CAPTURE(i);
                        CAPTURE(j);
                        CHECK_FALSE(overlap(areas[i], areas[j]));
                    }
                }
                CHECK(all.splitter.right == all.page.left);
                CHECK(all.splitter.left - all.list.right >= Theme::px(8, dpi));
                CHECK(widthOf(all.page) >= MulDiv(430, static_cast<int>(dpi), 96));
                CHECK(all.page.left >= MulDiv(219, static_cast<int>(dpi), 96));
            }
        }
    }
}

TEST_CASE("layout: the list is as wide as the user has pulled it") {
    CHECK(layoutMain({1920, 1032}, 96).page.left == 440);
    CHECK(layoutMain({1000, 660}, 96).page.left == 300);
    CHECK(layoutMain({1920, 1032}, 96, 512).page.left == 512);
    CHECK(layoutMain({2880, 1548}, 144, 512).page.left == 768);
    for (const UINT dpi : {96u, 144u}) {
        const SIZE client{MulDiv(1920, static_cast<int>(dpi), 96), 1032};
        const MainLayout all = layoutMain(client, dpi, listWidthAt(600, client, dpi));
        CHECK(std::abs(all.splitter.left - 600) <= 1);
    }
}

TEST_CASE("layout: nothing on the page overlaps or sticks out") {
    for (const UINT dpi : {96u, 120u, 144u, 192u}) {
        for (const int wide : {440, 560, 650, 730, 1030, 1050, 1480, 2400}) {
            for (const bool notes : {false, true}) {
                const int width = MulDiv(wide, static_cast<int>(dpi), 96);
                const PageLayout all = layout(notes ? pageWithAll() : usualPage(),
                                              textsFor(dpi, notes), width, dpi);
                CAPTURE(wide);
                CAPTURE(notes);
                CHECK(all.items.size() == (notes ? 52 : 39));
                const RECT page{0, 0, width, all.height};
                for (const auto& [item, area] : all.items) {
                    CAPTURE(static_cast<int>(item));
                    CHECK(within(area, page));
                    CHECK(widthOf(area) > 0);
                    CHECK(heightOf(area) > 0);
                    for (const auto& [other, otherArea] : all.items) {
                        CAPTURE(static_cast<int>(other));
                        if (item == other) {
                            continue;
                        }
                        if (!isCard(item) && isCard(other) && overlap(area, otherArea)) {
                            CHECK(within(area, otherArea));
                        } else if (isCard(item) == isCard(other)) {
                            CHECK_FALSE(overlap(area, otherArea));
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("layout: a wide page has its cards side by side, and uses all of the width") {
    const auto cards = [](int width) {
        const PageLayout all = layout(usualPage(), textsFor(96, false), width, 96);
        return std::vector<RECT>{all.items.at(PageItem::ScreenCard), all.items.at(PageItem::OnCard),
                                 all.items.at(PageItem::OtherCard), all.items.at(PageItem::AboutCard)};
    };
    std::vector<RECT> at = cards(1480);
    CHECK(at[1].top == at[2].top);
    CHECK(at[2].top == at[3].top);
    CHECK(at[1].bottom == at[3].bottom);
    CHECK(at[3].right == at[0].right);
    CHECK(at[0].right == 1480 - 22);
    at = cards(730);
    CHECK(at[1].top == at[2].top);
    CHECK(at[3].top > at[1].bottom);
    CHECK(widthOf(at[3]) == widthOf(at[0]));
    at = cards(560);
    CHECK(at[2].top > at[1].bottom);
    CHECK(at[3].top > at[2].bottom);
}

TEST_CASE("layout: a high page scrolls, one in a maximized window does not") {
    const MainLayout smallest = layoutMain(kMinimumSize, 96);
    CHECK(layout(pageWithAll(), textsFor(96, true), widthOf(smallest.page), 96).height >
          heightOf(smallest.page));
    const MainLayout large = layoutMain({1920, 1032}, 96);
    CHECK(layout(pageWithAll(), textsFor(96, true), widthOf(large.page), 96).height <=
          heightOf(large.page));
}

TEST_CASE("layout: a note is right below its option, at the text of it") {
    const PageLayout all = layout(usualPage(), textsFor(96, false), 730, 96);
    const RECT mouse = all.items.at(PageItem::Mouse);
    const RECT note = all.items.at(PageItem::MouseNote);
    CHECK(note.top == mouse.bottom);
    CHECK(note.left == mouse.left + 3 + 14 + 8);
    CHECK(all.items.at(PageItem::Above).top > note.bottom + 4);
    CHECK(mouse.left == all.items.at(PageItem::Fill).left + 22);
}

TEST_CASE("layout: where the sound plays is below the screens") {
    const GamePage page = usualPage();
    for (const int width : {440, 730, 1030}) {
        const PageLayout all = layout(page, textsFor(96, false), width, 96);
        const RECT card = all.items.at(PageItem::SoundCard);
        const RECT screens = all.items.at(PageItem::ScreenCard);
        CHECK(card.top == screens.bottom + 12);
        CHECK(card.left == screens.left);
        CHECK(card.right == screens.right);
        CHECK(all.items.at(PageItem::OnCard).top == card.bottom + 12);
        // Short notes are beside their option.
        const RECT option = all.items.at(PageItem::SoundScreen);
        const RECT note = all.items.at(PageItem::SoundScreenNote);
        CHECK(note.left >= option.right);
        CHECK(note.top >= option.top);
        CHECK(note.bottom <= option.bottom);
        CHECK(all.items.at(PageItem::Output).top >= all.items.at(PageItem::SoundFixed).bottom);
    }
    // With a lot of room it is beside the others.
    const PageLayout wide = layout(page, textsFor(96, false), 1480, 96);
    const RECT sound = wide.items.at(PageItem::SoundCard);
    CHECK(sound.top == wide.items.at(PageItem::AboutCard).top);
    CHECK(sound.bottom == wide.items.at(PageItem::AboutCard).bottom);
    CHECK(sound.right < wide.items.at(PageItem::OnCard).left);
    // Long ones are below it.
    const PageLayout all = layout(pageWithAll(), textsFor(96, true), 1480, 96);
    CHECK(all.items.at(PageItem::SoundScreenNote).top == all.items.at(PageItem::SoundScreen).bottom);
}

TEST_CASE("layout: the button to fix it later is below its note") {
    GamePage page = usualPage();
    page.canFixLater = true;
    const PageLayout all = layout(page, textsFor(96, false), 730, 96);
    CHECK_FALSE(all.items.contains(PageItem::QuestionCard));
    CHECK(all.items.at(PageItem::Fix).top > all.items.at(PageItem::FillNote).bottom);
    CHECK(all.items.at(PageItem::Fix).bottom < all.items.at(PageItem::Mouse).top);
}

TEST_CASE("layout: the monitors, and the tile for none of them") {
    const std::vector<RECT> three{{0, 0, 1920, 1080}, {1920, 0, 3840, 1080}, {3840, 0, 5760, 1080}};
    const std::vector<RECT> stacked{{0, 0, 1920, 1080}, {0, 1080, 1920, 2160}};
    for (const auto& bounds : {three, stacked, std::vector<RECT>{{0, 0, 3840, 2160}}, std::vector<RECT>{}}) {
        for (const RECT& area : {RECT{12, 40, 1400, 258}, RECT{12, 40, 640, 140}, RECT{12, 40, 420, 172}}) {
            const ScreenTiles tiles = layoutScreens(bounds, area, 96, 218);
            REQUIRE(tiles.screens.size() == bounds.size());
            CHECK(within(tiles.none, area));
            CHECK(widthOf(tiles.none) >= 160);
            CHECK(heightOf(tiles.none) >= 38);
            for (const RECT& screen : tiles.screens) {
                CHECK(within(screen, area));
                CHECK_FALSE(overlap(screen, tiles.none));
            }
        }
    }
    CHECK(widthOf(layoutScreens(three, {0, 0, 1412, 218}, 96, 218).screens[0]) > 330);
}

TEST_CASE("layout: no empty room below the monitors") {
    const std::vector<RECT> three{{0, 0, 1920, 1080}, {1920, 0, 3840, 1080}, {3840, 0, 5760, 1080}};
    for (const auto& bounds : {three, std::vector<RECT>{three[0]}}) {
        for (const int width : {470, 700, 1030, 1480}) {
            PageTexts texts = textsFor(96, false);
            texts.screens = bounds;
            const PageLayout all = layout(usualPage(), texts, width, 96);
            const RECT area = all.items.at(PageItem::Screens);
            const ScreenTiles& tiles = all.screens;
            LONG lowest = tiles.none.bottom;
            for (const RECT& screen : tiles.screens) {
                lowest = std::max(lowest, screen.bottom);
                CHECK(within(screen, area));
            }
            CHECK(within(tiles.none, area));
            CHECK(area.bottom == lowest);
        }
    }
}
