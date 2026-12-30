#include "app/page_view.h"

#include "app/control_ids.h"
#include "ui/paint.h"
#include "ui/window_object.h"

#include <windowsx.h>

#include <commctrl.h>

#include <algorithm>
#include <array>
#include <optional>
#include <utility>

namespace gz {
namespace {

void setCheck(HWND box, const OptionRow& row) {
    const int check = row.checked ? BST_CHECKED : BST_UNCHECKED;
    if (Button_GetCheck(box) != check) {
        Button_SetCheck(box, check);
    }
    if ((IsWindowEnabled(box) != FALSE) != row.enabled) {
        EnableWindow(box, row.enabled);
    }
}

int buttonWidth(HWND button, UINT dpi) {
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(button)), L'\0');
    GetWindowTextW(button, text.data(), static_cast<int>(text.size()) + 1);
    return std::max<int>(textSize(text, theme().font(FontRole::Body, dpi)).cx + Theme::px(26, dpi),
                         Theme::px(76, dpi));
}

// The word that tells that it runs has a color of its own, unless all of the line has one.
size_t stateLength(const PageHead& head) {
    constexpr std::wstring_view kRunning = L"running";
    return head.tone == Tone::Dim && head.line.starts_with(kRunning) ? kRunning.size() : 0;
}

bool isSame(const MonitorOption& a, const MonitorOption& b) {
    return a.label == b.label && a.name == b.name && a.size == b.size &&
           a.bounds.has_value() == b.bounds.has_value() &&
           (!a.bounds || EqualRect(&*a.bounds, &*b.bounds));
}

bool isSame(const PageContent& a, const PageContent& b) {
    return a.name == b.name && a.icon == b.icon && a.head == b.head && a.page == b.page &&
           a.screenNote == b.screenNote && a.about == b.about && a.canRemove == b.canRemove &&
           a.otherPicture == b.otherPicture && a.outputs == b.outputs &&
           a.monitors.selected == b.monitors.selected &&
           std::ranges::equal(a.monitors.options, b.monitors.options,
                              [](const auto& x, const auto& y) { return isSame(x, y); });
}

}  // namespace

HWND PageView::add(const wchar_t* className, const wchar_t* text, DWORD style, int id) {
    return CreateWindowExW(0, className, text, WS_CHILD | style, 0, 0, 0, 0, window_,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                           GetModuleHandleW(nullptr), nullptr);
}

