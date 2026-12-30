#include "app/game_files.h"

#include "core/game_finder.h"
#include "core/game_path.h"

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <system_error>

namespace gz {
namespace {

using namespace std::chrono_literals;

// En som inte får läsas finns ändå, precis som de förbannade filerna från Xbox-appen.
bool isMissing(const std::wstring& file) {
    if (GetFileAttributesW(extendedPath(file).c_str()) != INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    const DWORD error = GetLastError();
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_NOT_READY;
}

}  // namespace

const GameFiles::Facts& GameFiles::look(const std::wstring& exe, const SteamLookup& steamGame,
                                        const Steam& steam, const Question& question,
                                        Clock::time_point now) {
    Known& known = known_[exe];
    if (now >= known.nextCover) {
        // På samma disk som Steam, och den är ändå igång hela jävla tiden.
        known.facts.cover = steam.cover(steamGame);
        std::error_code error;
        const auto time = std::filesystem::last_write_time(known.facts.cover, error);
        if (!known.facts.cover.empty() && !error) {
            known.facts.cover += std::format(L"?{}", time.time_since_epoch().count());
        }
        known.nextCover = now + 60s;
    }
    if (question.isRunning) {
        known.facts.isGone = false;
        known.facts.movedTo.clear();
        return known.facts;
    }
    const auto pause = known.facts.isGone ? 10s : 1s;
    const bool wants = !known.isLooked ||
                       ((question.isShown || known.facts.isGone) && now - known.fileAt >= pause);
    if (wants) {
        known.isLooked = true;
        known.fileAt = now;
        known.facts.isGone = isMissing(exe);
    }
    if (!known.facts.isGone) {
        known.facts.movedTo.clear();
        known.nextSearch = {};
    } else if (question.isShown && now >= known.nextSearch) {
        // In every folder with games, so not for those that nobody looks at.
        known.facts.movedTo = findMoved(exe, question.folders).value_or(L"");
        known.nextSearch = now + 10s;
    }
    if (!known.facts.movedTo.empty() &&
        std::ranges::any_of(question.saved, [&](const GameProfile& game) {
            return sameGame(game.exePath, known.facts.movedTo);
        })) {
        known.facts.movedTo.clear();
    }
    return known.facts;
}

}  // namespace gz
