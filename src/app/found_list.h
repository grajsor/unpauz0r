#pragma once

#include "core/discovery.h"
#include "core/game_finder.h"
#include "core/store.h"

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gz {

inline constexpr wchar_t kRunningPlace[] = L"running now";

struct FoundRow {
    FoundGame game;
    std::wstring from;  // Where it was found, in words: the best of its places.
    bool checked = false;
    std::wstring foundExe;  // Differs from that of the game once the user has chosen another one.
    std::map<std::wstring, int> places;  // All where it was found, with their ranks.
    bool runs = false;
};

struct NewGameSetup {
    std::optional<MonitorId> monitor;
    GameOptions options;
};

// As the user has set up most of the saved games. Keeping the mouse or the window above others is not
// proposed, as that is for single games.
NewGameSetup usualSetup(const std::vector<GameProfile>& saved);

enum class Picked { None, Some, All };

class FoundList {
public:
    explicit FoundList(const std::vector<GameProfile>& saved);

    // Leaves out those that are saved. One that is already in the list gets the name from the source
    // with the lowest `rank`, whichever comes first. Sorted by name.
    void add(const std::vector<FoundGame>& games, const std::wstring& from, int rank = 0);
    void removeFrom(const std::wstring& from);
    // Such as after one was added or removed elsewhere. All others stay as they are.
    void setSaved(const std::vector<GameProfile>& saved);
    // All apps that run now, and which of them are games. What is no longer among them goes, unless it was found elsewhere too.
    void setRunning(const std::vector<FoundGame>& apps,
                    const std::set<std::wstring, PathLess>& games);
    void check(size_t row, bool checked);
    // The rows with `filter` in their name, in order, but games that run come first: those of one place, or if that is empty, all
    // but the ones that are only known because they run.
    std::vector<size_t> shown(std::wstring_view filter, const std::wstring& place = {}) const;
    void checkShown(std::wstring_view filter, const std::wstring& place, bool checked);
    Picked pickedOf(std::wstring_view filter, const std::wstring& place = {}) const;
    size_t countIn(const std::wstring& place) const { return shown({}, place).size(); }
    // Another exe for the same game, which keeps its name. False if that one is saved or in the list.
    bool setExe(size_t row, const FoundGame& other);

    const std::vector<FoundRow>& rows() const { return rows_; }
    size_t checked() const;
    size_t alreadySaved() const { return alreadySaved_.size(); }
    std::vector<GameProfile> chosen(const NewGameSetup& setup = {}) const;

private:
    std::set<std::wstring, PathLess> saved_;
    std::map<std::wstring, std::wstring, PathLess> alreadySaved_;  // Found again, and where.
    std::vector<FoundRow> rows_;
};

std::wstring shortNote(const FoundGame& game);

// The folders to look in: those of the user, and the usual ones that the user has not removed.
class FolderList {
public:
    FolderList(std::vector<std::wstring> folders, std::vector<std::wstring> removed)
        : folders_(std::move(folders)), removed_(std::move(removed)) {}

    std::vector<std::wstring> add(const std::vector<std::wstring>& chosen);
    std::vector<std::wstring> addUsual(const std::vector<std::wstring>& usual);
    void remove(size_t index);
    bool contains(const std::wstring& folder) const;

    const std::vector<std::wstring>& folders() const { return folders_; }
    const std::vector<std::wstring>& removed() const { return removed_; }

private:
    std::vector<std::wstring> folders_;
    std::vector<std::wstring> removed_;
};

// The line above the list. `gone` is the number of entries in Steam without their exe.
std::wstring foundStatus(const FoundList& list, const std::wstring& lookingIn, size_t gone);

}  // namespace gz
