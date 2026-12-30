#include "app/mass_move.h"

#include "app/view_model.h"
#include "core/game_path.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace gz {
namespace {

bool sameModel(const MonitorId& a, const MonitorId& b) {
    return a.maker == b.maker && a.product == b.product;
}

const Monitor* screenOf(const GameProfile& game, const std::vector<Monitor>& connected) {
    return game.monitor ? findMonitor(connected, *game.monitor) : nullptr;
}

// What a move can change of a game.
bool sameSetup(const GameProfile& a, const GameProfile& b) {
    return sameMonitor(a.monitor, b.monitor) && a.options.borderless == b.options.borderless &&
           a.options.sound == b.options.sound && a.output == b.output;
}

void copySetup(const GameProfile& from, GameProfile& to) {
    to.monitor = from.monitor;
    to.options.borderless = from.options.borderless;
    to.options.sound = from.options.sound;
    to.output = from.output;
}

bool belongsTo(const GameProfile& game, const MoveSource& source,
               const std::vector<Monitor>& connected) {
    const Monitor* const screen = screenOf(game, connected);
    switch (source.kind) {
        case MoveSource::Kind::Screen:
            return screen != nullptr && screen == findMonitor(connected, *source.id);
        case MoveSource::Kind::Gone:
            return game.monitor && screen == nullptr && sameModel(*game.monitor, *source.id);
        case MoveSource::Kind::NoScreen:
            return !game.monitor;
        case MoveSource::Kind::All:
            break;
    }
    return true;
}

}  // namespace

bool changesScreen(const GameChange& change) {
    return !sameMonitor(change.before.monitor, change.after.monitor);
}

std::vector<MoveSource> moveSources(const std::vector<GameProfile>& games,
                                    const std::vector<Monitor>& connected) {
    std::vector<MoveSource> sources;
    const std::vector<MonitorOption> options = monitorOptions(&connected, std::nullopt).options;
    for (const MonitorOption& option : options) {
        if (option.id) {
            // Tvillingar heter likadant, de jävlarna, så då behövs hela ramsan.
            const bool twin = std::ranges::count(options, option.name, &MonitorOption::name) > 1;
            sources.push_back({MoveSource::Kind::Screen, option.id, twin ? option.label : option.name,
                               0, option.bounds});
        }
    }
    for (const GameProfile& game : games) {
        if (!game.monitor || screenOf(game, connected) != nullptr) {
            continue;
        }
        const bool known = std::ranges::any_of(sources, [&](const MoveSource& source) {
            return source.kind == MoveSource::Kind::Gone && sameModel(*source.id, *game.monitor);
        });
        if (!known) {
            sources.push_back({MoveSource::Kind::Gone, game.monitor, screenLabel(*game.monitor)});
        }
    }
    if (std::ranges::any_of(games, [](const GameProfile& game) { return !game.monitor; })) {
        sources.push_back({.kind = MoveSource::Kind::NoScreen, .label = L"no screen"});
    }
    sources.push_back({.kind = MoveSource::Kind::All, .label = L"all games"});
    for (MoveSource& source : sources) {
        source.games = gamesOf(source, games, connected).size();
    }
    return sources;
}

bool sameSource(const MoveSource& a, const MoveSource& b) {
    if (a.kind != b.kind || a.id.has_value() != b.id.has_value()) {
        return false;
    }
    if (!a.id) {
        return true;
    }
    return a.kind == MoveSource::Kind::Gone
               ? sameModel(*a.id, *b.id)
               : findMonitor({{*a.id, nullptr, {}, false}}, *b.id) != nullptr;
}

FillChoice usualFill(const MoveSource& source) {
    return source.kind == MoveSource::Kind::NoScreen ? FillChoice::On : FillChoice::Keep;
}

std::vector<GameProfile> gamesOf(const MoveSource& source, const std::vector<GameProfile>& games,
                                 const std::vector<Monitor>& connected) {
    std::vector<GameProfile> found;
    std::ranges::copy_if(games, std::back_inserter(found), [&](const GameProfile& game) {
        return belongsTo(game, source, connected);
    });
    return found;
}

std::vector<GameChange> plannedChanges(const Move& move, const std::vector<GameProfile>& games,
                                       const std::vector<Monitor>& connected) {
    const Monitor* const target = move.target ? findMonitor(connected, *move.target) : nullptr;
    if (target == nullptr ||
        (move.sound.kind == SoundChoice::Kind::Fixed && !move.sound.output)) {
        return {};
    }
    std::vector<GameChange> changes;
    for (const GameProfile& game : gamesOf(move.source, games, connected)) {
        GameProfile after = game;
        // Står det redan på rätt skärm så rör vi för fan inte det som är sparat.
        if (screenOf(game, connected) != target) {
            after.monitor = target->id;
        }
        if (move.fill != FillChoice::Keep) {
            after.options.borderless = move.fill == FillChoice::On;
        }
        switch (move.sound.kind) {
            case SoundChoice::Kind::Keep:
                break;
            case SoundChoice::Kind::Screen:
                setSound(after, SoundFrom::Screen);
                break;
            case SoundChoice::Kind::WindowsDefault:
                setSound(after, SoundFrom::WindowsDefault);
                break;
            case SoundChoice::Kind::Fixed:
                setSound(after, SoundFrom::Fixed, move.sound.output);
                break;
        }
        if (!sameSetup(game, after)) {
            changes.push_back({game, std::move(after)});
        }
    }
    return changes;
}

std::vector<GameChange> swapChanges(const MonitorId& a, const MonitorId& b,
                                    const std::vector<GameProfile>& games,
                                    const std::vector<Monitor>& connected) {
    const Monitor* const first = findMonitor(connected, a);
    const Monitor* const second = findMonitor(connected, b);
    if (first == nullptr || second == nullptr || first == second) {
        return {};
    }
    std::vector<GameChange> changes;
    for (const GameProfile& game : games) {
        const Monitor* const screen = screenOf(game, connected);
        if (screen == nullptr || (screen != first && screen != second)) {
            continue;
        }
        GameProfile after = game;
        after.monitor = screen == first ? second->id : first->id;
        changes.push_back({game, std::move(after)});
    }
    return changes;
}

std::vector<GameChange> undoChanges(const std::vector<GameChange>& done,
                                    const std::vector<GameProfile>& now) {
    std::vector<GameChange> changes;
    for (const GameChange& change : done) {
        const GameProfile* const game = findGame(now, change.after.exePath);
        if (game == nullptr || !sameSetup(*game, change.after)) {
            continue;
        }
        GameProfile after = *game;
        copySetup(change.before, after);
        changes.push_back({*game, std::move(after)});
    }
    return changes;
}

}  // namespace gz
