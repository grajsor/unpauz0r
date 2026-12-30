#include "app/cover_window.h"

#include "app/cover_finder.h"
#include "ui/controls.h"
#include "ui/modal.h"
#include "ui/paint.h"
#include "ui/picture.h"

#include <commctrl.h>
#include <windowsx.h>

#include <algorithm>
#include <format>
#include <map>
#include <vector>

namespace gz {
namespace {

constexpr UINT kAnswers = WM_APP + 1;
constexpr int kMargin = 16;
constexpr int kButtonHeight = 27;
constexpr int kFieldHeight = 28;

enum Id {
    kHeading = 101,
    kText,
    kNote,
    kKey,
    kOpenSite,
    kSaveKey,
    kNameLabel,
    kName,
    kSearch,
    kGameLabel,
    kGame,
    kFound,
    kStatus,
    kBack,
    kMore,
    kCover = 200,
};

std::wstring problemText(CoverProblem problem) {
    switch (problem) {
        case CoverProblem::BadKey:
            return L"the site does not accept this key";
        case CoverProblem::Unreachable:
            return L"steamgriddb.com could not be reached";
        case CoverProblem::NoAnswer:
            return L"steamgriddb.com does not answer as it should · try again later";
        case CoverProblem::None:
            break;
    }
    return {};
}

int buttonWidth(HWND button, UINT dpi) {
    return std::max(Theme::px(76, dpi),
                    static_cast<int>(textSize(textOf(button), theme().font(FontRole::Body, dpi)).cx) +
                        Theme::px(26, dpi));
}

class CoverModal : public Modal {
protected:
    explicit CoverModal(const std::string& site) : site_(site) {}

    // First of all in build().
    void startFinder() {
        finder_.emplace(site_, [window = window()] { PostMessageW(window, kAnswers, 0, 0); });
    }

    void label(int id, const std::wstring& text, FontRole font, Color color) {
        styleText(add(WC_STATICW, text, SS_NOPREFIX | SS_EDITCONTROL, id), font, color, Color::Panel);
    }
    void button(int id, const wchar_t* text, ButtonKind kind = ButtonKind::Normal) {
        styleButton(add(WC_BUTTONW, text,
                        WS_TABSTOP | (id == defaultButton() ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON), id),
                    kind, Color::Panel);
    }
    void message(UINT message, WPARAM, LPARAM) override {
        if (message == kAnswers) {
            for (CoverAnswer& answer : finder_->take()) {
                take(answer);
            }
        }
    }
    virtual void take(CoverAnswer& answer) = 0;

    const std::string site_;
    std::optional<CoverFinder> finder_;
};

class KeyWindow : public CoverModal {
public:
    KeyWindow(const std::string& site, std::wstring note, const std::function<void()>& openPage)
        : CoverModal(site), problem_(std::move(note)), openPage_(openPage) {}

    std::optional<std::string> show(HWND owner, int left) {
        run(owner, kTitle, {.left = left});
        return key_;
    }

private:
    static constexpr wchar_t kTitle[] = L"covers come from steamgriddb.com";

    void build() override {
        startFinder();
        label(kHeading, kTitle, FontRole::Body, Color::Bright);
        label(kText,
              L"The site needs a key of your own. It is free, and you only have to do this once:\n\n"
              L"1  log in there with your Steam account\n"
              L"2  generate an API key and copy it\n"
              L"3  paste it here",
              FontRole::Body, Color::Fg);
        // Ingen jävel på en annan skärm ska kunna läsa den.
        styleEdit(add(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL | ES_PASSWORD, kKey), L"paste your key here",
                  Color::Panel);
        label(kNote, problem_, FontRole::Small, Color::Warn);
        button(IDCANCEL, L"Cancel");
        button(kOpenSite, L"Open the Site");
        button(kSaveKey, L"Save Key", ButtonKind::Primary);
    }

    SIZE arrange(UINT dpi) override {
        const auto px = [dpi](int size) { return Theme::px(size, dpi); };
        const HFONT font = theme().font(FontRole::Body, dpi);
        const int width = px(560);
        const int margin = px(kMargin);
        const int inside = width - 2 * margin;
        int y = px(12);
        const auto text = [&](int id, int below) {
            const int height = textHeight(textOf(item(id)), font, inside);
            place(id, margin, y, inside, height);
            y += height + px(below);
        };
        text(kHeading, 4);
        text(kText, 14);
        place(kKey, margin, y, inside, px(kFieldHeight));
        y += px(kFieldHeight + 6);
        place(kNote, margin, y, inside, theme().lineHeight(FontRole::Small, dpi));
        y += theme().lineHeight(FontRole::Small, dpi) + px(8);
        int right = width - margin;
        for (const int id : {static_cast<int>(kSaveKey), static_cast<int>(kOpenSite), IDCANCEL}) {
            const int wide = buttonWidth(item(id), dpi);
            place(id, right - wide, y, wide, px(kButtonHeight));
            right -= wide + px(8);
        }
        return {width, y + px(kButtonHeight + 14)};
    }

