#include "app/add_view.h"

#include "app/choose_file.h"

#include "app/main_layout.h"
#include "app/resource.h"
#include "core/engine.h"
#include "core/game_finder.h"
#include "core/game_path.h"
#include "core/log.h"
#include "ui/paint.h"

#include <ole2.h>  // First, for the rest.

#include <commctrl.h>
#include <shlobj.h>
#include <windowsx.h>
#include <wrl/client.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <iterator>
#include <mutex>
#include <thread>
#include <utility>

namespace gz {
namespace {

using Microsoft::WRL::ComPtr;

constexpr UINT kFound = WM_APP + 1;
constexpr UINT kIconsReady = WM_APP + 2;

constexpr wchar_t kSteamPlace[] = L"Steam";
constexpr wchar_t kGogPlace[] = L"GOG";
constexpr wchar_t kAddedPlace[] = L"added to Steam";
constexpr wchar_t kPickedPlace[] = L"picked by hand";
constexpr wchar_t kDrives[] = L"your drives";

// The best source of a name comes first.
enum Rank { kPickedByHand, kInstalledBySteam, kFromGog, kAddedToSteam, kInFolder };

struct Source {
    std::wstring from;
    int rank = 0;
    std::vector<FoundGame> games;
};

struct Found {
    std::wstring in;
    std::vector<Source> sources;
    std::vector<std::wstring> folders;
    std::vector<std::wstring> missing;
};

// The saved ones, also under the path that the search gives them.
std::vector<GameProfile> withRealPaths(std::vector<GameProfile> saved) {
    const size_t count = saved.size();
    for (size_t i = 0; i < count; ++i) {
        GameProfile real = saved[i];
        real.exePath = realExe(real.exePath);
        saved.push_back(std::move(real));
    }
    return saved;
}

Found lookIn(const std::wstring& place, const std::stop_token& stop) {
    Found found;
    if (place == kDrives) {
        found.folders = usualGameFolders(builtInDrives());
        return found;
    }
    Steam steam(steamFolder());
    if (place == kSteamPlace) {
        SteamGames games = findSteamGames(steam, stop);
        found.sources.push_back({kSteamPlace, kInstalledBySteam, std::move(games.installed)});
        found.sources.push_back({kAddedPlace, kAddedToSteam, std::move(games.added)});
        found.missing = std::move(games.missing);
    } else if (place == kGogPlace) {
        found.sources.push_back({kGogPlace, kFromGog, findGogGames(stop)});
    } else {
        found.sources.push_back({place, kInFolder, findGamesInFolder(place, stop)});
    }
    for (Source& source : found.sources) {
        for (FoundGame& game : source.games) {
            if (stop.stop_requested()) {
                return found;
            }
            addFacts(game, steam);
        }
    }
    return found;
}

std::wstring joined(const std::vector<std::wstring>& parts, const wchar_t* between) {
    std::wstring all;
    for (const std::wstring& part : parts) {
        all += (all.empty() ? L"" : between) + part;
    }
    return all;
}

struct OptionBox {
    int id;
    const wchar_t* text;
    bool GameOptions::*option;
    bool needsScreen;
    bool GameOptions::*parent;
};

constexpr OptionBox kOptionBoxes[] = {
    {IDC_FIND_BORDERLESS, L"fill the screen", &GameOptions::borderless, true, nullptr},
    {IDC_FIND_SOUND, L"sound on this screen too", &GameOptions::sound, true, &GameOptions::borderless},
    {IDC_FIND_KEEP_RUNNING, L"keep the game running", &GameOptions::keepRunning, false, nullptr},
    {IDC_FIND_CONTROLLER, L"controller stays with it", &GameOptions::controller, false,
     &GameOptions::keepRunning},
};

constexpr std::pair<const wchar_t*, const wchar_t*> kPlaces[] = {{L"", L"everywhere"},
                                                                 {kRunningPlace, kRunningPlace},
                                                                 {kSteamPlace, kSteamPlace},
                                                                 {kAddedPlace, kAddedPlace},
                                                                 {kGogPlace, kGogPlace}};

}  // namespace

// Delas med trådarna, som kan leva längre än sidan om disken är seg som fan.
struct AddView::Inbox {
    std::mutex mutex;
    HWND window = nullptr;
    std::vector<Found> found;
};

AddView::AddView(AddActions actions)
    : actions_(std::move(actions)), inbox_(std::make_shared<Inbox>()) {}

AddView::~AddView() {
    stop_.request_stop();
    const std::scoped_lock lock(inbox_->mutex);
    inbox_->window = nullptr;
}

void AddView::build() {
    inbox_->window = window();
    icons_.emplace([window = window()] { PostMessageW(window, kIconsReady, 0, 0); });
    tips_.create(window());
    const auto label = [this](const wchar_t* text, int id, Color surface, DWORD style = 0) {
        add(WC_STATICW, text, SS_NOPREFIX | SS_NOTIFY | style, id);
        styleText(item(id), FontRole::Small, Color::Dim, surface);
    };
    const auto button = [this](const wchar_t* text, int id, ButtonKind kind, Color surface) {
        add(WC_BUTTONW, text, WS_TABSTOP | BS_PUSHBUTTON, id);
        styleButton(item(id), kind, surface);
    };
    label(L"where to look", IDC_FIND_WHERE, Color::Panel);
    places_.create(window(), IDC_FIND_PLACES, IDC_FIND_PLACES_SCROLL, TableKind::Places, {}, {});
    setName(places_.window(), L"where to look");
    label(L"my folders", IDC_FIND_MY_FOLDERS, Color::Panel);
    folderTable_.create(window(), IDC_FIND_FOLDERS, IDC_FIND_FOLDERS_SCROLL, TableKind::Places, {},
                        [this](size_t row) { removeFolder(row); });
    setName(folderTable_.window(), L"my folders");
    button(L"Add a &Folder…", IDC_FIND_ADD_FOLDER, ButtonKind::Normal, Color::Panel);
    label(L"not in any of these?", IDC_FIND_NOT_THERE, Color::Panel);
    button(L"&Pick a Game File…", IDC_FIND_PICK_FILE, ButtonKind::Normal, Color::Panel);
    splitter_.create(window(), IDC_FIND_SPLITTER, actions_.pullEdge, actions_.edgePulled);

    add(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_FIND_FILTER);
    styleEdit(item(IDC_FIND_FILTER), L"filter", Color::Bg);
    label(L"", IDC_FIND_STATUS, Color::Bg, SS_ENDELLIPSIS);
    add(WC_BUTTONW, L"", WS_TABSTOP | BS_3STATE, IDC_FIND_ALL);
    styleCheck(item(IDC_FIND_ALL), Color::Panel);
    setName(item(IDC_FIND_ALL), L"pick all that are shown");
    label(L"game", IDC_FIND_HEAD_NAME, Color::Panel);
    label(L"found in", IDC_FIND_HEAD_FROM, Color::Panel);
    label(L"good to know", IDC_FIND_HEAD_NOTE, Color::Panel);
    table_.create(window(), IDC_FIND_LIST, IDC_FIND_LIST_SCROLL, TableKind::Checks,
                  [this](size_t row) { toggle(row); }, {});
    setName(table_.window(), L"games");
    label(L"", IDC_FIND_PATH, Color::Bg, SS_PATHELLIPSIS);
    button(L"Choose Another File…", IDC_FIND_OTHER_FILE, ButtonKind::Small, Color::Bg);

    add(WC_STATICW, L"set up the games I add", SS_NOPREFIX, IDC_FIND_SETUP);
    styleText(item(IDC_FIND_SETUP), FontRole::Body, Color::Fg, Color::Bar);
    label(L"which screen", IDC_FIND_PLAY_ON, Color::Panel);
    add(WC_COMBOBOXW, L"", WS_TABSTOP | CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS,
        IDC_FIND_SCREEN);
    styleCombo(item(IDC_FIND_SCREEN), Color::Panel);
    for (const OptionBox& box : kOptionBoxes) {
        add(WC_BUTTONW, box.text, WS_TABSTOP | BS_AUTOCHECKBOX, box.id);
        styleCheck(item(box.id), Color::Panel);
    }
    button(L"&Add Games", IDC_FIND_ADD, ButtonKind::Primary, Color::Bg);
}

void AddView::arrange(SIZE client) {
    const int edge = px(10);
    const int gap = px(12);
    const int button = px(28);
    const MainLayout main = layoutMain({client.cx, std::max<LONG>(client.cy, px(200))}, dpi(), listWidth_);
    side_ = main.splitter.right;
    const int right = main.filter.right;
    MoveWindow(splitter_.window(), main.splitter.left, 0, main.splitter.right - main.splitter.left,
               client.cy, TRUE);
    boxes_.clear();
    int y = px(8);
    const auto labelled = [&](int id) {
        place(id, {edge + px(6), y, right, y + px(15)});
        y += px(15 + 5);
    };
    const auto boxed = [&](Table& table, int height) {
        boxes_.push_back({edge, y, right, y + height + 2});
        table.move({edge + 1, y + 1, right - 1, y + 1 + height});
        y += height + 2;
    };
    labelled(IDC_FIND_WHERE);
    boxed(places_, static_cast<int>(std::size(kPlaces)) * places_.rowHeight());
    y += gap;
    labelled(IDC_FIND_MY_FOLDERS);
    const int below = px(8) + button + gap + px(20) + button + edge;
    const int wanted = std::max(1, static_cast<int>(folders_.folders().size())) * folderTable_.rowHeight();
    boxed(folderTable_, std::clamp<int>(client.cy - y - below - 2, folderTable_.rowHeight(), wanted));
    y += px(8);
    place(IDC_FIND_ADD_FOLDER, {edge, y, right, y + button});
    y += button + gap;
    labelled(IDC_FIND_NOT_THERE);
    place(IDC_FIND_PICK_FILE, {edge, y, right, y + button});

    const bool wide = client.cx - side_ >= px(960);
    const int margin = px(wide ? 22 : 16);
    const int left = side_ + margin;
    const int end = client.cx - margin;
    y = px(wide ? 20 : 14);
    const int filter = std::min<int>(px(420), (end - left) * 2 / 5);
    place(IDC_FIND_FILTER, {left, y, left + filter, y + button});
    place(IDC_FIND_STATUS, {left + filter + px(12), y + px(7), end, y + px(23)});
    y += button + gap;

    const int column = wide ? px(340) : 0;
    const int tableEnd = wide ? end - column - px(14) : end;
    const int pathLine = px(8 + 24);
    const bool stacked = !wide && end - left < px(24 + 12 + 2 * 240);
    const int lines = wide || stacked ? 4 : 2;
    const int setup = px(1 + kCardHead + 10 + 28 + 6 + lines * 26 + 8);
    const int bottom = client.cy - margin - pathLine - (wide ? 0 : gap + setup + gap + px(36));
    box_ = {left, y, tableEnd, std::max(y + px(28 + 3) + table_.rowHeight(), bottom)};
    table_.move({left + 1, y + px(28), tableEnd - 1, box_.bottom - px(3)});
    const TableColumns columns = table_.columns();
    const auto head = [&](int id, const RECT& area) {
        place(id, {left + 1 + area.left, y + px(7), left + 1 + area.right, y + px(23)});
    };
    place(IDC_FIND_ALL, {left + 1 + columns.check.left, y + px(2), left + 1 + columns.check.right,
                         y + px(26)});
    head(IDC_FIND_HEAD_NAME, columns.name);
    head(IDC_FIND_HEAD_FROM, columns.second);
    head(IDC_FIND_HEAD_NOTE, columns.third);
    const int path = box_.bottom + px(8);
    const int other = px(168);
    place(IDC_FIND_PATH, {left + px(2), path + px(4), tableEnd - other - px(12), path + px(20)});
    place(IDC_FIND_OTHER_FILE, {tableEnd - other, path, tableEnd, path + px(24)});

    const int cardLeft = wide ? end - column : left;
    int at = wide ? y : path + px(24) + gap;
    card_ = {cardLeft, at, end, at};
    place(IDC_FIND_SETUP, {cardLeft + px(12), at + px(6), end - px(12), at + px(25)});
    at += px(1 + kCardHead + 10);
    const int inner = cardLeft + px(12);
    const int innerRight = end - px(12);
    const int half = (innerRight - inner - px(12)) / 2;
    if (wide) {
        place(IDC_FIND_PLAY_ON, {inner, at, innerRight, at + px(15)});
        place(IDC_FIND_SCREEN, {inner, at + px(19), innerRight, at + px(19 + 240)});
        at += px(19 + 27 + 12);
    } else {
        place(IDC_FIND_PLAY_ON, {inner, at + px(6), inner + px(96), at + px(21)});
        place(IDC_FIND_SCREEN, {inner + px(100), at, innerRight, at + px(240)});
        at += px(28 + 6);
    }
    for (size_t i = 0; i < std::size(kOptionBoxes); ++i) {
        const int indent = i % 2 == 0 ? 0 : px(22);
        const bool alone = wide || stacked;
        const int x = inner - px(3) + (alone ? 0 : static_cast<int>(i / 2) * (half + px(12)));
        const int top = at + static_cast<int>(alone ? i : i % 2) * px(26);
        place(kOptionBoxes[i].id, {x + indent, top, alone ? innerRight : x + half, top + px(26)});
    }
    at += lines * px(26);
    card_.bottom = wide ? at + px(10) : card_.top + setup;
    place(IDC_FIND_ADD, {cardLeft, card_.bottom + gap, end, card_.bottom + gap + px(36)});
}

void AddView::paint(HDC dc) const {
    RECT client{};
    GetClientRect(window(), &client);
    fill(dc, {0, 0, side_, client.bottom}, theme()[Color::Panel]);
    for (const RECT& box : boxes_) {
        roundBox(dc, box, px(6), theme()[Color::Bg], theme()[Color::Line]);
    }
    roundBox(dc, box_, px(6), theme()[Color::Bg], theme()[Color::Line]);
    const RECT head{box_.left + 1, box_.top + 1, box_.right - 1, box_.top + px(27)};
    RECT round = head;
    round.bottom += px(8);
    roundBox(dc, round, px(5), theme()[Color::Panel], theme()[Color::Panel]);
    fill(dc, {head.left, head.bottom, head.right, round.bottom}, theme()[Color::Bg]);
    fill(dc, {head.left, head.bottom, head.right, head.bottom + 1}, theme()[Color::Line]);
    cardBox(dc, card_, dpi());
}

void AddView::refreshTips() {
    tips_.refresh();
    for (Table* const table : {&places_, &folderTable_, &table_}) {
        table->refreshTips();
    }
    refresh();
}

void AddView::setListWidth(int width) {
    if (width != listWidth_) {
        listWidth_ = width;
        if (IsWindowVisible(window())) {
            layout();
        }
    }
}

HWND AddView::start() const { return item(IDC_FIND_FILTER); }

bool AddView::key(const MSG& message) {
    if (message.message != WM_KEYDOWN) {
        return false;
    }
    const HWND filter = item(IDC_FIND_FILTER);
    const bool inFilter = message.hwnd == filter;
    if (message.wParam == 'F' && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) {
        SetFocus(filter);
        SendMessageW(filter, EM_SETSEL, 0, -1);
        return true;
    }
    if (inFilter && message.wParam == VK_ESCAPE) {
        SetWindowTextW(filter, L"");
        return true;
    }
    if (inFilter && (message.wParam == VK_DOWN || message.wParam == VK_RETURN)) {
        SetFocus(table_.window());
        return true;
    }
    if (message.hwnd == table_.window() && message.wParam == VK_RETURN) {
        addGames();
        return true;
    }
    return false;
}

void AddView::message(UINT message, WPARAM, LPARAM) {
    if (message == kFound) {
        takeFound();
    } else if (message == kIconsReady) {
        refresh();
    }
}

void AddView::shown() {
    const std::vector<GameProfile> saved = actions_.saved();
    const bool same = std::ranges::equal(saved, saved_, [](const GameProfile& a, const GameProfile& b) {
        return sameGame(a.exePath, b.exePath);
    });
    if (!started_) {
        started_ = true;
        folders_ = actions_.folders();
    }
    if (!same) {
        saved_ = saved;
        list_.setSaved(withRealPaths(saved));
    }
    list_.setRunning(running_, runningGames_);
    if (list_.checked() == 0) {
        setup_ = usualSetup(saved);
        monitors_ = {};
        refreshSetup();
    }
    refreshMonitors();
    lookEverywhere();
    refresh();
    layout();
}


void AddView::lookEverywhere() {
    for (const wchar_t* const place : {kSteamPlace, kGogPlace, kDrives}) {
        look(place);
    }
    for (const std::wstring& folder : folders_.folders()) {
        look(folder);
    }
}

void AddView::setRunning(const std::vector<FoundGame>& apps,
                         const std::set<std::wstring, PathLess>& games) {
    runningGames_ = games;
    running_.clear();
    for (const FoundGame& app : apps) {
        const auto [known, isNew] = facts_.try_emplace(app.exePath, app);
        if (isNew) {
            addFacts(known->second, steam_);
        }
        running_.push_back(known->second);
    }
    if (started_) {
        list_.setRunning(running_, runningGames_);
        refreshMonitors();
        refresh();
    }
}

void AddView::refreshMonitors() {
    MonitorOptions options = monitorOptions(actions_.connected(), setup_.monitor);
    if (options.selected == monitors_.selected &&
        std::ranges::equal(options.options, monitors_.options, {}, &MonitorOption::label,
                           &MonitorOption::label)) {
        return;
    }
    monitors_ = std::move(options);
    const HWND combo = item(IDC_FIND_SCREEN);
    ComboBox_ResetContent(combo);
    for (const MonitorOption& option : monitors_.options) {
        // The short name, unless it is that of two.
        const bool twin = std::ranges::count(monitors_.options, option.name, &MonitorOption::name) > 1;
        const std::wstring& text = option.name.empty() || twin ? option.label : option.name;
        ComboBox_AddString(combo, option.id ? text.c_str() : L"don't move them");
    }
    ComboBox_SetCurSel(combo, static_cast<int>(monitors_.selected));
}

void AddView::refreshSetup() {
    const GameOptions& options = setup_.options;
    for (const OptionBox& box : kOptionBoxes) {
        const bool usable = (!box.needsScreen || setup_.monitor) &&
                            (box.parent == nullptr || options.*box.parent);
        CheckDlgButton(window(), box.id, usable && options.*box.option ? BST_CHECKED : BST_UNCHECKED);
        EnableWindow(item(box.id), usable);
    }
}

void AddView::refreshPlaces() {
    std::vector<TableRow> rows;
    int chosen = -1;
    for (const auto& [place, name] : kPlaces) {
        chosen = place == place_ ? static_cast<int>(rows.size()) : chosen;
        rows.push_back({.key = name, .name = name, .second = std::to_wstring(list_.countIn(place))});
    }
    places_.set(std::move(rows));
    if (places_.selected() != chosen) {
        places_.select(chosen);
    }
    rows.clear();
    chosen = -1;
    for (const std::wstring& folder : folders_.folders()) {
        chosen = folder == place_ ? static_cast<int>(rows.size()) : chosen;
        rows.push_back({.key = folder,
                        .name = folder,
                        .second = std::to_wstring(list_.countIn(folder)),
                        .canRemove = true,
                        .tip = folder});
    }
    folderTable_.set(std::move(rows));
    if (folderTable_.selected() != chosen) {
        folderTable_.select(chosen);
    }
}

std::optional<size_t> AddView::selectedRow() const {
    const int row = table_.selected();
    return row >= 0 && static_cast<size_t>(row) < shown_.size() &&
                   shown_[static_cast<size_t>(row)] != kHeading
               ? std::optional(shown_[static_cast<size_t>(row)])
               : std::nullopt;
}

void AddView::refresh() {
    refreshPlaces();
    shown_ = list_.shown(filter_, place_);
    const auto running = std::ranges::count_if(
        shown_, [&](size_t index) { return list_.rows()[index].runs; });
    if (running > 0) {
        if (static_cast<size_t>(running) < shown_.size()) {
            shown_.insert(shown_.begin() + running, kHeading);
        }
        shown_.insert(shown_.begin(), kHeading);
    }
    std::vector<TableRow> rows;
    for (const size_t index : shown_) {
        if (index == kHeading) {
            const bool first = rows.empty();
            const wchar_t* const name = first                     ? L"running"
                                        : place_ == kRunningPlace ? L"other apps"
                                                                  : L"not running";
            rows.push_back({.key = name, .name = name, .isHeading = true, .isLit = first});
            continue;
        }
        const FoundRow& row = list_.rows()[index];
        const std::wstring note = shortNote(row.game);
        rows.push_back({.key = row.game.exePath,
                        .name = row.game.name,
                        .second = row.from,
                        .third = note,
                        .icon = icons_->get(row.game.exePath, px(20)),
                        .checked = row.checked,
                        .tip = row.game.name + L"\n" + row.game.exePath});
    }
    table_.set(std::move(rows));
    const Picked picked = list_.pickedOf(filter_, place_);
    CheckDlgButton(window(), IDC_FIND_ALL,
                   picked == Picked::All    ? BST_CHECKED
                   : picked == Picked::Some ? BST_INDETERMINATE
                                            : BST_UNCHECKED);
    EnableWindow(item(IDC_FIND_ALL), !shown_.empty());

    setText(item(IDC_FIND_STATUS),
            foundStatus(list_, lookingIn_.empty() ? L"" : lookingIn_.front(), missing_.size()));
    tips_.set(item(IDC_FIND_STATUS), joined(missing_, L"\n"));
    const std::optional<size_t> selected = selectedRow();
    setText(item(IDC_FIND_PATH), selected ? list_.rows()[*selected].game.exePath : L"");
    ShowWindow(item(IDC_FIND_OTHER_FILE), selected ? SW_SHOWNA : SW_HIDE);
    const size_t checked = list_.checked();
    setText(item(IDC_FIND_ADD), checked == 0   ? std::wstring(L"&Add Games")
                                : checked == 1 ? std::wstring(L"&Add 1 Game")
                                               : std::format(L"&Add {} Games", checked));
    EnableWindow(item(IDC_FIND_ADD), checked != 0);
}

void AddView::look(const std::wstring& place) {
    if (std::ranges::find(lookingIn_, place) != lookingIn_.end()) {
        return;
    }
    lookingIn_.push_back(place);
    std::thread([inbox = inbox_, stop = stop_.get_token(), place] {
        Found found;
        try {
            found = lookIn(place, stop);
        } catch (...) {
            log::error("find", [] { return L"failed: " + log::currentException(); });
        }
        found.in = place;
        const std::scoped_lock lock(inbox->mutex);
        if (inbox->window != nullptr) {
            inbox->found.push_back(std::move(found));
            PostMessageW(inbox->window, kFound, 0, 0);
        }
    }).detach();
}

void AddView::takeFound() {
    std::vector<Found> all;
    {
        const std::scoped_lock lock(inbox_->mutex);
        all = std::exchange(inbox_->found, {});
    }
    bool newFolders = false;
    for (Found& found : all) {
        std::erase(lookingIn_, found.in);
        const bool isWanted = found.in == kSteamPlace || found.in == kGogPlace || found.in == kDrives ||
                              folders_.contains(found.in);
        if (!isWanted) {
            continue;
        }
        for (const Source& source : found.sources) {
            list_.add(source.games, source.from, source.rank);
            log::info("find", [&] {
                return std::format(L"{}: {} games", source.from, source.games.size());
            });
        }
        if (found.in == kDrives) {
            for (const std::wstring& folder : folders_.addUsual(found.folders)) {
                look(folder);
                newFolders = true;
            }
        }
        if (found.in == kSteamPlace) {
            missing_ = std::move(found.missing);
        }
    }
    refresh();
    if (newFolders) {
        actions_.rememberFolders(folders_);
        layout();
    }
}

void AddView::toggle(size_t row) {
    if (row < shown_.size() && shown_[row] != kHeading) {
        list_.check(shown_[row], !list_.rows()[shown_[row]].checked);
        refresh();
    }
}

void AddView::addGames() {
    if (list_.checked() != 0 && actions_.add(list_.chosen(setup_))) {
        place_.clear();
        SetWindowTextW(item(IDC_FIND_FILTER), L"");
    }
}

void AddView::pickFile() {
    const std::vector<std::wstring> chosen = chooseFile(root(), FileKind::Program, L"");
    if (chosen.empty()) {
        return;
    }
    FoundGame game;
    game.exePath = realExe(chosen.front());
    game.name = gameName(game.exePath);
    game.engine = detectEngine(game.exePath);
    addFacts(game, steam_);
    list_.add({game}, kPickedPlace, kPickedByHand);
    const auto& rows = list_.rows();
    const auto row = std::ranges::find_if(
        rows, [&](const FoundRow& candidate) { return sameGame(candidate.game.exePath, game.exePath); });
    if (row == rows.end()) {
        showCard(root(), messageCard(L"nothing has changed", L"That game is in your list already."));
        return;
    }
    const std::wstring exe = row->game.exePath;
    list_.check(static_cast<size_t>(row - rows.begin()), true);
    place_.clear();
    SetWindowTextW(item(IDC_FIND_FILTER), L"");
    refresh();
    selectGame(exe);
}

void AddView::selectGame(const std::wstring& exe) {
    const auto shown = std::ranges::find_if(
        shown_, [&](size_t index) {
            return index != kHeading && list_.rows()[index].game.exePath == exe;
        });
    table_.select(shown == shown_.end() ? -1 : static_cast<int>(shown - shown_.begin()));
    refresh();
}

void AddView::chooseOtherFile() {
    const std::optional<size_t> selected = selectedRow();
    if (!selected) {
        return;
    }
    const std::wstring exe = list_.rows()[*selected].game.exePath;
    const std::vector<std::wstring> chosen =
        chooseFile(root(), FileKind::Program, std::filesystem::path(exe).parent_path().native());
    if (chosen.empty()) {
        return;
    }
    FoundGame other;
    other.exePath = realExe(chosen.front());
    other.engine = detectEngine(other.exePath);
    addFacts(other, steam_);
    const auto& rows = list_.rows();
    const auto row = std::ranges::find_if(
        rows, [&](const FoundRow& candidate) { return candidate.game.exePath == exe; });
    if (row == rows.end()) {
        refresh();
        showCard(root(), messageCard(L"nothing has changed", L"That app does not run any more."));
        return;
    }
    if (list_.setExe(static_cast<size_t>(row - rows.begin()), other)) {
        refresh();
        selectGame(other.exePath);
    } else {
        showCard(root(), messageCard(L"nothing has changed",
                                     L"That file is among the games already, or in your list."));
    }
}

void AddView::addFolders() {
    const std::vector<std::wstring> chosen =
        chooseFile(root(), FileKind::Folders, folders_.folders().empty() ? L"" : folders_.folders().back());
    for (const std::wstring& folder : folders_.add(chosen)) {
        look(folder);
    }
    if (!chosen.empty()) {
        actions_.rememberFolders(folders_);
        refresh();
        layout();
    }
}

void AddView::removeFolder(size_t index) {
    if (index >= folders_.folders().size()) {
        return;
    }
    const std::wstring folder = folders_.folders()[index];
    list_.removeFrom(folder);
    folders_.remove(index);
    if (place_ == folder) {
        place_.clear();
    }
    actions_.rememberFolders(folders_);
    refresh();
    layout();
}

void AddView::command(int id, int code) {
    if (id == IDC_FIND_FILTER) {
        if (code == EN_CHANGE && textOf(item(id)) != filter_) {
            filter_ = textOf(item(id));
            refresh();
        }
        return;
    }
    if (id == IDC_FIND_PLACES || id == IDC_FIND_FOLDERS) {
        if (code == LBN_SELCHANGE) {
            const int row = id == IDC_FIND_PLACES ? places_.selected() : folderTable_.selected();
            if (row >= 0) {
                place_ = id == IDC_FIND_PLACES ? kPlaces[row].first
                                               : folders_.folders()[static_cast<size_t>(row)];
                refresh();
            }
        }
        return;
    }
    if (id == IDC_FIND_LIST) {
        if (code == LBN_SELCHANGE) {
            refresh();
        }
        return;
    }
    if (id == IDC_FIND_SCREEN) {
        const int selected = ComboBox_GetCurSel(item(id));
        if (code == CBN_SELCHANGE && selected >= 0 &&
            static_cast<size_t>(selected) < monitors_.options.size()) {
            monitors_.selected = static_cast<size_t>(selected);
            setup_.monitor = monitors_.options[monitors_.selected].id;
            refreshSetup();
        }
        return;
    }
    if (code != BN_CLICKED) {
        return;
    }
    for (const OptionBox& box : kOptionBoxes) {
        if (box.id == id) {
            setup_.options.*box.option = IsDlgButtonChecked(window(), id) == BST_CHECKED;
            refreshSetup();
            return;
        }
    }
    switch (id) {
        case IDC_FIND_ALL:
            list_.checkShown(filter_, place_, list_.pickedOf(filter_, place_) != Picked::All);
            refresh();
            break;
        case IDC_FIND_ADD_FOLDER:
            addFolders();
            break;
        case IDC_FIND_PICK_FILE:
            pickFile();
            break;
        case IDC_FIND_OTHER_FILE:
            chooseOtherFile();
            break;
        case IDC_FIND_ADD:
            addGames();
            break;
    }
}

}  // namespace gz