bool PageView::create(HWND parent) {
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = proc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = L"gz-page";
    RegisterClassW(&windowClass);
    // With WS_EX_CONTROLPARENT, Tab leads into it.
    CreateWindowExW(WS_EX_CONTROLPARENT, windowClass.lpszClassName, L"",
                    WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 0, 0, parent,
                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(kPage)), windowClass.hInstance, this);
    if (window_ == nullptr) {
        return false;
    }
    tips_.create(parent);

    const auto label = [&](PageItem item, FontRole font, Color color, Color surface,
                           DWORD style = 0) {
        items_[item] = add(WC_STATICW, L"", SS_NOPREFIX | SS_NOTIFY | style, kStatic);
        styleText(items_[item], font, color, surface);
    };
    const auto note = [&](PageItem item, Color color = Color::Dim) {
        label(item, FontRole::Small, color, Color::Panel);
    };
    const auto check = [&](PageItem item, const wchar_t* text, int id) {
        items_[item] = add(WC_BUTTONW, text, WS_TABSTOP | BS_CHECKBOX | BS_NOTIFY, id);
        styleCheck(items_[item], Color::Panel);
    };
    const auto button = [&](const wchar_t* text, int id) {
        const HWND made = add(WC_BUTTONW, text, WS_TABSTOP | BS_PUSHBUTTON | BS_NOTIFY, id);
        styleButton(made, ButtonKind::Normal, Color::Bg);
        return made;
    };
    label(PageItem::Name, FontRole::Title, Color::Bright, Color::Bg, SS_ENDELLIPSIS);
    state_ = add(WC_STATICW, L"", SS_NOPREFIX, kStatic);
    styleText(state_, FontRole::Body, Color::Acc, Color::Bg);
    label(PageItem::Line, FontRole::Body, Color::Dim, Color::Bg, SS_ENDELLIPSIS);
    start_ = button(L"Start", kStart);
    styleButton(start_, ButtonKind::Primary, Color::Bg);
    mute_ = button(L"Mute", kMute);
    runAsAdmin_ = button(L"Run as Administrator", kRunAsAdmin);
    styleButton(runAsAdmin_, ButtonKind::Primary, Color::Bg);
    useMoved_ = button(L"Use This One", kUseMoved);
    styleButton(useMoved_, ButtonKind::Primary, Color::Bg);
    chooseFile_ = button(L"Choose Its File…", kChooseGameFile);
    styleButton(chooseFile_, ButtonKind::Primary, Color::Bg);
    label(PageItem::QuestionHead, FontRole::Body, Color::Bright, Color::Panel, SS_ENDELLIPSIS);
    note(PageItem::QuestionText);
    items_[PageItem::UseAnyway] = button(L"Use Anyway", kUseAnyway);
    styleButton(items_[PageItem::UseAnyway], ButtonKind::Normal, Color::Panel);
    items_[PageItem::Fix] = button(L"Fix", kFix);
    styleButton(items_[PageItem::Fix], ButtonKind::Primary, Color::Panel);
    const auto title = [&](PageItem card, const wchar_t* text) {
        // With WS_GROUP, the arrow keys stay among the screens before it.
        titles_[card] =
            add(WC_STATICW, text, SS_NOPREFIX | SS_ENDELLIPSIS | WS_GROUP, kStatic);
        styleText(titles_[card], FontRole::Body, Color::Fg, Color::Bar);
    };
    title(PageItem::ScreenCard, L"which screen");
    none_ = add(WC_BUTTONW, L"don't move it, it stays where it opens", BS_PUSHBUTTON | BS_NOTIFY,
                kClearMonitor);
    styleTile(none_, Color::Panel);
    note(PageItem::ScreenNote, Color::Warn);
    title(PageItem::SoundCard, L"play the sound from");
    const auto radio = [&](PageItem item, const wchar_t* text, int id, DWORD style = 0) {
        items_[item] = add(WC_BUTTONW, text, BS_AUTORADIOBUTTON | BS_NOTIFY | style, id);
        styleRadio(items_[item], Color::Panel);
    };
    radio(PageItem::SoundScreen, L"this screen", kSoundScreen, WS_GROUP | WS_TABSTOP);
    radio(PageItem::SoundDefault, L"the Windows default", kSoundDefault);
    radio(PageItem::SoundFixed, L"always this one:", kSoundFixed);
    items_[PageItem::Output] = add(WC_COMBOBOXW, L"",
                                   WS_GROUP | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST |
                                       CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
                                   kOutput);
    picker_.create(items_[PageItem::Output]);
    note(PageItem::SoundScreenNote);
    note(PageItem::SoundDefaultNote);
    note(PageItem::SoundNote, Color::Warn);
    title(PageItem::OnCard, L"");
    check(PageItem::Fill, L"fill the screen", kBorderless);
    SetWindowLongPtrW(items_[PageItem::Fill], GWL_STYLE,
                      GetWindowLongPtrW(items_[PageItem::Fill], GWL_STYLE) | WS_GROUP);
    note(PageItem::FillNote);
    check(PageItem::Mouse, L"keep the mouse on this screen", kLockMouse);
    note(PageItem::MouseNote);
    check(PageItem::Above, L"stay above other windows", kKeepAbove);
    note(PageItem::AboveNote);
    title(PageItem::OtherCard, L"while I use other apps");
    check(PageItem::Keep, L"keep the game running", kKeepRunning);
    note(PageItem::KeepNote);
    note(PageItem::AntiCheatNote);
    items_[PageItem::ReadMore] =
        add(WC_BUTTONW, L"Read More…", WS_TABSTOP | BS_PUSHBUTTON | BS_NOTIFY, kAccept);
    styleButton(items_[PageItem::ReadMore], ButtonKind::Small, Color::Panel);
    check(PageItem::Controller, L"controller stays with the game", kController);
    note(PageItem::ControllerNote);
    check(PageItem::Helper, L"load the helper", kHelper);
    note(PageItem::HelperNote);
    title(PageItem::AboutCard, L"about this game");
    constexpr size_t kFacts = 5;
    for (size_t i = 0; i < kFacts; ++i) {
        const HWND name = add(WC_STATICW, L"", SS_NOPREFIX, kStatic);
        styleText(name, FontRole::Small, Color::Dim, Color::Panel);
        const HWND value = add(WC_STATICW, L"", SS_NOPREFIX | SS_EDITCONTROL, kStatic);
        styleText(value, FontRole::Small, Color::Fg, Color::Panel);
        about_.emplace_back(name, value);
    }
    items_[PageItem::ChoosePicture] = button(L"Choose Picture…", kChoosePicture);
    items_[PageItem::FindCover] = button(L"Find Cover…", kFindCover);
    items_[PageItem::GamePicture] = button(L"Use the Game's", kGamePicture);
    items_[PageItem::OpenFolder] = button(L"Open Folder", kOpenFolder);
    items_[PageItem::Remove] = button(L"Remove from List", kRemove);
    for (const PageItem item : {PageItem::ChoosePicture, PageItem::FindCover, PageItem::GamePicture,
                                PageItem::OpenFolder, PageItem::Remove}) {
        styleButton(items_[item], ButtonKind::Normal, Color::Panel);
    }
    sentence_ = add(WC_STATICW, L"", SS_NOPREFIX | SS_CENTER, kStatic);
    styleText(sentence_, FontRole::Body, Color::Dim, Color::Bg);
    hint_ = add(WC_STATICW, L"", SS_NOPREFIX | SS_CENTER, kStatic);
    styleText(hint_, FontRole::Small, Color::Dim, Color::Bg);
    find_ = add(WC_BUTTONW, L"Add Games", WS_TABSTOP | BS_PUSHBUTTON, kFind);
    styleButton(find_, ButtonKind::Normal, Color::Bg);
    bar_.create(window_, kPageScroll, Color::Bg, [this](int offset) { scrollTo(offset); });
    return std::ranges::none_of(items_, [](const auto& item) { return item.second == nullptr; }) &&
           state_ != nullptr && start_ != nullptr && mute_ != nullptr && none_ != nullptr &&
           runAsAdmin_ != nullptr && useMoved_ != nullptr && chooseFile_ != nullptr &&
           sentence_ != nullptr && hint_ != nullptr && find_ != nullptr &&
           bar_.window() != nullptr;
}