    void command(int id, int code) override {
        if (id == IDCANCEL) {
            cancel();
        } else if (code == BN_CLICKED && id == kOpenSite) {
            openPage_();
            giveKeysTo(kKey);
        } else if (code == BN_CLICKED && (id == kSaveKey || id == IDOK)) {
            tried_ = coverKeyFrom(textOf(item(kKey)));
            finder_->forget();
            if (tried_.empty()) {
                note(L"paste the key first", Color::Warn);
                return;
            }
            note(L"trying the key…", Color::Dim);
            finder_->setKey(tried_);
            finder_->findGames(L"Portal");
        }
    }

    void take(CoverAnswer& answer) override {
        if (answer.problem == CoverProblem::None) {
            key_ = tried_;
            close();
        } else {
            note(problemText(answer.problem), Color::Warn);
        }
    }

    void note(const std::wstring& text, Color color) {
        setTextColor(item(kNote), color);
        setText(item(kNote), text);
    }

    void cancel() override { close(); }
    int defaultButton() const override { return kSaveKey; }
    HWND first() const override { return item(kKey); }

    std::wstring problem_;
    const std::function<void()>& openPage_;
    std::string tried_;
    std::optional<std::string> key_;
};

class CoversWindow : public CoverModal {
public:
    CoversWindow(const std::string& site, const std::string& key, const std::wstring& name)
        : CoverModal(site), key_(key), name_(name) {}
    ~CoversWindow() override {
        for (const auto& [index, icon] : icons_) {
            DestroyIcon(icon);
        }
    }

    CoverChoice show(HWND owner, int left) {
        run(owner, L"covers for " + name_, {.left = left});
        return std::move(choice_);
    }

private:
    static constexpr int kAcross = 6;
    static constexpr int kShown = 2 * kAcross;
    static constexpr int kTile = 100;
    static constexpr int kTileHeight = 124;
    static constexpr int kGap = 9;
    static constexpr int kPicture = 88;

    void build() override {
        startFinder();
        finder_->setKey(key_);
        label(kHeading, L"covers for " + name_, FontRole::Body, Color::Bright);
        label(kNameLabel, L"name", FontRole::Body, Color::Dim);
        styleEdit(add(WC_EDITW, name_, WS_TABSTOP | ES_AUTOHSCROLL, kName), L"name of the game", Color::Panel);
        SendMessageW(item(kName), EM_LIMITTEXT, 100, 0);
        button(kSearch, L"Search");
        label(kGameLabel, L"game", FontRole::Body, Color::Dim);
        add(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL,
            kGame);
        styleCombo(item(kGame), Color::Panel);
        setName(item(kGame), L"game that was found");
        label(kFound, L"", FontRole::Small, Color::Dim);
        for (int i = 0; i < kShown; ++i) {
            stylePicture(add(WC_BUTTONW, L"", WS_TABSTOP | BS_PUSHBUTTON, kCover + i), nullptr, kPicture,
                         Color::Panel);
            ShowWindow(item(kCover + i), SW_HIDE);
        }
        label(kStatus, L"", FontRole::Small, Color::Dim);
        button(kBack, L"Back");
        button(kMore, L"More");
        button(IDCANCEL, L"Cancel");
        search();
    }

