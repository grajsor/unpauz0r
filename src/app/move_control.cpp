#include "app/move_control.h"

#include "core/log.h"

#include <algorithm>
#include <format>
#include <initializer_list>
#include <utility>

namespace gz {
namespace {

std::wstring countOf(size_t games) {
    return std::to_wstring(games) + (games == 1 ? L" game" : L" games");
}

std::wstring titleCount(size_t games) {
    return std::to_wstring(games) + (games == 1 ? L" Game" : L" Games");
}

// Such as "3 use the Windows default". Empty for none.
std::wstring some(size_t count, const wchar_t* one, const wchar_t* many) {
    return count == 0 ? std::wstring() : std::to_wstring(count) + L" " + (count == 1 ? one : many);
}

std::wstring joined(std::initializer_list<std::wstring> parts) {
    std::wstring text;
    for (const std::wstring& part : parts) {
        if (!part.empty()) {
            text += (text.empty() ? L"" : L" · ") + part;
        }
    }
    return text;
}

std::wstring onAndOff(size_t on, size_t all) {
    if (all == 0) {
        return {};
    }
    if (on == 0 || on == all) {
        return on == 0 ? L"these have it off" : L"these have it on";
    }
    return std::format(L"{} of these {} it on, {} off", on, on == 1 ? L"has" : L"have", all - on);
}

// Whether it would, once it has been moved.
bool willFill(const GameProfile& game, FillChoice fill) {
    return fill == FillChoice::Keep ? game.options.borderless : fill == FillChoice::On;
}

bool willPlayOnScreen(const GameProfile& game, SoundChoice::Kind sound) {
    return sound == SoundChoice::Kind::Keep
               ? soundFrom(game.options, game.output) == SoundFrom::Screen
               : sound == SoundChoice::Kind::Screen;
}

}  // namespace

bool MovePage::Tile::operator==(const Tile& other) const {
    return name == other.name && detail == other.detail && chosen == other.chosen &&
           dashed == other.dashed && warn == other.warn &&
           bounds.has_value() == other.bounds.has_value() &&
           (!bounds || EqualRect(&*bounds, &*other.bounds));
}

const std::vector<Monitor>* MoveControl::screens() const {
    const std::vector<Monitor>* const all = host_.monitors();
    return all != nullptr && !all->empty() ? all : nullptr;
}

void MoveControl::setSource(const MoveSource& source) {
    source_ = source;
    if (!fillIsOwn_) {
        fill_ = usualFill(source);
    }
}

void MoveControl::settle(const std::vector<Monitor>& screens) {
    sources_ = moveSources(store_.games(), screens);
    if (target_ && findMonitor(screens, *target_) == nullptr) {
        target_.reset();
    }
    if (source_) {
        auto same = std::ranges::find_if(
            sources_, [&](const MoveSource& source) { return sameSource(source, *source_); });
        if (same == sources_.end() && source_->id) {
            // En skärm som dras ur eller sätts i igen är fortfarande samma jävla skärm.
            MoveSource other = *source_;
            other.kind = source_->kind == MoveSource::Kind::Screen ? MoveSource::Kind::Gone
                                                                   : MoveSource::Kind::Screen;
            same = std::ranges::find_if(
                sources_, [&](const MoveSource& source) { return sameSource(source, other); });
        }
        if (same != sources_.end()) {
            source_ = *same;
            return;
        }
    }
    const MoveSource* best = &sources_.back();  // All games.
    size_t most = 0;
    for (const MoveSource& source : sources_) {
        if (source.kind == MoveSource::Kind::Screen && source.games > most) {
            best = &source;
            most = source.games;
        }
    }
    setSource(*best);
}

Move MoveControl::chosen() const {
    return {.source = *source_, .target = target_, .fill = fill_, .sound = sound_};
}

std::wstring MoveControl::labelOf(const std::optional<MonitorId>& id) const {
    if (!id) {
        return L"no screen";
    }
    const auto source = std::ranges::find_if(sources_, [&](const MoveSource& candidate) {
        return candidate.kind == MoveSource::Kind::Screen &&
               sameSource(candidate, {.kind = MoveSource::Kind::Screen, .id = id});
    });
    return source != sources_.end() ? source->label : screenLabel(*id);
}

MovePage MoveControl::page() {
    MovePage page;
    page.button = L"Nothing to Move";
    page.swap = L"Swap Two Screens";
    page.title = L"these games move";
    page.fill = fill_;
    page.sound = sound_.kind;
    const std::vector<Monitor>* const screens = this->screens();
    if (screens == nullptr) {
        page.empty = L"looking for your screens…";
        return page;
    }
    settle(*screens);
    page.fill = fill_;
    const std::vector<GameProfile>& all = store_.games();
    const std::vector<GameProfile> games = gamesOf(*source_, all, *screens);
    const Monitor* const target = target_ ? findMonitor(*screens, *target_) : nullptr;

    for (const MoveSource& source : sources_) {
        const bool gone = source.kind == MoveSource::Kind::Gone;
        page.from.push_back({.name = source.label,
                             .detail = countOf(source.games) + (gone ? L" · not connected" : L""),
                             .chosen = sameSource(source, *source_),
                             .dashed = gone || source.kind == MoveSource::Kind::NoScreen,
                             .warn = gone,
                             .bounds = source.bounds});
    }
    for (const MonitorOption& option : monitorOptions(screens, std::nullopt).options) {
        if (option.id) {
            page.to.push_back({.name = labelOf(option.id),
                               .detail = option.size,
                               .chosen = target != nullptr &&
                                         findMonitor(*screens, *option.id) == target,
                               .bounds = option.bounds});
        }
    }

    const auto filling = static_cast<size_t>(std::ranges::count_if(
        games, [](const GameProfile& game) { return game.options.borderless; }));
    page.fillKeepNote = onAndOff(filling, games.size());
    const auto staying = static_cast<size_t>(std::ranges::count_if(
        games, [&](const GameProfile& game) { return !willFill(game, fill_); }));
    page.fillNote = some(staying, L"of these does not fill the screen · it stays where it opens",
                         L"of these do not fill the screen · they stay where they open");
    writeSound(page, games);

    const std::vector<GameChange> changes = plannedChanges(chosen(), all, *screens);
    writeRows(page, changes);
    if (!changes.empty()) {
        const bool moves = std::ranges::any_of(changes, changesScreen);
        page.canMove = true;
        page.title = moves ? L"these games move" : L"these games change";
        page.button = (moves ? L"Move " : L"Change ") + titleCount(changes.size()) +
                      (moves ? L" to " + labelOf(target_) : L"");
    } else if (games.empty()) {
        page.empty = source_->id ? L"no games are set to " + source_->label
                                 : L"there are no games in the list yet";
    } else if (target == nullptr) {
        page.empty = L"choose where the games go";
    } else if (sound_.kind == SoundChoice::Kind::Fixed && !sound_.output) {
        page.empty = L"pick an output";
    } else {
        page.empty = L"nothing would change";
    }

    if (source_->kind == MoveSource::Kind::Screen && target != nullptr &&
        findMonitor(*screens, *source_->id) != target) {
        const std::wstring here = source_->label;
        const std::wstring there = labelOf(target_);
        const size_t back =
            gamesOf({.kind = MoveSource::Kind::Screen, .id = target_}, all, *screens).size();
        page.swap = L"Swap " + here + L" and " + there;
        page.canSwap = !games.empty() || back != 0;
        const auto goes = [](size_t count) { return count == 1 ? L" goes to " : L" go to "; };
        if (!games.empty()) {
            page.swapNote = countOf(games.size()) + goes(games.size()) + there;
        }
        if (back != 0) {
            page.swapNote += (games.empty() ? countOf(back) : L", " + std::to_wstring(back)) +
                             goes(back) + here;
        }
        if (page.canSwap) {
            page.swapNote = L"swap: " + page.swapNote;
        }
    }
    // Har användaren redan ändrat allihop själv finns det inte ett skit att ångra.
    page.done = undoChanges(done_, all).empty() ? std::wstring() : doneText_;
    return page;
}

std::wstring MoveControl::silence() const {
    const std::vector<Monitor>* const screens = this->screens();
    const std::vector<SoundOutput>* const outputs = host_.outputs();
    const Monitor* const target =
        screens != nullptr && target_ ? findMonitor(*screens, *target_) : nullptr;
    if (target == nullptr || outputs == nullptr) {
        return {};
    }
    switch (findOutput(*outputs, *screens, target->id).match) {
        case OutputMatch::None:
            return soundNote(SoundState::NoOutput);
        case OutputMatch::Ambiguous:
            return soundNote(SoundState::Ambiguous);
        case OutputMatch::Found:
            break;
    }
    return {};
}

void MoveControl::writeSound(MovePage& page, const std::vector<GameProfile>& games) const {
    const std::vector<SoundOutput>* const outputs = host_.outputs();
    const std::wstring silence = this->silence();
    const auto from = [&](SoundFrom place) {
        return static_cast<size_t>(std::ranges::count_if(games, [&](const GameProfile& game) {
            return soundFrom(game.options, game.output) == place;
        }));
    };
    // De som inte fyller skärmen följer inte med ett skit, så de räknas till Windows.
    const auto silentThere = static_cast<size_t>(
        std::ranges::count_if(games, [&](const GameProfile& game) {
            return soundFrom(game.options, game.output) == SoundFrom::Screen &&
                   (!silence.empty() || !willFill(game, fill_));
        }));
    const size_t following = from(SoundFrom::Screen) - silentThere;
    page.soundKeepNote = joined(
        {following == 0 ? std::wstring()
                        : std::to_wstring(following) + (following == 1 ? L" follows to " : L" follow to ") +
                              (target_ ? labelOf(target_) : following == 1 ? L"its screen" : L"their screen"),
         some(from(SoundFrom::WindowsDefault) + silentThere, L"uses the Windows default", L"use the Windows default"),
         some(from(SoundFrom::Fixed), L"stays on its own output", L"stay on their own output")});

    page.canUseScreen = fill_ != FillChoice::Off;
    if (!page.canUseScreen) {
        page.soundScreenNote = L"needs fill the screen";
    } else if (!target_) {
        page.soundScreenNote = L"choose a screen first";
    } else {
        page.soundScreenWarns = !silence.empty();
        page.soundScreenNote = silence.empty() ? labelOf(target_) : silence;
    }
    const std::wstring usual = defaultOutputLabel(outputs);
    page.soundDefaultNote = usual.empty() ? usual : L"now " + usual;

    const auto waiting = static_cast<size_t>(
        std::ranges::count_if(games, [&](const GameProfile& game) {
            return willPlayOnScreen(game, sound_.kind) && !willFill(game, fill_);
        }));
    const bool anyThere = std::ranges::any_of(
        games, [&](const GameProfile& game) { return willPlayOnScreen(game, sound_.kind); });
    page.soundNote =
        anyThere && !silence.empty() ? silence + L" · they use the Windows default" :
        some(waiting, L"of these uses the Windows default until it fills the screen",
             L"of these use the Windows default until they fill the screen");
    page.outputs = outputOptions(outputs, store_.games(), sound_.output);
}

void MoveControl::writeRows(MovePage& page, const std::vector<GameChange>& changes) const {
    const bool canHear = silence().empty();
    for (const GameChange& change : changes) {
        const GameProfile& after = change.after;
        const bool moves = changesScreen(change);
        const bool fills = change.before.options.borderless != after.options.borderless;
        const SoundFrom from = soundFrom(after.options, after.output);
        const std::wstring place =
            from == SoundFrom::Fixed ? outputLabel(*after.output)
            : from == SoundFrom::Screen && after.options.borderless && canHear
                ? labelOf(after.monitor)
                : L"Windows default";
        page.rows.push_back(
            {after.exePath, after.name,
             joined({moves ? labelOf(change.before.monitor) + L" → " + labelOf(after.monitor)
                           : std::wstring(),
                     !fills                     ? std::wstring()
                     : after.options.borderless ? L"fill on"
                                                : L"fill off",
                     L"sound: " + place})});
    }
    std::ranges::sort(page.rows, [](const MovePage::Row& a, const MovePage::Row& b) {
        return lstrcmpiW(a.name.c_str(), b.name.c_str()) < 0;
    });
}

void MoveControl::chooseSource(size_t tile) {
    if (tile < sources_.size()) {
        setSource(sources_[tile]);
    }
}

void MoveControl::chooseTarget(size_t tile) {
    // The connected screens come first there too, in the same order.
    if (tile < sources_.size() && sources_[tile].kind == MoveSource::Kind::Screen) {
        target_ = sources_[tile].id;
    }
}

void MoveControl::chooseFill(FillChoice fill) {
    fill_ = fill;
    fillIsOwn_ = true;
}

void MoveControl::chooseSound(SoundChoice::Kind kind) { sound_.kind = kind; }

void MoveControl::chooseOutput(const OutputId& output) {
    sound_ = {SoundChoice::Kind::Fixed, output};
}

void stayOnPage(const std::vector<GameChange>& changes, std::set<std::wstring, PathLess>& quiet,
                std::set<std::wstring, PathLess>& askAbout) {
    for (const GameChange& change : changes) {
        // Annars hoppar fönstret iväg till ett spel mitt i alltihop, som en jävla studsboll.
        if (change.after.options.borderless) {
            quiet.insert(change.after.exePath);
            askAbout.erase(change.after.exePath);
        }
    }
}

bool MoveControl::save(const std::vector<GameChange>& changes, const std::wstring& what) {
    std::vector<GameProfile> games;
    for (const GameChange& change : changes) {
        games.push_back(change.after);
    }
    const bool done = store_.upsertAll(std::move(games));
    log::write(done ? log::Level::Info : log::Level::Error, "user", [&] {
        return std::format(L"{}, {}: {}", what, countOf(changes.size()), done ? L"saved" : L"failed");
    });
    if (!done) {
        host_.tell(L"not saved",
                   L"No game was changed.\n\n" + saveError(store_, changes.front().after.exePath));
    }
    return done;
}

void MoveControl::move() {
    const std::vector<Monitor>* const screens = this->screens();
    if (screens == nullptr) {
        return;
    }
    settle(*screens);
    const std::vector<GameChange> changes = plannedChanges(chosen(), store_.games(), *screens);
    if (changes.empty()) {
        return;
    }
    const bool moves = std::ranges::any_of(changes, changesScreen);
    const std::wstring there = labelOf(target_);
    if (!save(changes, L"move from " + source_->label + L" to " + there)) {
        return;
    }
    done_ = changes;
    doneText_ = countOf(changes.size()) + (moves ? L" moved to " + there : L" changed");
    fillIsOwn_ = false;
    fill_ = usualFill(*source_);
    sound_ = {};
    host_.changed(changes);
}

void MoveControl::swap() {
    const std::vector<Monitor>* const screens = this->screens();
    if (screens == nullptr) {
        return;
    }
    settle(*screens);
    if (source_->kind != MoveSource::Kind::Screen || !target_) {
        return;
    }
    const std::vector<GameChange> changes =
        swapChanges(*source_->id, *target_, store_.games(), *screens);
    const std::wstring names = source_->label + L" and " + labelOf(target_);
    if (changes.empty() || !save(changes, L"swap " + names)) {
        return;
    }
    done_ = changes;
    doneText_ = names + L" swapped";
    host_.changed(changes);
}

void MoveControl::undo() {
    const std::vector<GameChange> changes = undoChanges(done_, store_.games());
    if (changes.empty() || !save(changes, L"undo: " + doneText_)) {
        return;
    }
    done_.clear();
    doneText_.clear();
    host_.changed(changes);
}

}  // namespace gz