HWND PageView::headButton() const {
    switch (content_.head.button) {
        case PageButton::Start:
        case PageButton::Starting:
            return start_;
        case PageButton::Mute:
        case PageButton::Unmute:
            return mute_;
        case PageButton::UseMoved:
            return useMoved_;
        case PageButton::ChooseFile:
            return chooseFile_;
        case PageButton::RunAsAdmin:
            break;
    }
    return runAsAdmin_;
}

void PageView::show(PageContent content) {
    if (hasGame_ && isSame(content, content_)) {
        updateSound();  // They choose themselves, also if it could not be saved.
        return;  // As after most scans, which come all the time, also while the window is hidden.
    }
    const bool isOther = !hasGame_ || content.name != content_.name;
    const bool newIcon = content.icon != content_.icon;
    hasGame_ = true;
    content_ = std::move(content);
    // Another game starts at the top. Med samma spel ligger sidan kvar där man var.
    if (isOther) {
        offset_ = 0;
    }
    updateHead();
    updateTiles();
    updateSound();
    const GamePage& page = content_.page;
    for (const auto& [item, row] :
         {std::pair{PageItem::Fill, &page.borderless},
          {PageItem::Mouse, &page.lockMouse}, {PageItem::Above, &page.keepAbove},
          {PageItem::Keep, &page.keepRunning}, {PageItem::Controller, &page.controller},
          {PageItem::Helper, &page.helper}}) {
        setCheck(items_[item], *row);
    }
    for (const auto& [item, text] :
         {std::pair{PageItem::Name, &std::as_const(content_.name)},
          {PageItem::ScreenNote, &std::as_const(content_.screenNote)},
          {PageItem::FillNote, &page.borderless.note}, {PageItem::SoundNote, &page.sound.note},
          {PageItem::SoundScreenNote, &page.sound.screenNote},
          {PageItem::SoundDefaultNote, &page.sound.defaultNote},
          {PageItem::AntiCheatNote, &page.antiCheatNote},
          {PageItem::ControllerNote, &page.controller.note},
          {PageItem::HelperNote, &page.helper.note}, {PageItem::MouseNote, &page.lockMouse.note},
          {PageItem::AboveNote, &page.keepAbove.note}, {PageItem::KeepNote, &page.keepRunning.note},
          {PageItem::QuestionHead, &page.question}, {PageItem::QuestionText, &page.questionText}}) {
        setText(items_[item], *text);
    }
    setText(titles_[PageItem::OnCard], page.onTitle);
    if (!content_.otherPicture.empty()) {
        setText(items_[PageItem::GamePicture], content_.otherPicture);
    }
    for (size_t i = 0; i < std::min(about_.size(), content_.about.size()); ++i) {
        setText(about_[i].first, content_.about[i].first);
        setText(about_[i].second, content_.about[i].second);
    }
    styleButton(items_[PageItem::Fix], page.question.empty() ? ButtonKind::Small : ButtonKind::Primary,
                Color::Panel);
    setTextColor(items_[PageItem::AntiCheatNote], page.canAccept ? Color::Warn : Color::Dim);
    layout();
    if (newIcon) {
        RECT icon = layout_.items[PageItem::Icon];
        OffsetRect(&icon, 0, -offset_);
        InvalidateRect(window_, &icon, FALSE);
    }
}

