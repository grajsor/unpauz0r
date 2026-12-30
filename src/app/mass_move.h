#pragma once

#include "core/monitors.h"
#include "core/store.h"

#include <windows.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

// Moving many games at once, decided without a window and without saving anything.
namespace gz {

struct MoveSource {
    enum class Kind {
        Screen,    // Connected.
        Gone,      // Not connected, but games are set to it. All of one model count as one.
        NoScreen,
        All,
    };
    Kind kind = Kind::All;
    std::optional<MonitorId> id{};  // Only of a screen, connected or not.
    std::wstring label{};  // Short, but that of a connected screen differs from all other ones.
    size_t games = 0;
    std::optional<RECT> bounds{};  // Of a connected one.
};

enum class FillChoice { Keep, On, Off };

struct SoundChoice {
    enum class Kind { Keep, Screen, WindowsDefault, Fixed };
    Kind kind = Kind::Keep;
    std::optional<OutputId> output{};  // For Fixed.

    bool operator==(const SoundChoice&) const = default;
};

struct Move {
    MoveSource source;
    std::optional<MonitorId> target{};
    FillChoice fill = FillChoice::Keep;
    SoundChoice sound{};
};

struct GameChange {
    GameProfile before;
    GameProfile after;
};

bool changesScreen(const GameChange& change);

// The connected screens first, also those without games, then those that are gone, and all games last.
std::vector<MoveSource> moveSources(const std::vector<GameProfile>& games,
                                    const std::vector<Monitor>& connected);
// Whatever it is called, and however many games it has.
bool sameSource(const MoveSource& a, const MoveSource& b);
// On for games without a screen, as they fill none, so that a move would not be seen.
FillChoice usualFill(const MoveSource& source);

std::vector<GameProfile> gamesOf(const MoveSource& source, const std::vector<GameProfile>& games,
                                 const std::vector<Monitor>& connected);

// Only the games for which something changes. None if the target is not connected.
std::vector<GameChange> plannedChanges(const Move& move, const std::vector<GameProfile>& games,
                                       const std::vector<Monitor>& connected);
// None unless both are connected.
std::vector<GameChange> swapChanges(const MonitorId& a, const MonitorId& b,
                                    const std::vector<GameProfile>& games,
                                    const std::vector<Monitor>& connected);
// Takes back the screen, fill and sound, and nothing else that has changed since. Leaves out games that
// are gone, or whose screen, fill or sound is not as it was left.
std::vector<GameChange> undoChanges(const std::vector<GameChange>& done,
                                    const std::vector<GameProfile>& now);

}  // namespace gz
