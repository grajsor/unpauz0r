#include "app/monitors_layout.h"
#include "app/main_layout.h"
#include "ui/theme.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace gz;

namespace {

int widthOf(const RECT& area) { return area.right - area.left; }
int heightOf(const RECT& area) { return area.bottom - area.top; }

bool overlap(const RECT& a, const RECT& b) {
    RECT both{};
    return IntersectRect(&both, &a, &b) != FALSE;
}

bool within(const RECT& inner, const RECT& outer) {
    return inner.left >= outer.left && inner.top >= outer.top && inner.right <= outer.right &&
           inner.bottom <= outer.bottom;
}

MovePage pageWith(int screens, int others, bool all) {
    MovePage page;
    for (LONG i = 0; i < screens; ++i) {
        const RECT bounds{i * 1920, 0, (i + 1) * 1920, 1080};
        page.from.push_back({.name = L"LG TV", .detail = L"3 games", .bounds = bounds});
        page.to.push_back({.name = L"LG TV", .detail = L"1920 × 1080", .bounds = bounds});
    }
    for (int i = 0; i < others; ++i) {
        page.from.push_back({.name = L"all games", .detail = L"3 games"});
    }
    page.fillKeepNote = L"these have it on";
    page.soundKeepNote = L"3 follow to LG TV";
    page.soundScreenNote = L"LG TV";
    page.soundDefaultNote = L"now Headphones";
    if (all) {
        page.fillNote = L"one\ntwo\nthree";
        page.soundNote = L"one\ntwo";
        page.swapNote = L"one\ntwo";
        page.done = L"3 games moved to LG TV";
    }
    return page;
}

MonitorsLayout layout(const MovePage& page, SIZE size, UINT dpi) {
    const auto px = [dpi](int value) { return MulDiv(value, static_cast<int>(dpi), 96); };
    const MainLayout window = layoutMain({px(size.cx), px(size.cy)}, dpi);
    const RECT& area = window.content;
    return layoutMonitors(page, {px(76), {px(130), px(195), px(160), px(140)}},
                          {area.right - area.left, area.bottom - area.top}, dpi,
                          [&](const std::wstring& text, int) {
                              return px(15) * (1 + static_cast<int>(std::ranges::count(text, L'\n')));
                          });
}

void checkApart(const std::vector<RECT>& areas, const RECT& whole) {
    for (size_t i = 0; i < areas.size(); ++i) {
        CAPTURE(i);
        CHECK(within(areas[i], whole));
        CHECK(widthOf(areas[i]) > 0);
        CHECK(heightOf(areas[i]) > 0);
        for (size_t j = 0; j < i; ++j) {
            CAPTURE(j);
            CHECK_FALSE(overlap(areas[i], areas[j]));
        }
    }
}

}  // namespace

TEST_CASE("monitors layout: nothing overlaps or sticks out") {
    for (const UINT dpi : {96u, 144u}) {
        for (const SIZE size : {kMinimumSize, kInitialSize, SIZE{1920, 1032}}) {
            for (const int screens : {1, 3, 6}) {
                for (const bool full : {false, true}) {
                    CAPTURE(dpi);
                    CAPTURE(size.cx);
                    CAPTURE(screens);
                    CAPTURE(full);
                    const MovePage page = pageWith(screens, full ? 4 : 1, full);
                    const MonitorsLayout all = layout(page, size, dpi);
                    const int right = MulDiv(size.cx, static_cast<int>(dpi), 96);
                    const RECT client{0, 0, right, all.pane.bottom};

                    REQUIRE(all.from.size() == page.from.size());
                    REQUIRE(all.to.size() == page.to.size());
                    const RECT pane{0, 0, widthOf(all.pane), all.paneHeight};
                    checkApart({all.fromCard, all.toCard, all.fillCard, all.soundCard}, pane);
                    checkApart(all.from, all.fromCard);
                    checkApart(all.to, all.toCard);
                    std::vector<RECT> fill{all.fill[0].radio, all.fill[1].radio, all.fill[2].radio,
                                           all.fill[0].note, all.fill[1].note, all.fill[2].note};
                    std::vector<RECT> sound{all.output};
                    for (const ChoiceArea& choice : all.sound) {
                        sound.push_back(choice.radio);
                        if (&choice != &all.sound[3]) {
                            sound.push_back(choice.note);
                        }
                    }
                    std::vector<RECT> games{all.list, all.move, all.swap};
                    if (full) {
                        fill.push_back(all.fillNote);
                        sound.push_back(all.soundNote);
                        games.push_back(all.doneBox);
                        games.push_back(all.swapNote);
                        checkApart({all.done, all.undo}, all.doneBox);
                    }
                    checkApart(fill, all.fillCard);
                    checkApart(sound, all.soundCard);
                    checkApart(games, all.gamesCard);
                    checkApart({all.pane, all.gamesCard}, client);
                    CHECK(heightOf(all.list) >= MulDiv(100, static_cast<int>(dpi), 96));
                }
            }
        }
    }
}

TEST_CASE("monitors layout: a large window is used, and does not scroll") {
    const MonitorsLayout all = layout(pageWith(3, 3, true), {1920, 1032}, 96);
    CHECK(all.paneHeight <= heightOf(all.pane));
    CHECK(widthOf(all.from[0]) > 300);
    // As the screens are.
    CHECK(heightOf(all.from[0]) * 16 == doctest::Approx(widthOf(all.from[0]) * 9).epsilon(0.06));
    CHECK(layout(pageWith(3, 3, false), kInitialSize, 96).paneHeight <=
          heightOf(layout(pageWith(3, 3, false), kInitialSize, 96).pane));
}

TEST_CASE("monitors layout: the screens stay where they are when notes come and go") {
    for (const SIZE size : {kMinimumSize, kInitialSize, SIZE{1920, 1032}}) {
        MovePage page = pageWith(3, 3, true);
        const MonitorsLayout with = layout(page, size, 96);
        page.fillNote.clear();
        page.soundNote.clear();
        page.fillKeepNote.clear();
        page.soundKeepNote.clear();
        const MonitorsLayout without = layout(page, size, 96);
        for (size_t i = 0; i < 3; ++i) {
            CHECK(EqualRect(&with.from[i], &without.from[i]));
            CHECK(EqualRect(&with.to[i], &without.to[i]));
        }
    }
}

TEST_CASE("monitors layout: where the games go stands as where they come from") {
    const MonitorsLayout all = layout(pageWith(3, 3, false), kInitialSize, 96);
    for (size_t i = 0; i < 3; ++i) {
        CHECK(all.to[i].left == all.from[i].left);
        CHECK(all.to[i].right == all.from[i].right);
        CHECK(heightOf(all.to[i]) == heightOf(all.from[i]));
    }
    CHECK(all.from[3].top > all.from[0].bottom);
    CHECK(all.from[3].top == all.from[5].top);
}