void PageView::showNone(const EmptyPage& page) {
    hasGame_ = false;
    offset_ = 0;
    setText(sentence_, page.sentence);
    setText(hint_, page.hint);
    EnableWindow(find_, page.offerFind);
    layout();
}

void PageView::updateHead() {
    const PageHead& head = content_.head;
    const size_t state = stateLength(head);
    setText(state_, head.line.substr(0, state));
    setText(items_[PageItem::Line], head.line.substr(state));
    setTextColor(items_[PageItem::Line], colorOf(head.tone));
    setText(mute_, head.button == PageButton::Unmute ? L"Unmute" : L"Mute");
    const BOOL canStart = head.button != PageButton::Starting;
    if (GetFocus() == start_ && !canStart) {
        SetFocus(GetParent(window_));  // Det försvinner annars på en knapp som inte går att trycka på, för bövelen.
    }
    EnableWindow(start_, canStart);
}

void PageView::updateSound() {
    const SoundRow& sound = content_.page.sound;
    picker_.show(content_.outputs);
    if (picker_.isOpen()) {
        return;  // The user is about to choose one.
    }
    for (const auto& [item, from] : {std::pair{PageItem::SoundScreen, SoundFrom::Screen},
                                     {PageItem::SoundDefault, SoundFrom::WindowsDefault},
                                     {PageItem::SoundFixed, SoundFrom::Fixed}}) {
        const bool enabled = from != SoundFrom::Screen || sound.canUseScreen;
        setCheck(items_[item], {.checked = sound.from == from, .enabled = enabled});
    }
    keepReachable(std::array{items_[PageItem::SoundScreen], items_[PageItem::SoundDefault],
                             items_[PageItem::SoundFixed]});
}

