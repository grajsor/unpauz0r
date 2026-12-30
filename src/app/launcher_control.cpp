#include "app/launcher_control.h"

#include "core/discovery.h"
#include "core/log.h"
#include "core/monitors.h"

#include <wtsapi32.h>

#include <algorithm>
#include <ctime>
#include <format>
#include <utility>

namespace gz {
namespace {

constexpr UINT_PTR kStartNoteTimer = 2;
constexpr UINT_PTR kSwitchTimer = 3;
constexpr UINT kSwitchPeriod = 100;
constexpr ULONGLONG kSwitchLimit = 15000;
constexpr UINT kStartNoteLimit = 30000;
constexpr UINT kNotStartedNote = 12000;
constexpr size_t kIconsAtOnce = 20;

}  // namespace

void LauncherControl::create(HWND window, Icons* icons) {
    window_ = window;
    icons_ = icons;
}

std::optional<LRESULT> LauncherControl::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case kPad:
            onPad(static_cast<PadEvent>(wParam), (lParam & kPadIsSteam) != 0,
                  (lParam & kPadIsRepeat) != 0);
            return 0;
        case WM_TIMER:
            if (wParam == kStartNoteTimer) {
                onStartIsLate();
                return 0;
            }
            if (wParam == kSwitchTimer) {
                lookAtSwitch();
                return 0;
            }
            break;
        case WM_WTSSESSION_CHANGE:
            if (wParam == WTS_SESSION_LOCK || wParam == WTS_SESSION_UNLOCK) {
                isLocked_ = wParam == WTS_SESSION_LOCK;
                if (isLocked_ && view_.isOpen()) {
                    close(nullptr);
                }
            }
            return 0;
        case WM_DEVICECHANGE:
            if (pads_) {
                pads_->devicesChanged();
            }
            break;
    }
    return std::nullopt;
}

void LauncherControl::apply() {
    const Settings settings = store_.settings();
    if (!settings.launcher) {
        if (view_.isOpen()) {
            close(before_);
        }
    }
    if (pads_) {
        pads_->setOpener(openerOf(settings.launcherButtons));
    } else {
        pads_.emplace(
            [window = window_](PadEvent event, bool isSteam, bool isRepeat) {
                PostMessageW(window, kPad, static_cast<WPARAM>(event),
                             (isSteam ? kPadIsSteam : 0) | (isRepeat ? kPadIsRepeat : 0));
            },
            openerOf(settings.launcherButtons));
    }
}

void LauncherControl::stop() {
    isStopped_ = true;
    pads_.reset();
    if (view_.isOpen()) {
        close(before_);
    }
    startNote_.close();
}

void LauncherControl::refresh() { show(); }

std::vector<BatterySign> LauncherControl::batteries() const {
    return pads_ ? batterySigns(pads_->batteries(), pads_->on()) : std::vector<BatterySign>();
}

void LauncherControl::themeChanged() {
    startNote_.refresh();
    view_.refresh();
}

void LauncherControl::awaitedIsHere() { endStartNote(); }

void LauncherControl::endStartNote() {
    KillTimer(window_, kStartNoteTimer);
    startNote_.close();
    startNoteGame_.clear();
}

void LauncherControl::scanned() {
    if (!view_.isOpen()) {
        return;
    }
    const Monitor* const monitor = findMonitor(actions_.scan()->monitors, monitor_);
    if (monitor == nullptr) {
        log::info("launcher", [] { return L"its screen is gone"; });
        close(before_);
        return;
    }
    screen_ = monitor->bounds;
    view_.move(screen_);
    list_.update(games());
    show();
}

void LauncherControl::notePlayed() {
    const ScanResult* const scan = actions_.scan();
    std::set<std::wstring, PathLess> running;
    for (const RunningGame& game : scan->games) {
        running.insert(game.exePath);
        const GameProfile* const saved = findGame(store_.games(), game.exePath);
        if (saved != nullptr && !played_.contains(game.exePath)) {
            GameProfile changed = *saved;
            changed.played = std::time(nullptr);
            store_.upsert(std::move(changed));  // Only for the order, so no message if that fails.
        }
    }
    played_ = std::move(running);
}

std::vector<LauncherGame> LauncherControl::games() const {
    const ScanResult* const scan = actions_.scan();
    std::vector<LauncherGame> games;
    for (const GameRow& row : mergeGames(scan != nullptr ? scan->games : std::vector<RunningGame>(),
                                         store_.games())) {
        const GameProfile* const saved = findGame(store_.games(), row.exePath);
        games.push_back({.exePath = row.exePath,
                         .name = row.name,
                         .running = row.running,
                         .played = saved != nullptr ? saved->played : 0,
                         .starting = actions_.isStarting(row.exePath),
                         .picture = actions_.pictureOf(row)});
    }
    sortForLauncher(games);
    return games;
}

