#include "app/launcher.h"

#include "core/game_path.h"
#include "core/pad.h"

#include <windows.h>

#include <algorithm>
#include <utility>

namespace gz {

const wchar_t* openerText(LauncherButtons buttons) {
    switch (buttons) {
        case LauncherButtons::Start:
            return L"hold Start";
        case LauncherButtons::StartAndSelect:
            return L"hold Start + Select";
        case LauncherButtons::Select:
            break;
    }
    return L"hold Select";
}

unsigned openerOf(LauncherButtons buttons) {
    switch (buttons) {
        case LauncherButtons::Start:
            return kPadStart;
        case LauncherButtons::StartAndSelect:
            return kPadStart | kPadSelect;
        case LauncherButtons::Select:
            break;
    }
    return kPadSelect;
}

void sortForLauncher(std::vector<LauncherGame>& games) {
    std::ranges::stable_sort(games, [](const LauncherGame& a, const LauncherGame& b) {
        if (a.running != b.running) {
            return a.running;
        }
        if (a.played != b.played) {
            return a.played > b.played;
        }
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE | SORT_DIGITSASNUMBERS,
                               a.name.c_str(), -1, b.name.c_str(), -1, nullptr, nullptr,
                               0) == CSTR_LESS_THAN;
    });
}

const Monitor* screenForLauncher(const std::vector<Monitor>& monitors,
                                 const std::vector<GameProfile>& games,
                                 const std::optional<MonitorId>& chosen) {
    if (const Monitor* const wanted = chosen ? findMonitor(monitors, *chosen) : nullptr) {
        return wanted;
    }
    const Monitor* best = nullptr;
    std::ptrdiff_t most = 0;
    for (const Monitor& monitor : monitors) {
        const auto count = std::ranges::count_if(games, [&](const GameProfile& game) {
            return game.monitor && findMonitor(monitors, *game.monitor) == &monitor;
        });
        if (count > most || (most == 0 && (best == nullptr || monitor.primary))) {
            best = &monitor;
            most = count;
        }
    }
    return best;
}

void LauncherList::open(std::vector<LauncherGame> games) {
    games_ = std::move(games);
    step_ = Step::None;
    chosen_ = 0;
    first_ = 0;
    message_.clear();
}

void LauncherList::update(std::vector<LauncherGame> games) {
    const std::wstring chosen = games_.empty() ? std::wstring() : games_[chosen_].exePath;
    games_ = std::move(games);
    const auto at = std::ranges::find_if(
        games_, [&](const LauncherGame& game) { return sameGame(game.exePath, chosen); });
    if (at != games_.end()) {
        chosen_ = static_cast<size_t>(at - games_.begin());
    } else {
        chosen_ = std::min(chosen_, games_.empty() ? 0 : games_.size() - 1);
    }
    if (step_ == Step::Asks &&
        std::ranges::none_of(games_, [&](const LauncherGame& game) {
            return game.running && sameGame(game.exePath, open_.exePath);
        })) {
        step_ = Step::None;
    }
}

void LauncherList::setLook(LauncherLook look) {
    look_ = look;
    first_ = 0;
}

size_t LauncherList::next(PadEvent event) const {
    const size_t count = games_.size();
    const bool sideways = event == PadEvent::Left || event == PadEvent::Right;
    const bool onward = event == PadEvent::Right || event == PadEvent::Down;
    if (look_ == LauncherLook::Grid && !sideways) {
        const size_t rows = (count + columns_ - 1) / columns_;
        const size_t row = (chosen_ / columns_ + (onward ? 1 : rows - 1)) % rows;
        return rows == 1 ? chosen_ : std::min(row * columns_ + chosen_ % columns_, count - 1);
    }
    if (look_ != LauncherLook::Grid && sideways != (look_ == LauncherLook::Strip)) {
        return chosen_;
    }
    return (chosen_ + (onward ? 1 : count - 1)) % count;
}

LauncherList::Act LauncherList::press(PadEvent event, bool isRepeat) {
    if (event == PadEvent::Toggle || (event == PadEvent::B && step_ == Step::None)) {
        step_ = Step::None;
        return Act::Close;
    }
    if (event == PadEvent::Select) {
        setLook(look_ == LauncherLook::List    ? LauncherLook::Strip
                : look_ == LauncherLook::Strip ? LauncherLook::Grid
                                               : LauncherLook::List);
        return Act::Look;
    }
    if (step_ != Step::None) {
        return answer(event);
    }
    if (games_.empty()) {
        return Act::None;
    }
    if (event == PadEvent::Up || event == PadEvent::Down || event == PadEvent::Left ||
        event == PadEvent::Right) {
        const size_t wanted = next(event);
        const bool onward = event == PadEvent::Right || event == PadEvent::Down;
        if (isRepeat && (onward ? wanted <= chosen_ : wanted >= chosen_)) {
            return Act::None;  // Den skulle snurra varv på varv på varv, för helvete.
        }
        if (wanted == chosen_ && message_.empty()) {
            return Act::None;
        }
        chosen_ = wanted;
        message_.clear();
        return Act::Changed;
    }
    if (event == PadEvent::A) {
        if (games_[chosen_].running) {
            target_ = games_[chosen_];
            return Act::Return;
        }
        return wants(chosen_);
    }
    return Act::None;
}