void PageView::updateTiles() {
    const MonitorOptions& monitors = content_.monitors;
    const auto wanted = static_cast<size_t>(std::ranges::count_if(
        monitors.options, [](const MonitorOption& option) { return option.bounds.has_value(); }));
    while (tiles_.size() > wanted) {
        if (GetFocus() == tiles_.back()) {
            SetFocus(GetParent(window_));
        }
        tips_.remove(tiles_.back());
        DestroyWindow(tiles_.back());
        tiles_.pop_back();
    }
    while (tiles_.size() < wanted) {
        const HWND tile = add(WC_BUTTONW, L"", BS_PUSHBUTTON | BS_NOTIFY,
                              kTile + static_cast<int>(tiles_.size()));
        if (tile == nullptr) {
            break;
        }
        styleTile(tile, Color::Panel);
        SetWindowPos(tile, tiles_.empty() ? titles_[PageItem::ScreenCard] : tiles_.back(), 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        tiles_.push_back(tile);
    }
    for (size_t i = 0; i < tiles_.size(); ++i) {
        const MonitorOption& option = monitors.options[i + 1];
        const bool chosen = i + 1 == monitors.selected;
        // Syns inte, men en skärmläsare läser upp skiten.
        std::wstring spoken = option.label + (chosen ? L", chosen" : L"");
        // Ett ensamt & äts upp som snabbtangent, så det får bli två.
        for (size_t at = 0; (at = spoken.find(L'&', at)) != std::wstring::npos; at += 2) {
            spoken.insert(at, 1, L'&');
        }
        setText(tiles_[i], spoken);
        setTile(tiles_[i], option.name, option.size, chosen);
        tips_.set(tiles_[i], option.label);
        // Tab gets to the chosen one, or to the first, and the arrow keys to the others.
        const bool first = monitors.selected > tiles_.size();
        LONG_PTR style = GetWindowLongPtrW(tiles_[i], GWL_STYLE) & ~(WS_TABSTOP | WS_GROUP);
        style |= (chosen || (first && i == 0) ? WS_TABSTOP : 0) | (i == 0 ? WS_GROUP : 0);
        SetWindowLongPtrW(tiles_[i], GWL_STYLE, style);
    }
    const bool none = monitors.selected == 0;
    setTile(none_, L"don't move it", L"it stays where it opens", none, true);
    setText(none_, std::wstring(L"don't move it, it stays where it opens") + (none ? L", chosen" : L""));
    SetWindowLongPtrW(none_, GWL_STYLE,
                      (GetWindowLongPtrW(none_, GWL_STYLE) & ~(WS_TABSTOP | WS_GROUP)) |
                          (none ? WS_TABSTOP : 0) | (tiles_.empty() ? WS_GROUP : 0));
}

void PageView::layout() {
    RECT client{};
    GetClientRect(window_, &client);
    const UINT dpi = GetDpiForWindow(window_);
    const auto px = [dpi](int size) { return Theme::px(size, dpi); };

    std::map<HWND, RECT> places;
    if (hasGame_) {
        const HWND button = headButton();
        PageTexts texts{.screenNote = content_.screenNote,
                        .buttonWidth = buttonWidth(button, dpi),
                        .useAnywayWidth = buttonWidth(items_[PageItem::UseAnyway], dpi),
                        .fixWidth = buttonWidth(items_[PageItem::Fix], dpi),
                        .choosePictureWidth =
                            content_.canRemove ? buttonWidth(items_[PageItem::ChoosePicture], dpi) : 0,
                        .findCoverWidth =
                            content_.canRemove ? buttonWidth(items_[PageItem::FindCover], dpi) : 0,
                        .gamePictureWidth = content_.canRemove && !content_.otherPicture.empty()
                                                ? buttonWidth(items_[PageItem::GamePicture], dpi)
                                                : 0,
                        .openFolderWidth = buttonWidth(items_[PageItem::OpenFolder], dpi),
                        .removeWidth =
                            content_.canRemove ? buttonWidth(items_[PageItem::Remove], dpi) : 0};
        const HFONT body = theme().font(FontRole::Body, dpi);
        for (size_t i = 0; i < texts.soundWidths.size(); ++i) {
            constexpr PageItem kChoices[] = {PageItem::SoundScreen, PageItem::SoundDefault,
                                             PageItem::SoundFixed};
            texts.soundWidths[i] = textSize(textOf(items_[kChoices[i]]), body).cx + px(26);
        }
        for (const auto& [name, value] : content_.about) {
            texts.about.push_back(value);
        }
        for (const MonitorOption& option : content_.monitors.options) {
            if (option.bounds) {
                texts.screens.push_back(*option.bounds);
            }
        }
        const PageLayout before = std::exchange(
            layout_, layoutPage(content_.page, texts, client.right, dpi, [dpi](const std::wstring& text, int width) {
                                    return textHeight(text, theme().font(FontRole::Small, dpi), width);
                                }));
        offset_ = std::clamp(offset_, 0, std::max<int>(0, layout_.height - client.bottom));
        const auto& at = layout_.items;
        for (const auto& [item, control] : items_) {
            if (const auto place = at.find(item); place != at.end()) {
                places[control] = place->second;
            }
        }
        places[button] = at.at(PageItem::Button);
        const std::wstring state = content_.head.line.substr(0, stateLength(content_.head));
        RECT& line = places[items_[PageItem::Line]];
        if (!state.empty()) {
            const int width = textSize(state, theme().font(FontRole::Body, dpi)).cx;
            places[state_] = {line.left, line.top, line.left + width, line.bottom};
            line.left += width;
        }
        for (const auto& [card, title] : titles_) {
            const RECT& box = at.at(card);
            places[title] = {box.left + px(12), box.top + px(6), box.right - px(12), box.top + px(25)};
        }
        for (size_t i = 0; i < std::min(about_.size(), content_.about.size()); ++i) {
            const auto which = static_cast<int>(i);
            places[about_[i].first] =
                at.at(static_cast<PageItem>(static_cast<int>(PageItem::About) + which));
            places[about_[i].second] =
                at.at(static_cast<PageItem>(static_cast<int>(PageItem::AboutValue) + which));
        }
        const ScreenTiles& screens = layout_.screens;
        for (size_t i = 0; i < std::min(tiles_.size(), screens.screens.size()); ++i) {
            places[tiles_[i]] = screens.screens[i];
        }
        places[none_] = screens.none;
        for (const PageItem item : {PageItem::Name, PageItem::Line}) {
            const RECT& place = places[items_[item]];
            const std::wstring& text = item == PageItem::Name ? content_.name : content_.head.line;
            const HFONT font =
                theme().font(item == PageItem::Name ? FontRole::Title : FontRole::Body, dpi);
            const LONG room = place.right - at.at(item).left;
            // A tip only for what is cut off. Att läsa samma sak två gånger är bara irriterande.
            tips_.set(items_[item], textSize(text, font).cx > room ? text : L"");
        }
        // The boxes of the cards are painted by the page, so no control does it when they move.
        if (before.items.size() != layout_.items.size() || before.height != layout_.height) {
            InvalidateRect(window_, nullptr, FALSE);
        }
    } else {
        const int width = std::min<int>(client.right - px(32), px(520));
        const int left = (client.right - width) / 2;
        int y = client.bottom / 2 - px(48);
        places[sentence_] = {left, y, left + width, y + px(20)};
        y += px(20 + 8);
        std::wstring hint(static_cast<size_t>(GetWindowTextLengthW(hint_)), L'\0');
        GetWindowTextW(hint_, hint.data(), static_cast<int>(hint.size()) + 1);
        if (!hint.empty()) {
            const int height = textHeight(hint, theme().font(FontRole::Small, dpi), width);
            places[hint_] = {left, y, left + width, y + height};
            y += height + px(14);
        }
        if (IsWindowEnabled(find_)) {
            const int button = buttonWidth(find_, dpi);
            places[find_] = {(client.right - button) / 2, y, (client.right + button) / 2, y + px(27)};
        }
    }

    bool moved = false;
    std::optional<Mover> mover(std::in_place, static_cast<int>(places.size()));
    for (HWND child = GetWindow(window_, GW_CHILD); child != nullptr;
         child = GetWindow(child, GW_HWNDNEXT)) {
        if (child == bar_.window()) {
            continue;
        }
        const auto place = places.find(child);
        const bool isShown = (GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE) != 0;
        if (place == places.end()) {
            if (isShown) {
                const bool hadFocus = GetFocus() == child;
                ShowWindow(child, SW_HIDE);
                moved = true;
                // Tangentbordet får inte sitta kvar i något som ingen ser. Då är det kört, för helvete.
                if (hadFocus) {
                    SetFocus(GetParent(window_));
                }
            }
            continue;
        }
        RECT wanted = place->second;
        OffsetRect(&wanted, 0, -offset_);
        RECT now{};
        GetWindowRect(child, &now);
        MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&now), 2);
        if (child == picker_.window()) {
            wanted.bottom = wanted.top + now.bottom - now.top;  // Windows bestämmer den höjden själv, den fan.
        }
        if (!isShown || !EqualRect(&wanted, &now)) {
            mover->move(child, wanted, SWP_SHOWWINDOW);
            moved = true;
        }
    }
    mover.reset();
    MoveWindow(bar_.window(), client.right - px(ScrollBar::kWidth + 2), px(2), px(ScrollBar::kWidth),
               client.bottom - px(4), TRUE);
    bar_.set(hasGame_ ? layout_.height : 0, client.bottom, offset_);
    ShowWindow(bar_.window(), bar_.isNeeded() ? SW_SHOWNA : SW_HIDE);
    // What moves leaves its old skit behind on the page.
    if (moved) {
        RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
}

