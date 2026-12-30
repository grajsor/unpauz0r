#include "app/monitors_view.h"

#include "ui/paint.h"
#include "ui/theme.h"

#include <windowsx.h>

#include <commctrl.h>

#include <algorithm>
#include <array>
#include <iterator>
#include <utility>

namespace gz {
namespace {

enum Id {
    kPane = 100,
    kPaneScroll,
    kGamesTitle,
    kCount,
    kGames,
    kGamesScroll,
    kDone,
    kUndo,
    kMove,
    kSwap,
    kSwapNote,
    kFromTitle,
    kToTitle,
    kFillTitle,
    kSoundTitle,
    kFill,                 // Three: keep, on, off.
    kFillKeepNote = kFill + 3,
    kFillOn,
    kFillOff,
    kFillNote,
    kSound,                // Four: keep, the screen, Windows, always one.
    kSoundKeepNote = kSound + 4,
    kSoundScreenNote,
    kSoundDefaultNote,
    kSoundNote,
    kOutput,
    kFrom = 300,           // There can be any number of both.
    kTo = 600,
};

constexpr const wchar_t* kFillWords[] = {L"don't change it", L"on", L"off"};
constexpr const wchar_t* kSoundWords[] = {L"don't change it", L"the screen they move to",
                                          L"the Windows default", L"always this one:"};
constexpr SoundChoice::Kind kSounds[] = {SoundChoice::Kind::Keep, SoundChoice::Kind::Screen,
                                         SoundChoice::Kind::WindowsDefault, SoundChoice::Kind::Fixed};
constexpr FillChoice kFills[] = {FillChoice::Keep, FillChoice::On, FillChoice::Off};

// Ett ensamt & äts upp som snabbtangent, så det får bli två.
std::wstring withoutKeys(std::wstring text) {
    for (size_t at = 0; (at = text.find(L'&', at)) != std::wstring::npos; at += 2) {
        text.insert(at, 1, L'&');
    }
    return text;
}

void choose(HWND radio, bool chosen, bool enabled = true) {
    const int check = chosen ? BST_CHECKED : BST_UNCHECKED;
    if (Button_GetCheck(radio) != check) {
        Button_SetCheck(radio, check);
    }
    if ((IsWindowEnabled(radio) != FALSE) != enabled) {
        EnableWindow(radio, enabled);
    }
}

int widthOf(const std::wstring& text, UINT dpi) {
    return textSize(text, theme().font(FontRole::Body, dpi)).cx;
}

}  // namespace

// The left side.

void MonitorsView::Pane::build() {
    const auto title = [this](int id, const wchar_t* text) {
        // With WS_GROUP, the arrow keys stay among the tiles before it.
        add(WC_STATICW, text, SS_NOPREFIX | WS_GROUP, id);
        styleText(item(id), FontRole::Body, Color::Fg, Color::Bar);
    };
    const auto note = [this](int id, const wchar_t* text, Color color = Color::Dim) {
        add(WC_STATICW, text, SS_NOPREFIX, id);
        styleText(item(id), FontRole::Small, color, Color::Panel);
    };
    const auto choices = [this](int first, const auto& words) {
        for (size_t i = 0; i < std::size(words); ++i) {
            const int id = first + static_cast<int>(i);
            add(WC_BUTTONW, words[i],
                BS_AUTORADIOBUTTON | BS_NOTIFY | (i == 0 ? WS_GROUP | WS_TABSTOP : 0), id);
            styleRadio(item(id), Color::Panel);
        }
    };
    title(kFromTitle, L"move the games from");
    title(kToTitle, L"to");
    title(kFillTitle, L"fill the screen");
    choices(kFill, kFillWords);
    title(kSoundTitle, L"play the sound from");
    choices(kSound, kSoundWords);
    add(WC_COMBOBOXW, L"",
        WS_GROUP | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
        kOutput);
    picker_.create(item(kOutput));
    note(kFillKeepNote, L"");
    note(kFillOn, kFillOnNote);
    note(kFillOff, kFillOffNote);
    note(kFillNote, L"", Color::Warn);
    note(kSoundKeepNote, L"");
    note(kSoundScreenNote, L"");
    note(kSoundDefaultNote, L"");
    note(kSoundNote, L"", Color::Warn);
    tips_.create(window());
    bar_.create(window(), kPaneScroll, Color::Bg, [this](int offset) { scrollTo(offset); });
}

void MonitorsView::Pane::move(const RECT& area) {
    MoveWindow(window(), area.left, area.top, area.right - area.left, area.bottom - area.top, FALSE);
    layout();
}

void MonitorsView::Pane::arrange(SIZE client) {
    const MonitorsLayout& all = page_.layout_;
    offset_ = std::clamp(offset_, 0, std::max<int>(0, all.paneHeight - client.cy));
    const auto put = [this](HWND control, RECT area) {
        const bool visible = area.right > area.left && area.bottom > area.top;
        ShowWindow(control, visible ? SW_SHOWNA : SW_HIDE);
        if (visible) {
            OffsetRect(&area, 0, -offset_);
            place(control, area);
        }
    };
    const auto head = [&](int id, const RECT& card) {
        put(item(id), {card.left + px(12), card.top + px(6), card.right - px(12), card.top + px(25)});
    };
    head(kFromTitle, all.fromCard);
    head(kToTitle, all.toCard);
    head(kFillTitle, all.fillCard);
    head(kSoundTitle, all.soundCard);
    for (size_t i = 0; i < std::min(from_.size(), all.from.size()); ++i) {
        put(from_[i], all.from[i]);
    }
    for (size_t i = 0; i < std::min(to_.size(), all.to.size()); ++i) {
        put(to_[i], all.to[i]);
    }
    for (int i = 0; i < 3; ++i) {
        put(item(kFill + i), all.fill[static_cast<size_t>(i)].radio);
        put(item(kFillKeepNote + i), all.fill[static_cast<size_t>(i)].note);
    }
    put(item(kFillNote), all.fillNote);
    for (int i = 0; i < 4; ++i) {
        put(item(kSound + i), all.sound[static_cast<size_t>(i)].radio);
    }
    for (int i = 0; i < 3; ++i) {
        put(item(kSoundKeepNote + i), all.sound[static_cast<size_t>(i)].note);
    }
    put(item(kSoundNote), all.soundNote);
    put(item(kOutput), all.output);
    MoveWindow(bar_.window(), client.cx - px(ScrollBar::kWidth + 1), px(2), px(ScrollBar::kWidth),
               client.cy - px(4), TRUE);
    bar_.set(all.paneHeight, client.cy, offset_);
    ShowWindow(bar_.window(), bar_.isNeeded() ? SW_SHOWNA : SW_HIDE);
}

void MonitorsView::Pane::paint(HDC dc) const {
    const MonitorsLayout& all = page_.layout_;
    for (RECT card : {all.fromCard, all.toCard, all.fillCard, all.soundCard}) {
        OffsetRect(&card, 0, -offset_);
        cardBox(dc, card, dpi());
    }
}

void MonitorsView::Pane::updateTiles(std::vector<HWND>& tiles, int firstId, HWND after,
                                     const std::vector<MovePage::Tile>& wanted) {
    while (tiles.size() > wanted.size()) {
        const bool hadFocus = GetFocus() == tiles.back();
        tips_.remove(tiles.back());
        DestroyWindow(tiles.back());
        tiles.pop_back();
        if (hadFocus) {
            SetFocus(tiles.empty() ? window() : tiles.front());
        }
    }
    while (tiles.size() < wanted.size()) {
        const HWND tile = add(WC_BUTTONW, L"", BS_PUSHBUTTON | BS_NOTIFY,
                              firstId + static_cast<int>(tiles.size()));
        if (tile == nullptr) {
            break;
        }
        styleTile(tile, Color::Panel);
        SetWindowPos(tile, tiles.empty() ? after : tiles.back(), 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        tiles.push_back(tile);
    }
    const bool any = std::ranges::any_of(wanted, &MovePage::Tile::chosen);
    for (size_t i = 0; i < tiles.size(); ++i) {
        const MovePage::Tile& tile = wanted[i];
        const std::wstring words = tile.name + L", " + tile.detail;
        setText(tiles[i], withoutKeys(words + (tile.chosen ? L", chosen" : L"")));
        setTile(tiles[i], tile.name, tile.detail, tile.chosen, tile.dashed, tile.warn);
        tips_.set(tiles[i], words);
        // Tab gets to the chosen one, or to the first, and the arrow keys to the others.
        LONG_PTR style = GetWindowLongPtrW(tiles[i], GWL_STYLE) & ~(WS_TABSTOP | WS_GROUP);
        style |= (tile.chosen || (!any && i == 0) ? WS_TABSTOP : 0) | (i == 0 ? WS_GROUP : 0);
        SetWindowLongPtrW(tiles[i], GWL_STYLE, style);
    }
}

void MonitorsView::Pane::updateChoices() {
    const MovePage& page = page_.page_;
    for (size_t i = 0; i < std::size(kFills); ++i) {
        choose(item(kFill + static_cast<int>(i)), page.fill == kFills[i]);
    }
    for (size_t i = 0; i < std::size(kSounds); ++i) {
        choose(item(kSound + static_cast<int>(i)), page.sound == kSounds[i],
               kSounds[i] != SoundChoice::Kind::Screen || page.canUseScreen);
    }
    keepReachable(std::array{item(kSound), item(kSound + 1), item(kSound + 2), item(kSound + 3)});
    picker_.show(page.outputs);
}

void MonitorsView::Pane::update() {
    const MovePage& page = page_.page_;
    updateTiles(from_, kFrom, item(kFromTitle), page.from);
    updateTiles(to_, kTo, item(kToTitle), page.to);
    updateChoices();
    setText(item(kFillKeepNote), page.fillKeepNote);
    setText(item(kFillNote), page.fillNote);
    setText(item(kSoundKeepNote), page.soundKeepNote);
    setText(item(kSoundScreenNote), page.soundScreenNote);
    setTextColor(item(kSoundScreenNote), page.soundScreenWarns ? Color::Warn : Color::Dim);
    setText(item(kSoundDefaultNote), page.soundDefaultNote);
    setText(item(kSoundNote), page.soundNote);
}

HWND MonitorsView::Pane::start() const {
    for (const HWND tile : from_) {
        if ((GetWindowLongPtrW(tile, GWL_STYLE) & WS_TABSTOP) != 0) {
            return tile;
        }
    }
    return nullptr;
}

void MonitorsView::Pane::scrollTo(int offset) {
    offset_ = offset;
    layout();
}

void MonitorsView::Pane::bringIntoView(HWND control) {
    RECT area{};
    GetWindowRect(control, &area);
    MapWindowPoints(nullptr, window(), reinterpret_cast<POINT*>(&area), 2);
    RECT client{};
    GetClientRect(window(), &client);
    const int margin = px(14);
    if (area.top < margin) {
        scrollTo(offset_ + area.top - margin);
    } else if (area.bottom > client.bottom - margin) {
        scrollTo(offset_ + area.bottom - client.bottom + margin);
    }
}

void MonitorsView::Pane::message(UINT message, WPARAM wParam, LPARAM) {
    if (message == WM_MOUSEWHEEL) {
        UINT lines = 3;
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        wheel_ += GET_WHEEL_DELTA_WPARAM(wParam) * static_cast<int>(std::min(lines, 20u));
        const int steps = wheel_ / WHEEL_DELTA;
        wheel_ -= steps * WHEEL_DELTA;
        if (steps != 0 && bar_.isNeeded()) {
            scrollTo(offset_ - steps * px(26));
        }
    }
}

void MonitorsView::Pane::command(int id, int code) {
    MoveControl& control = page_.control_;
    if (id == kOutput) {
        if (code == CBN_SETFOCUS) {
            bringIntoView(item(id));
        } else if (const auto chosen = picker_.answer(code)) {
            control.chooseOutput(*chosen);
            page_.refresh();
        }
        return;
    }
    if (code == BN_SETFOCUS) {
        bringIntoView(item(id));
        return;
    }
    if (code != BN_CLICKED) {
        return;
    }
    if (id >= kTo) {
        control.chooseTarget(static_cast<size_t>(id - kTo));
    } else if (id >= kFrom) {
        control.chooseSource(static_cast<size_t>(id - kFrom));
    } else if (id >= kSound && id < kSoundKeepNote) {
        const SoundChoice::Kind kind = kSounds[id - kSound];
        const bool wasChosen = page_.page_.sound == kind;
        control.chooseSound(kind);
        page_.refresh();
        if (kind == SoundChoice::Kind::Fixed && !wasChosen && !page_.page_.outputs.selected) {
            picker_.open();
        }
        return;
    } else if (id >= kFill && id < kFillKeepNote) {
        control.chooseFill(kFills[id - kFill]);
    } else {
        return;
    }
    page_.refresh();
}

// The page.

void MonitorsView::build() {
    pane_.create(window(), kPane);
    pane_.show(true);
    add(WC_STATICW, L"", SS_NOPREFIX | SS_ENDELLIPSIS, kGamesTitle);
    styleText(item(kGamesTitle), FontRole::Body, Color::Fg, Color::Bar);
    add(WC_STATICW, L"", SS_NOPREFIX | SS_RIGHT, kCount);
    styleText(item(kCount), FontRole::Small, Color::Dim, Color::Bar);
    add(WC_STATICW, L"", SS_NOPREFIX | SS_ENDELLIPSIS, kDone);
    styleText(item(kDone), FontRole::Body, Color::Fg, Color::RowSel);
    add(WC_BUTTONW, L"Undo", WS_TABSTOP | BS_PUSHBUTTON, kUndo);
    styleButton(item(kUndo), ButtonKind::Normal, Color::RowSel);
    list_.create(window(), kGames, kGamesScroll, [](int) {});
    add(WC_BUTTONW, L"", WS_TABSTOP | BS_PUSHBUTTON, kMove);
    styleButton(item(kMove), ButtonKind::Primary, Color::Panel);
    add(WC_BUTTONW, L"", WS_TABSTOP | BS_PUSHBUTTON, kSwap);
    styleButton(item(kSwap), ButtonKind::Normal, Color::Panel);
    add(WC_STATICW, L"", SS_NOPREFIX, kSwapNote);
    styleText(item(kSwapNote), FontRole::Small, Color::Dim, Color::Panel);
}

void MonitorsView::plan(SIZE client) {
    MonitorsTexts texts{.undoWidth = widthOf(L"Undo", dpi()) + px(26)};
    for (size_t i = 0; i < texts.soundWidths.size(); ++i) {
        texts.soundWidths[i] = widthOf(kSoundWords[i], dpi()) + px(26);
    }
    const HFONT small = theme().font(FontRole::Small, dpi());
    layout_ = layoutMonitors(page_, texts, client, dpi(), [small](const std::wstring& text, int width) {
        return textHeight(text, small, width);
    });
}

void MonitorsView::arrange(SIZE client) {
    plan(client);
    const RECT& card = layout_.gamesCard;
    const int inner = card.left + px(12);
    place(kGamesTitle, {inner, card.top + px(6), layout_.count.left - px(8), card.top + px(25)});
    place(kCount, layout_.count);
    const bool canUndo = !page_.done.empty();
    for (const int id : {kDone, kUndo}) {
        ShowWindow(item(id), canUndo ? SW_SHOWNA : SW_HIDE);
    }
    if (canUndo) {
        place(kDone, layout_.done);
        place(kUndo, layout_.undo);
    }
    list_.move(layout_.list);
    place(kMove, layout_.move);
    place(kSwap, layout_.swap);
    place(kSwapNote, layout_.swapNote);
    pane_.move(layout_.pane);
}

void MonitorsView::paint(HDC dc) const {
    cardBox(dc, layout_.gamesCard, dpi());
    const RECT& list = layout_.list;
    if (!page_.done.empty()) {
        fill(dc, layout_.doneBox, theme()[Color::RowSel]);
        fill(dc, {list.left, list.top - 1, list.right, list.top}, theme()[Color::Line]);
    }
    fill(dc, {list.left, list.bottom, list.right, list.bottom + 1}, theme()[Color::Line]);
}

HWND MonitorsView::start() const {
    const HWND tile = pane_.start();
    return tile != nullptr ? tile : window();
}

void MonitorsView::refreshTips() {
    pane_.refreshTips();
    list_.refreshTips();
}

void MonitorsView::updateList() {
    std::vector<GameListRow> rows;
    for (const MovePage::Row& row : page_.rows) {
        rows.push_back({.text = row.name,
                        .word = {row.detail, Tone::Dim},
                        .icon = iconOf_(row.exePath),
                        .key = row.exePath});
    }
    list_.set(std::move(rows), page_.empty);
}

void MonitorsView::refresh() {
    MovePage page = control_.page();
    const bool same = isShown_ && page == page_;
    page_ = std::move(page);
    isShown_ = true;
    pane_.update();  // The choices choose themselves, so they are set also if nothing is new.
    updateList();
    if (same) {
        return;
    }
    setText(item(kGamesTitle), page_.title);
    setText(item(kCount), std::to_wstring(page_.rows.size()));
    setText(item(kDone), page_.done);
    setText(item(kMove), withoutKeys(page_.button));
    setText(item(kSwap), withoutKeys(page_.swap));
    setText(item(kSwapNote), page_.swapNote);
    const HWND focus = GetFocus();
    const bool isLeft = (focus == item(kMove) && !page_.canMove) ||
                        (focus == item(kSwap) && !page_.canSwap) ||
                        (focus == item(kUndo) && page_.done.empty());
    if (isLeft) {
        SetFocus(start());  // Annars sitter tangentbordet fast i en knapp som är stendöd.
    }
    EnableWindow(item(kMove), page_.canMove);
    EnableWindow(item(kSwap), page_.canSwap);
    layout();
}

void MonitorsView::command(int id, int code) {
    if (code != BN_CLICKED || (id != kMove && id != kSwap && id != kUndo)) {
        return;
    }
    if (id == kMove) {
        control_.move();
    } else if (id == kSwap) {
        control_.swap();
    } else {
        control_.undo();
    }
    refresh();
}

}  // namespace gz