void LauncherControl::onPad(PadEvent event, bool isSteam, bool isRepeat) {
    if (event == PadEvent::Devices) {
        actions_.batteriesChanged();
        if (view_.isOpen()) {
            show();
        }
        return;
    }
    padIsDown_ = event != PadEvent::Released;
    padIsSteam_ = isSteam;
    const ScanResult* const scan = actions_.scan();
    // Bakom låsskärmen ser ingen jävel vad som startas eller stängs.
    if (isStopped_ || scan == nullptr || isStarting_ || isLocked_) {
        return;
    }
    if (!view_.isOpen()) {
        if (event == PadEvent::Toggle && store_.settings().launcher) {
            open(isSteam);
        }
        return;
    }
    if (next_) {
        if (event == PadEvent::Released) {
            close(*next_);
        }
        return;
    }
    const LauncherList::Act act = list_.press(event, isRepeat);
    if (act == LauncherList::Act::Close) {
        next_ = before_;
    } else if (act == LauncherList::Act::Return) {
        const RunningGame* const game = findRunning(scan->games, list_.target().exePath);
        next_ = game != nullptr ? game->hwnd : before_;
    } else if (act == LauncherList::Act::CloseGame) {
        closeTarget();
    } else if (act == LauncherList::Act::Start) {
        // Medan launchern är främst, för då låter Windows spelet komma fram utan en massa jävla tjafs.
        if (startTarget()) {
            if (!padIsDown_) {
                close(nullptr);  // They have been let go of meanwhile.
                return;
            }
            next_ = nullptr;
        }
    }
    show(act == LauncherList::Act::Changed && !isRepeat);
}

void LauncherControl::open(bool holdsMouse) {
    const Monitor* const monitor = screenForLauncher(actions_.scan()->monitors, store_.games(),
                                                     store_.settings().launcherMonitor);
    if (monitor == nullptr || !pads_) {
        return;
    }
    screen_ = monitor->bounds;
    monitor_ = monitor->id;
    before_ = GetForegroundWindow();
    next_.reset();
    screenName_ = screenLabel(monitor->id);
    list_.setLook(store_.settings().launcherLook);
    list_.open(games());
    actions_.setCovered(true);  // Innan spelet hamnar bakom, annars blir det kaos.
    pads_->setOpen(true);
    show();
    view_.open(screen_, holdsMouse, [this] { close(nullptr); });
    if (!view_.isOpen()) {
        close(nullptr);  // Annars förblir spelen täckta, och då hör de inte ett skit.
        return;
    }
    // Those of the other looks too, so that they are there when Select is pressed.
    const int height = screen_.bottom - screen_.top;
    const std::vector<LauncherGame>& games = list_.games();
    for (size_t i = 0; icons_ && i < std::min(games.size(), kIconsAtOnce); ++i) {
        for (const LauncherLook look : {LauncherLook::List, LauncherLook::Strip, LauncherLook::Grid}) {
            for (const bool chosen : {false, true}) {
                icons_->find(games[i].exePath, LauncherView::iconSize(look, height, chosen),
                             games[i].picture);
            }
        }
    }
    log::info("launcher", [&] {
        return std::format(L"opened on \"{}\" with {} games, {}", screenLabel(monitor->id),
                           list_.games().size(),
                           GetForegroundWindow() == view_.window() ? L"in front" : L"not in front");
    });
}

void LauncherControl::close(HWND next) {
    next_.reset();
    view_.close(next);
    if (Settings settings = store_.settings(); settings.launcherLook != list_.look()) {
        settings.launcherLook = list_.look();
        store_.setSettings(settings);
    }
    actions_.setCovered(false);
    if (pads_) {
        pads_->setOpen(false);
    }
    log::info("launcher", [] { return L"closed"; });
}

void LauncherControl::show(bool glides) {
    if (screen_.bottom == screen_.top) {
        return;
    }
    const SIZE screen{screen_.right - screen_.left, screen_.bottom - screen_.top};
    const LauncherLook look = list_.look();
    const size_t columns = LauncherView::columnsIn(screen);
    list_.setColumns(columns);
    const std::vector<LauncherGame>& games = list_.games();
    const size_t shown = LauncherView::shownIn(look, screen);
    const size_t first = list_.first(shown);
    // A page before and after it, for what comes into sight.
    const auto icon = [&](size_t game, bool chosen) {
        const bool isNear = game + shown >= first && game <= first + 2 * shown;
        return icons_ && isNear ? icons_->find(games[game].exePath,
                                               LauncherView::iconSize(look, screen.cy, chosen),
                                               games[game].picture)
                                : nullptr;
    };
    LauncherPicture picture{.look = look, .columns = columns, .first = first};
    for (size_t i = 0; i < games.size(); ++i) {
        picture.rows.push_back({.name = games[i].name,
                                .note = games[i].running ? L"back to the game" : L"",
                                .icon = icon(i, false),
                                .large = icon(i, true)});
    }
    if (!games.empty()) {
        picture.chosen = list_.chosen();
        picture.place = std::format(L"{} of {}", list_.chosen() + 1, games.size());
        if (look != LauncherLook::List) {
            picture.place += L" · on " + screenName_;
        }
        const LauncherGame& game = games[list_.chosen()];
        picture.doing = game.running ? L"back to the game" : L"start";
        std::optional<SteamMatch> steam;
        bool isGone = false;
        const ScanResult* const scan = actions_.scan();
        if (const auto known = scan->facts.find(game.exePath); known != scan->facts.end()) {
            steam = known->second.steam.match;
            isGone = known->second.isGone && !game.running;
        }
        picture.hint = isGone ? L"its file is gone · see its page in unpauz0r"
                              : controllerHint(game, steam, padIsSteam_, pads_ && pads_->hasXbox());
    }
    picture.batteries = batteries();
    picture.leaving = L"close";
    picture.message = list_.message();
    picture.question = list_.question();
    if (picture.question) {
        picture.doing = list_.isClosing() ? L"" : L"choose";
        picture.leaving = list_.isClosing() ? L"don't start" : L"back";
    }
    view_.set(std::move(picture), glides);
}