void PageView::scrollTo(int offset) {
    offset_ = offset;
    layout();
}

void PageView::bringIntoView(HWND control) {
    RECT area{};
    GetWindowRect(control, &area);
    MapWindowPoints(nullptr, window_, reinterpret_cast<POINT*>(&area), 2);
    RECT client{};
    GetClientRect(window_, &client);
    const int margin = Theme::px(14, GetDpiForWindow(window_));
    if (area.top < margin) {
        scrollTo(offset_ + area.top - margin);
    } else if (area.bottom > client.bottom - margin) {
        scrollTo(offset_ + area.bottom - client.bottom + margin);
    }
}

void PageView::paint(HDC target) {
    RECT client{};
    GetClientRect(window_, &client);
    const Canvas canvas(target, client);
    const HDC dc = canvas.dc();
    fill(dc, client, theme()[Color::Bg]);
    if (!hasGame_) {
        return;
    }
    const UINT dpi = GetDpiForWindow(window_);
    for (const auto& [item, title] : titles_) {
        RECT card = layout_.items[item];
        OffsetRect(&card, 0, -offset_);
        cardBox(dc, card, dpi);
    }
    if (const auto question = layout_.items.find(PageItem::QuestionCard);
        question != layout_.items.end()) {
        RECT card = question->second;
        OffsetRect(&card, 0, -offset_);
        roundBox(dc, card, Theme::px(6, dpi), theme()[Color::Panel], theme()[Color::Warn]);
    }
    const RECT& icon = layout_.items[PageItem::Icon];
    if (content_.icon != nullptr) {
        DrawIconEx(dc, icon.left, icon.top - offset_, content_.icon, icon.right - icon.left,
                   icon.bottom - icon.top, 0, nullptr, DI_NORMAL);
    }
}

