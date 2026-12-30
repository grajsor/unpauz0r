#include "app/scanner.h"

#include "app/game_files.h"
#include "app/scan_log.h"
#include "core/anti_cheat.h"
#include "core/game_path.h"
#include "core/log.h"

#include <condition_variable>
#include <mutex>
#include <utility>

namespace gz {

struct Scanner::State {
    // Used by the thread alone.
    Scan scan;

    std::mutex mutex;
    std::condition_variable changed;
    // Guarded by the mutex.
    std::function<void()> notify;
    std::optional<ScanRequest> waiting;
    std::optional<ScanResult> result;
    bool stopping = false;
    bool stopped = false;
};

Scanner::Scanner(Scan scan, std::function<void()> notify) : state_(std::make_shared<State>()) {
    state_->scan = std::move(scan);
    state_->notify = std::move(notify);
    thread_ = std::thread([state = state_] { run(state); });
}

Scanner::~Scanner() {
    bool stopped = false;
    {
        std::unique_lock lock(state_->mutex);
        state_->stopping = true;
        state_->changed.notify_all();
        stopped = state_->changed.wait_for(lock, kStopWait, [&] { return state_->stopped; });
    }
    if (stopped) {
        thread_.join();
    } else {
        thread_.detach();
        log::warning("scan", [] { return L"a scan is stuck and left behind"; });
    }
}

void Scanner::request(ScanRequest request) {
    const std::lock_guard lock(state_->mutex);
    state_->waiting = std::move(request);
    state_->changed.notify_all();
}

std::optional<ScanResult> Scanner::take() {
    const std::lock_guard lock(state_->mutex);
    return std::exchange(state_->result, std::nullopt);
}

void Scanner::run(const std::shared_ptr<State>& state) {
    log::OnChange failure;
    std::unique_lock lock(state->mutex);
    for (;;) {
        state->changed.wait(lock, [&] { return state->stopping || state->waiting; });
        if (state->stopping) {
            break;
        }
        const ScanRequest request = *std::exchange(state->waiting, std::nullopt);
        lock.unlock();
        std::optional<ScanResult> result;
        try {
            result = state->scan(request);
            failure.reset();
        } catch (...) {
            // Minnet kan vara slut. Det gamla resultatet får duga tills det funkar igen, för fan.
            failure.write(log::Level::Error, "scan",
                          [] { return L"a scan failed: " + log::currentException(); });
        }
        lock.lock();
        if (result && !state->stopping) {
            state->result = std::move(result);
            state->notify();
        }
    }
    state->stopped = true;
    state->changed.notify_all();
}

std::vector<GameProfile> knownGames(const ScanRequest& request) {
    std::vector<GameProfile> known = request.saved;
    for (const std::wstring& exe : request.toUndo) {
        if (findGame(request.saved, exe) == nullptr) {
            GameProfile& game = known.emplace_back();
            game.exePath = exe;
            game.name = std::filesystem::path(exe).stem().native();
        }
    }
    return known;
}

Scanner::Scan makeSystemScan() {
    // std::function kräver något som går att kopiera, av någon jävla anledning.
    const auto steam = std::make_shared<Steam>(steamFolder());
    std::map<std::wstring, std::optional<std::wstring>, PathLess> antiCheat;
    return [discovery = Discovery(), scanLog = ScanLog(), steam, antiCheat,
            files = GameFiles()](const ScanRequest& request) mutable {
        const auto start = std::chrono::steady_clock::now();
        ScanResult result;
        ScanReport report;
        report.windows = scanWindows();
        result.generation = request.generation;
        result.running = discovery.select(report.windows.windows, knownGames(request),
                                          request.showAll, request.gamesFolders);
        for (const RunningGame& game : result.running) {
            const auto decision =
                std::ranges::find_if(discovery.decisions(), [&](const Decision& candidate) {
                    return sameGame(candidate.exePath, game.exePath);
                });
            if (decision != discovery.decisions().end() && decision->reason != Reason::ShowAll) {
                result.games.push_back(game);
            }
        }
        const auto addFacts = [&](const std::wstring& exe, bool isRunning) {
            const auto [known, isNew] = antiCheat.try_emplace(exe);
            if (isNew) {
                known->second = findAntiCheat(exe);
            }
            const SteamLookup inSteam = steam->find(exe);
            const GameFiles::Facts& onDisk =
                files.look(exe, inSteam, *steam,
                           {.saved = request.saved,
                            .folders = request.gamesFolders,
                            .isRunning = isRunning,
                            .isShown = sameGame(exe, request.shown)},
                           start);
            result.facts[exe] = {.steam = inSteam,
                                 .antiCheat = known->second,
                                 .cover = onDisk.cover,
                                 .isGone = onDisk.isGone,
                                 .movedTo = onDisk.movedTo};
        };
        for (const GameProfile& game : request.saved) {
            addFacts(game.exePath, false);
        }
        for (const RunningGame& game : result.games) {
            addFacts(game.exePath, true);
        }
        result.monitors = connectedMonitors(&report.monitorProblems);
        report.duration = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - start);
        report.decisions = discovery.decisions();
        report.monitors = result.monitors;
        report.showAll = request.showAll;
        scanLog.update(report);
        return result;
    };
}

}  // namespace gz