bool LauncherControl::startTarget() {
    const LauncherGame game = list_.target();
    isStarting_ = true;  // Windows can send messages meanwhile, such as the next press.
    const DWORD error = actions_.start(game.exePath);
    isStarting_ = false;
    if (error != 0) {
        list_.fail(startErrorCard(game.name, error).heading);
        return false;
    }
    startNoteGame_ = game.exePath;
    startNoteName_ = game.name;
    startIsLate_ = false;
    startNote_.show(L"Starting " + game.name, L"This can take a moment.", screen_, {}, false);
    SetTimer(window_, kStartNoteTimer, kStartNoteLimit, nullptr);
    actions_.gameStarted();
    return true;
}

void LauncherControl::onStartIsLate() {
    if (std::exchange(startIsLate_, true)) {
        endStartNote();
        return;
    }
    log::warning("launcher",
                 [&] { return std::format(L"\"{}\" has not shown up so far", startNoteGame_); });
    startNote_.show(startNoteName_ + L" has not started yet",
                    std::format(L"It may still come. To try again, open the launcher: {}.",
                                openerText(store_.settings().launcherButtons)),
                    screen_, {}, false);
    SetTimer(window_, kStartNoteTimer, kNotStartedNote, nullptr);
}

// Asks it to close, as its × does. Never by force: att förlora ett osparat spel är för jävligt.
void LauncherControl::closeTarget() {
    const LauncherGame& target = list_.target();
    const RunningGame* const game = findRunning(actions_.scan()->games, target.exePath);
    const std::optional<ProcessId> process =
        game != nullptr ? processId(game->pid) : std::nullopt;
    DWORD error = 0;
    if (game != nullptr && IsWindow(game->hwnd)) {
        // Utan processen kan ingen jävel säga när det är slut.
        error = !process                                        ? ERROR_ACCESS_DENIED
                : PostMessageW(game->hwnd, WM_CLOSE, 0, 0) != 0 ? 0
                                                                : GetLastError();
    }
    switchFrom_ = process.value_or(ProcessId{});
    switchSince_ = GetTickCount64();
    log::write(error == 0 ? log::Level::Info : log::Level::Warning, "launcher", [&] {
        return std::format(L"close \"{}\": {}", target.exePath,
                           error == 0 ? L"asked for" : log::errorText(error));
    });
    if (error != 0) {
        list_.fail(L"Windows does not let unpauz0r close " + target.name);
        return;
    }
    SetTimer(window_, kSwitchTimer, kSwitchPeriod, nullptr);
}

// Also after the launcher has closed, such as because the game asks something before it ends.
void LauncherControl::lookAtSwitch() {
    if (isStopped_ || !list_.isWatching()) {
        KillTimer(window_, kSwitchTimer);
        return;
    }
    bool isStarted = false;
    if (!isRunning(switchFrom_)) {
        KillTimer(window_, kSwitchTimer);
        log::info("launcher", [] { return L"the game has closed"; });
        list_.update(games());
        isStarted = list_.gameClosed() == LauncherList::Act::Start && startTarget();
        actions_.gameClosed();
    } else if (list_.isClosing() && GetTickCount64() - switchSince_ >= kSwitchLimit) {
        log::info("launcher", [] { return L"the game has not closed, so no other one starts"; });
        list_.gameStays();
    } else {
        return;
    }
    if (!view_.isOpen()) {
        if (const auto missed = list_.missed(); missed && !isStarted) {
            startNote_.show(missed->heading, missed->text, screen_, {}, false);
            startNoteGame_.clear();
            startIsLate_ = true;  // Inget att vänta på, så timern stänger bara skiten.
            SetTimer(window_, kStartNoteTimer, kNotStartedNote, nullptr);
        }
        return;
    }
    show();
    if (isStarted && padIsDown_) {
        next_ = nullptr;
    } else if (isStarted) {
        close(nullptr);
    }
}

}  // namespace gz