LRESULT CALLBACK PageView::proc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* const self = windowObject(window, message, lParam, &PageView::window_);
    return self != nullptr ? self->handle(message, wParam, lParam)
                           : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT PageView::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    if (const auto result = answerControl(message, wParam, lParam)) {
        return *result;
    }
    switch (message) {
        case WM_COMMAND:
            if (LOWORD(wParam) == kOutput) {
                if (HIWORD(wParam) == CBN_SETFOCUS) {
                    bringIntoView(reinterpret_cast<HWND>(lParam));
                } else if (const auto chosen = picker_.answer(HIWORD(wParam))) {
                    chosenOutput_ = *chosen;
                    SendMessageW(GetParent(window_), message, MAKEWPARAM(kOutput, BN_CLICKED), lParam);
                    updateSound();  // Also if it was that one already.
                } else if (HIWORD(wParam) == CBN_CLOSEUP) {
                    updateSound();  // Closed without a choice.
                }
            } else if (LOWORD(wParam) == kSoundFixed && HIWORD(wParam) == BN_CLICKED) {
                if (content_.page.sound.from != SoundFrom::Fixed) {
                    picker_.open();  // Without an output there is nothing to save yet.
                }
            } else if (HIWORD(wParam) == BN_SETFOCUS) {
                bringIntoView(reinterpret_cast<HWND>(lParam));
            } else if (HIWORD(wParam) == BN_CLICKED && LOWORD(wParam) != kStatic) {
                SendMessageW(GetParent(window_), message, wParam, lParam);
            }
            return 0;
        case WM_SIZE:
        case WM_DPICHANGED_AFTERPARENT:
            layout();
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT area{};
            paint(BeginPaint(window_, &area));
            EndPaint(window_, &area);
            return 0;
        }
        case WM_PRINTCLIENT:
            paint(reinterpret_cast<HDC>(wParam));
            return 0;
        case WM_ERASEBKGND:
            return TRUE;
        case WM_MOUSEWHEEL: {
            UINT lines = 3;
            SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
            wheel_ += GET_WHEEL_DELTA_WPARAM(wParam) * static_cast<int>(std::min(lines, 20u));
            const int steps = wheel_ / WHEEL_DELTA;
            wheel_ -= steps * WHEEL_DELTA;
            scrollTo(offset_ - steps * Theme::px(26, GetDpiForWindow(window_)));
            return 0;
        }
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

}  // namespace gz