size_t LauncherList::first(size_t shown) {
    const size_t line = look_ == LauncherLook::Grid ? columns_ : 1;
    const size_t lines = (games_.size() + line - 1) / line;
    const size_t room = std::max<size_t>(shown / line, 1);
    const size_t chosen = chosen_ / line;
    if (chosen >= first_ + room) {
        first_ = chosen + 1 - room;
    }
    first_ = std::min({first_, chosen, lines > room ? lines - room : 0});
    return first_ * line;
}

void LauncherList::fail(std::wstring message) {
    step_ = Step::None;
    message_ = std::move(message);
}

LauncherList::Act LauncherList::wants(size_t game) {
    // It has no window yet, so it could not be closed first. Nor is it to be started twice.
    const auto starting = std::ranges::find_if(
        games_, [](const LauncherGame& other) { return other.starting && !other.running; });
    if (starting != games_.end()) {
        fail(starting->name + L" is still starting");
        return Act::Changed;
    }
    const auto running = std::ranges::find(games_, true, &LauncherGame::running);
    if (running == games_.end()) {
        step_ = Step::None;
        target_ = games_[game];
        return Act::Start;
    }
    message_.clear();
    step_ = Step::Asks;
    open_ = *running;
    wanted_ = games_[game];
    button_ = 0;
    return Act::Changed;
}

LauncherList::Act LauncherList::answer(PadEvent event) {
    if (event == PadEvent::B) {
        step_ = Step::None;
        return Act::Changed;
    }
    if (step_ == Step::Closing) {
        return Act::None;
    }
    if (event == PadEvent::Left || event == PadEvent::Right) {
        const size_t button = event == PadEvent::Right ? 1 : 0;
        return std::exchange(button_, button) == button ? Act::None : Act::Changed;
    }
    if (event != PadEvent::A) {
        return Act::None;
    }
    if (button_ == 0) {
        step_ = Step::None;
        target_ = open_;
        return Act::Return;
    }
    if (step_ == Step::Stays) {
        step_ = Step::None;
        return Act::Changed;
    }
    step_ = Step::Closing;
    target_ = open_;
    return Act::CloseGame;
}

LauncherList::Act LauncherList::gameClosed() {
    if (!isWatching()) {
        return Act::None;
    }
    for (LauncherGame& game : games_) {
        game.running = game.running && !sameGame(game.exePath, open_.exePath);
    }
    if (step_ == Step::Stays) {
        step_ = Step::None;
        return Act::Changed;
    }
    const auto wanted = std::ranges::find_if(games_, [&](const LauncherGame& game) {
        return sameGame(game.exePath, wanted_.exePath);
    });
    if (wanted == games_.end() || wanted->running) {
        step_ = Step::None;
        return Act::Changed;
    }
    return wants(static_cast<size_t>(wanted - games_.begin()));
}

void LauncherList::gameStays() {
    if (step_ == Step::Closing) {
        step_ = Step::Stays;
        button_ = 0;
    }
}

std::optional<LauncherQuestion> LauncherList::question() const {
    switch (step_) {
        case Step::Asks:
            return LauncherQuestion{L"Close " + open_.name + L" first?",
                                    wanted_.name + L" starts once " + open_.name +
                                        L" has closed. Have you saved?",
                                    {L"Keep Playing", L"Close and Start"},
                                    button_};
        case Step::Closing:
            return LauncherQuestion{L"Closing " + open_.name + L"…",
                                    wanted_.name + L" starts as soon as it has closed."};
        case Step::Stays:
            return LauncherQuestion{open_.name + L" is still open",
                                    L"It may be waiting for an answer from you. " + wanted_.name +
                                        L" was not started.",
                                    {L"Back to the Game", L"Stay Here"},
                                    button_};
        case Step::None:
            break;
    }
    return std::nullopt;
}

std::optional<LauncherQuestion> LauncherList::missed() const {
    if (step_ == Step::Asks || step_ == Step::Stays) {
        return LauncherQuestion{open_.name + L" is still open", wanted_.name + L" was not started."};
    }
    if (step_ == Step::None && !message_.empty()) {
        return LauncherQuestion{message_, L"Open the launcher to try again."};
    }
    return std::nullopt;
}

std::wstring controllerHint(const LauncherGame& game, std::optional<SteamMatch> steam,
                            bool usesSteamController, bool xboxIsOn) {
    // Steam gives the buttons of its controller only to games that it knows. Some others get them if
    // there is an Xbox controller too, and in the rest at least that one works.
    const bool isTold = usesSteamController && !xboxIsOn && !game.running && steam &&
                        *steam != SteamMatch::Found;
    return isTold ? L"not in Steam · turn on the Xbox controller too" : L"";
}

}  // namespace gz