    SIZE arrange(UINT dpi) override {
        const auto px = [dpi](int size) { return Theme::px(size, dpi); };
        const int margin = px(kMargin);
        const int width = 2 * margin + kAcross * px(kTile) + (kAcross - 1) * px(kGap);
        const int inside = width - 2 * margin;
        const int field = margin + px(71);
        const int fieldWidth = px(347);
        const int beside = field + fieldWidth + px(8);
        const int line = theme().lineHeight(FontRole::Body, dpi);
        const int small = theme().lineHeight(FontRole::Small, dpi);
        int y = px(12);
        place(kHeading, margin, y, inside, line);
        y = px(40);
        place(kNameLabel, margin, y + px(5), field - margin - px(8), line);
        place(kName, field, y, fieldWidth, px(kFieldHeight));
        place(kSearch, beside, y, buttonWidth(item(kSearch), dpi), px(kFieldHeight));
        y += px(kFieldHeight + 8);
        place(kGameLabel, margin, y + px(5), field - margin - px(8), line);
        place(kGame, field, y, fieldWidth, px(300));
        place(kFound, beside, y + px(7), width - margin - beside, small);
        y += px(kFieldHeight + 13);
        for (int i = 0; i < kShown; ++i) {
            place(kCover + i, margin + i % kAcross * px(kTile + kGap),
                  y + i / kAcross * px(kTileHeight + kGap), px(kTile), px(kTileHeight));
        }
        y += 2 * px(kTileHeight + kGap) + px(8);
        int right = width - margin;
        for (const int id : {IDCANCEL, static_cast<int>(kMore), static_cast<int>(kBack)}) {
            const int wide = buttonWidth(item(id), dpi);
            place(id, right - wide, y, wide, px(kButtonHeight));
            right -= wide + px(8);
        }
        place(kStatus, margin, y + px(6), right - margin, small);
        return {width, y + px(kButtonHeight + 14)};
    }

    void command(int id, int code) override {
        if (id == IDCANCEL) {
            cancel();
        } else if (id == kGame) {
            if (code == CBN_SELCHANGE) {
                findCovers();
            }
        } else if (code != BN_CLICKED) {
            return;
        } else if (id == kSearch) {
            search();
        } else if (id == kBack && page_ > 0) {
            --page_;
            showPage();
        } else if (id == kMore && hasMore()) {
            ++page_;
            showPage();
        } else if (id >= kCover && id < kCover + kShown) {
            const size_t index = indexOf(id - kCover);
            if (index < covers_.size() && wanted_ == 0) {
                finder_->forget();
                asked_.clear();
                isWaiting_ = false;
                wanted_ = finder_->getPicture(covers_[index].url);
                status(L"getting it…", Color::Dim);
            }
        }
    }

    size_t indexOf(int tile) const { return static_cast<size_t>(page_ * kShown + tile); }
    bool hasMore() const { return (page_ + 1) * kShown < total_; }

    void status(const std::wstring& text, Color color) {
        setTextColor(item(kStatus), color);
        setText(item(kStatus), text);
    }

    void forgetCovers() {
        finder_->forget();
        asked_.clear();
        wanted_ = 0;
        isWaiting_ = false;
        covers_.clear();
        for (const auto& [index, icon] : icons_) {
            DestroyIcon(icon);
        }
        icons_.clear();
        total_ = 0;
        page_ = 0;
        answers_ = 0;
    }

    void clear() {
        for (int i = 0; i < kShown; ++i) {
            setPicture(item(kCover + i), nullptr, L"");
        }
        forgetCovers();
        showPage();
    }

    void search() {
        const std::wstring name = textOf(item(kName));
        if (name.find_first_not_of(L' ') == std::wstring::npos) {
            return;
        }
        searched_ = name;
        clear();
        games_.clear();
        ComboBox_ResetContent(item(kGame));
        if (GetFocus() == item(kGame)) {
            giveKeysTo(kName);  // En avstängd kontroll behåller dem och gör inte ett skit med dem.
        }
        EnableWindow(item(kGame), FALSE);
        setText(item(kFound), L"");
        isWaiting_ = true;
        finder_->findGames(name);
        status(L"searching…", Color::Dim);
    }

    void findCovers() {
        const int game = ComboBox_GetCurSel(item(kGame));
        if (game < 0 || game >= static_cast<int>(games_.size())) {
            return;
        }
        clear();
        isWaiting_ = true;
        finder_->findCovers(games_[static_cast<size_t>(game)].id, 0);
        status(L"looking for covers…", Color::Dim);
    }

    void take(CoverAnswer& answer) override {
        if (answer.problem == CoverProblem::BadKey) {
            choice_.isKeyBad = true;
            close();
        } else if (const auto small = asked_.find(answer.question); small != asked_.end()) {
            const size_t index = small->second;
            asked_.erase(small);
            if (const HICON icon = iconFromBytes(answer.bytes, Theme::px(kPicture, dpi()))) {
                icons_[index] = icon;
                showPage();
            }
        } else if (answer.question == wanted_) {
            wanted_ = 0;
            choice_.bytes = std::move(answer.bytes);
            if (!choice_.bytes.empty()) {
                close();
                return;
            }
            showPage();
            status(problemText(answer.problem), Color::Warn);
        } else if (isWaiting_) {
            isWaiting_ = false;
            if (answer.problem != CoverProblem::None) {
                status(problemText(answer.problem), Color::Warn);
            } else if (games_.empty()) {
                takeGames(answer.games);
            } else {
                takeCovers(answer.list);
            }
        }
    }

