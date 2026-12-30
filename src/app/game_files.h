#pragma once

#include "core/discovery.h"
#include "core/steam.h"
#include "core/store.h"

#include <chrono>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace gz {

class GameFiles {
public:
    using Clock = std::chrono::steady_clock;

    struct Facts {
        // Of Steam: a picture file, with its time behind a question mark, as Steam puts new ones in the
        // place of old ones. Or empty.
        std::wstring cover;
        bool isGone = false;  // The file of the game. Not known at once, unless the game is shown.
        // Where it seems to be now, if it is gone. Only looked for while the game is shown.
        std::wstring movedTo;
    };
    struct Question {
        std::span<const GameProfile> saved{};
        std::span<const std::wstring> folders{};
        bool isRunning = false;
        bool isShown = false;
    };

    const Facts& look(const std::wstring& exe, const SteamLookup& steamGame, const Steam& steam,
                      const Question& question, Clock::time_point now);

private:
    struct Known {
        Facts facts;
        Clock::time_point nextCover{};
        Clock::time_point fileAt{};
        bool isLooked = false;
        Clock::time_point nextSearch{};
    };
    std::map<std::wstring, Known, PathLess> known_;
};

}  // namespace gz
