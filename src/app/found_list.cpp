#include "app/found_list.h"

#include "app/view_model.h"
#include "core/game_path.h"

#include <windows.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

namespace gz {
namespace {

void useBestPlace(FoundRow& row) {
    const auto best = std::ranges::min_element(row.places, {}, [](const auto& place) { return place.second; });
    row.from = best->first;
}

bool onlyRuns(const FoundRow& row) {
    return row.places.size() == 1 && row.places.contains(kRunningPlace);
}

}  // namespace

FoundList::FoundList(const std::vector<GameProfile>& saved) { setSaved(saved); }

void FoundList::setSaved(const std::vector<GameProfile>& saved) {
    saved_.clear();
    for (const GameProfile& game : saved) {
        saved_.insert(game.exePath);
    }
    std::erase_if(alreadySaved_, [&](const auto& game) { return !saved_.contains(game.first); });
    std::erase_if(rows_, [&](const FoundRow& row) {
        const bool isSaved = saved_.contains(row.game.exePath);
        if (isSaved) {
            alreadySaved_.emplace(row.game.exePath, row.from);
        }
        return isSaved;
    });
}

void FoundList::removeFrom(const std::wstring& from) {
    std::erase_if(rows_, [&](FoundRow& row) {
        if (row.places.erase(from) != 0 && !row.places.empty()) {
            useBestPlace(row);
        }
        return row.places.empty();
    });
    std::erase_if(alreadySaved_, [&](const auto& game) { return game.second == from; });
}

void FoundList::setRunning(const std::vector<FoundGame>& apps,
                           const std::set<std::wstring, PathLess>& games) {
    std::erase_if(rows_, [&](FoundRow& row) {
        const bool runs = std::ranges::any_of(apps, [&](const FoundGame& app) {
            return sameGame(row.foundExe, app.exePath) || sameGame(row.game.exePath, app.exePath);
        });
        if (!runs && row.places.erase(kRunningPlace) != 0 && !row.places.empty()) {
            useBestPlace(row);
        }
        return row.places.empty();
    });
    constexpr int kLast = 100;
    std::vector<FoundGame> others;
    std::ranges::copy_if(apps, std::back_inserter(others),
                         [&](const FoundGame& app) { return !saved_.contains(app.exePath); });
    add(others, kRunningPlace, kLast);
    for (FoundRow& row : rows_) {
        row.runs = games.contains(row.game.exePath) || games.contains(row.foundExe) ||
                   (row.places.contains(kRunningPlace) && row.places.size() > 1);
    }
}

void FoundList::add(const std::vector<FoundGame>& games, const std::wstring& from, int rank) {
    for (const FoundGame& game : games) {
        if (saved_.contains(game.exePath)) {
            alreadySaved_.emplace(game.exePath, from);
            continue;
        }
        const auto known = std::ranges::find_if(rows_, [&](const FoundRow& row) {
            return sameGame(row.game.exePath, game.exePath) ||
                   sameGame(row.foundExe, game.exePath);
        });
        if (known == rows_.end()) {
            rows_.push_back({game, from, false, game.exePath, {{from, rank}}});
        } else {
            const int best = known->places.at(known->from);
            known->places[from] = rank;
            if (rank < best) {
                known->game.name = game.name;
                known->from = from;
            }
        }
    }
    std::ranges::stable_sort(rows_, [](const FoundRow& a, const FoundRow& b) {
        return CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE,
                               a.game.name.c_str(), -1, b.game.name.c_str(), -1, nullptr, nullptr,
                               0) == CSTR_LESS_THAN;
    });
}

void FoundList::check(size_t row, bool checked) {
    if (row < rows_.size()) {
        rows_[row].checked = checked;
    }
}

std::vector<size_t> FoundList::shown(std::wstring_view filter, const std::wstring& place) const {
    std::vector<size_t> rows;
    for (size_t i = 0; i < rows_.size(); ++i) {
        const bool isHere = place.empty() ? rows_[i].runs || !onlyRuns(rows_[i])
                                          : rows_[i].places.contains(place);
        if (isHere && fitsFilter(rows_[i].game.name, filter)) {
            rows.push_back(i);
        }
    }
    std::ranges::stable_partition(rows, [&](size_t row) { return rows_[row].runs; });
    return rows;
}

void FoundList::checkShown(std::wstring_view filter, const std::wstring& place, bool checked) {
    for (const size_t row : shown(filter, place)) {
        rows_[row].checked = checked;
    }
}

Picked FoundList::pickedOf(std::wstring_view filter, const std::wstring& place) const {
    const std::vector<size_t> rows = shown(filter, place);
    const auto picked = static_cast<size_t>(
        std::ranges::count_if(rows, [&](size_t row) { return rows_[row].checked; }));
    return picked == 0 ? Picked::None : picked == rows.size() ? Picked::All : Picked::Some;
}