    void takeGames(std::vector<CoverGame>& games) {
        games_ = std::move(games);
        if (games_.empty()) {
            status(L"no game found · try another name", Color::Warn);
            return;
        }
        for (const CoverGame& game : games_) {
            ComboBox_AddString(item(kGame), game.name.c_str());
        }
        ComboBox_SetCurSel(item(kGame), 0);
        EnableWindow(item(kGame), TRUE);
        setText(item(kFound), games_.size() == 1 ? L"1 game found"
                                                 : std::format(L"{} games found", games_.size()));
        findCovers();
    }

    void takeCovers(CoverList& list) {
        ++answers_;
        const bool isFirst = covers_.empty();
        // Ett svar utan något är slutet, vad fan sajten än har påstått.
        total_ = list.covers.empty() ? static_cast<int>(covers_.size())
                                     : std::max(list.total, static_cast<int>(covers_.size() + list.covers.size()));
        std::ranges::move(list.covers, std::back_inserter(covers_));
        while (page_ > 0 && page_ * kShown >= total_) {
            --page_;
        }
        showPage();
        if (covers_.empty()) {
            status(L"no covers for this game", Color::Warn);
        }
        // Till omslagen, men inte bort från det man håller på att skriva. Sånt är för jävligt.
        const HWND focus = GetFocus();
        if (isFirst && !covers_.empty() && textOf(item(kName)) == searched_ &&
            (focus == item(kName) || focus == item(kSearch))) {
            giveKeysTo(kCover);
        }
    }

    void showPage() {
        const HWND focus = GetFocus();
        for (int i = 0; i < kShown; ++i) {
            const size_t index = indexOf(i);
            const HWND tile = item(kCover + i);
            const bool isThere = index < covers_.size();
            if (isThere) {
                const auto icon = icons_.find(index);
                const std::wstring& author = covers_[index].author;
                setPicture(tile, icon != icons_.end() ? icon->second : nullptr,
                           author.empty() ? L"cover " + std::to_wstring(index + 1) : L"by " + author);
                const bool isAsked = std::ranges::any_of(
                    asked_, [index](const auto& question) { return question.second == index; });
                if (icon == icons_.end() && !isAsked && wanted_ == 0) {
                    asked_[finder_->getPicture(covers_[index].thumb)] = index;
                }
            }
            if (!isThere && focus == tile) {
                giveKeysTo(IDCANCEL);
            }
            ShowWindow(tile, isThere ? SW_SHOWNA : SW_HIDE);
        }
        const size_t end = std::min(covers_.size(), indexOf(kShown));
        if (end < indexOf(kShown) && static_cast<int>(covers_.size()) < total_ && !isWaiting_) {
            isWaiting_ = true;
            finder_->findCovers(games_[static_cast<size_t>(ComboBox_GetCurSel(item(kGame)))].id, answers_);
        }
        if (wanted_ == 0) {
            status(end > indexOf(0) ? std::format(L"{}–{} of {} · from steamgriddb.com", indexOf(0) + 1, end, total_)
                   : isWaiting_    ? std::wstring(L"looking for covers…")
                                   : std::wstring(),
                   Color::Dim);
        }
        for (const auto& [id, isOn] : {std::pair(kBack, page_ > 0), std::pair(kMore, hasMore())}) {
            if (!isOn && focus == item(id)) {
                giveKeysTo(IDCANCEL);
            }
            ShowWindow(item(id), isOn ? SW_SHOWNA : SW_HIDE);
        }
    }

    void cancel() override { close(); }
    int defaultButton() const override { return kSearch; }
    HWND first() const override { return item(kName); }

    const std::string key_;
    const std::wstring name_;
    std::wstring searched_;
    std::vector<CoverGame> games_;
    std::vector<Cover> covers_;
    int total_ = 0;
    int answers_ = 0;
    int page_ = 0;
    std::map<size_t, HICON> icons_;
    std::map<int, size_t> asked_;
    int wanted_ = 0;
    bool isWaiting_ = false;
    CoverChoice choice_;
};

}  // namespace

std::optional<std::string> askForCoverKey(HWND owner, int left, const std::string& site,
                                          const std::wstring& note, const std::function<void()>& openPage) {
    return KeyWindow(site, note, openPage).show(owner, left);
}

CoverChoice chooseCover(HWND owner, int left, const std::string& site, const std::string& key,
                        const std::wstring& name) {
    return CoversWindow(site, key, name).show(owner, left);
}

}  // namespace gz
