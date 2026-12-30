#pragma once

#include "core/discovery.h"
#include "core/game_path.h"
#include "core/monitors.h"
#include "core/steam.h"
#include "core/store.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace gz {

struct ScanRequest {
    uint64_t generation = 0;  // Handed back in the result, so the caller can tell a stale one.
    std::vector<GameProfile> saved;
    bool showAll = false;
    std::set<std::wstring, PathLess> toUndo;
    std::vector<std::wstring> gamesFolders{};  // Of the user. What runs from there is a game.
    std::wstring shown{};
};

// The saved games, and those that the keeper still has to see to undo something.
std::vector<GameProfile> knownGames(const ScanRequest& request);

// What is known about a game from files, whether it runs or not.
struct GameFacts {
    SteamLookup steam;
    std::optional<std::wstring> antiCheat{};
    std::wstring cover{};    // See GameFiles::Facts, for these three.
    bool isGone = false;
    std::wstring movedTo{};
    // Not from files, so not from the scanner.
    bool scaled = false;
    bool starting = false;
};

struct ScanResult {
    uint64_t generation = 0;
    std::vector<RunningGame> running;
    std::vector<RunningGame> games;  // Without those that are only listed due to `showAll`.
    std::map<std::wstring, GameFacts, PathLess> facts;
    std::vector<Monitor> monitors;
};

// Runs scans one at a time on its own thread, as they read from disk and can take seconds.
class Scanner {
public:
    using Scan = std::function<ScanResult(const ScanRequest&)>;

    // Both functions are called on the scanning thread. `notify` tells that take() has a result.
    // It must return quickly and must not call the Scanner.
    Scanner(Scan scan, std::function<void()> notify);

    // Never notifies once this has begun. Gives a running scan `kStopWait` to end. A scan that is
    // stuck, say on a dead network drive, is left behind and ends with the process.
    ~Scanner();
    Scanner(const Scanner&) = delete;
    Scanner& operator=(const Scanner&) = delete;

    // Scans now, or after the running scan. A request that is still waiting is replaced.
    void request(ScanRequest request);

    std::optional<ScanResult> take();

    static constexpr std::chrono::milliseconds kStopWait{2000};

private:
    struct State;
    static void run(const std::shared_ptr<State>& state);

    std::shared_ptr<State> state_;  // Shared with the thread, which may outlive this object.
    std::thread thread_;
};

// Looks for running games and connected monitors. Keep it for repeated scans, on one thread.
Scanner::Scan makeSystemScan();

}  // namespace gz