bool FoundList::setExe(size_t row, const FoundGame& other) {
    const std::wstring& exe = other.exePath;
    if (row >= rows_.size() || saved_.contains(exe)) {
        return false;
    }
    for (size_t i = 0; i < rows_.size(); ++i) {
        if (i != row && sameGame(rows_[i].game.exePath, exe)) {
            return false;
        }
    }
    std::wstring name = std::move(rows_[row].game.name);
    rows_[row].game = other;
    rows_[row].game.name = std::move(name);
    return true;
}

size_t FoundList::checked() const {
    return static_cast<size_t>(std::ranges::count_if(rows_, &FoundRow::checked));
}

std::vector<GameProfile> FoundList::chosen(const NewGameSetup& setup) const {
    std::vector<GameProfile> games;
    for (const FoundRow& row : rows_) {
        if (row.checked) {
            GameProfile& game = games.emplace_back();
            game.exePath = row.game.exePath;
            game.name = row.game.name;
            game.engine = row.game.engine;
            game.monitor = setup.monitor;
            game.options = setup.options;
            if (!game.monitor) {
                game.options.borderless = false;
                game.options.keepAbove = false;
                game.options.lockMouse = false;
                game.options.sound = false;
            }
        }
    }
    return games;
}

NewGameSetup usualSetup(const std::vector<GameProfile>& saved) {
    const auto same = [](const MonitorId& a, const MonitorId& b) {
        return a.maker == b.maker && a.product == b.product && a.connector == b.connector &&
               a.targetId == b.targetId;
    };
    NewGameSetup usual;
    std::vector<const GameProfile*> games;
    for (const GameProfile& game : saved) {
        if (!game.monitor) {
            continue;
        }
        std::vector<const GameProfile*> alike;
        for (const GameProfile& other : saved) {
            if (other.monitor && same(*other.monitor, *game.monitor)) {
                alike.push_back(&other);
            }
        }
        if (alike.size() > games.size()) {
            games = std::move(alike);
            usual.monitor = game.monitor;
        }
    }
    // Not what is about one game, such as what the user has accepted for it.
    for (bool GameOptions::*const option :
         {&GameOptions::borderless, &GameOptions::sound, &GameOptions::keepRunning,
          &GameOptions::controller}) {
        const auto on = std::ranges::count_if(
            games, [&](const GameProfile* game) { return game->options.*option; });
        if (!games.empty()) {
            usual.options.*option = 2 * static_cast<size_t>(on) > games.size();
        }
    }
    return usual;
}

std::wstring shortNote(const FoundGame& game) {
    if (game.isProtected) {
        return L"Xbox app · start it there";
    }
    std::wstring note = game.inSteam ? L"" : L"not in Steam · no controller";
    if (game.is32Bit) {
        note += (note.empty() ? L"" : L" · ") + std::wstring(L"32-bit · no helper");
    }
    return note;
}

std::vector<std::wstring> FolderList::add(const std::vector<std::wstring>& chosen) {
    std::vector<std::wstring> added;
    for (const std::wstring& folder : chosen) {
        std::erase_if(removed_, [&](const std::wstring& other) { return sameGame(other, folder); });
        if (!contains(folder)) {
            folders_.push_back(folder);
            added.push_back(folder);
        }
    }
    return added;
}

std::vector<std::wstring> FolderList::addUsual(const std::vector<std::wstring>& usual) {
    std::vector<std::wstring> wanted = usual;
    std::erase_if(wanted, [&](const std::wstring& folder) {
        return std::ranges::any_of(
            removed_, [&](const std::wstring& other) { return sameGame(other, folder); });
    });
    return add(wanted);
}

void FolderList::remove(size_t index) {
    if (index < folders_.size()) {
        removed_.push_back(folders_[index]);
        folders_.erase(folders_.begin() + static_cast<std::ptrdiff_t>(index));
    }
}

bool FolderList::contains(const std::wstring& folder) const {
    return std::ranges::any_of(
        folders_, [&](const std::wstring& known) { return sameGame(known, folder); });
}

std::wstring foundStatus(const FoundList& list, const std::wstring& lookingIn, size_t gone) {
    const size_t count = list.countIn({});
    const size_t picked = list.checked();
    const size_t saved = list.alreadySaved();
    std::wstring text;
    const auto add = [&text](const std::wstring& part) {
        text += (text.empty() ? L"" : L" · ") + part;
    };
    if (count != 0) {
        add(std::format(L"{} found", count));
    }
    if (picked != 0) {
        add(std::format(L"{} picked", picked));
    }
    if (!lookingIn.empty()) {
        add(L"looking in " + lookingIn + L"…");
        return text;
    }
    if (count == 0) {
        add(saved == 0 ? L"nothing found · choose a folder to look in" : L"nothing new");
    }
    if (saved != 0) {
        add(std::format(L"{}{} in your list already", saved,
                        count == 0 ? (saved == 1 ? L" is" : L" are")
                                   : (saved == 1 ? L" more is" : L" more are")));
    }
    if (gone != 0) {
        add(std::format(L"{} in Steam {} gone", gone, gone == 1 ? L"is" : L"are"));
    }
    return text;
}

}  // namespace gz
