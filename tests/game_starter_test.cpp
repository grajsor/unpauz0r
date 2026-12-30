#include "app/game_starter.h"

#include "temp_dir.h"

#include <doctest/doctest.h>

#include <fstream>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

using gz::SteamLookup;
using gz::SteamMatch;

namespace {

using Pairs = std::vector<std::pair<std::wstring, std::wstring>>;

class TestSteam : public gz::Steam {
public:
    TestSteam(std::optional<DWORD> pid, Pairs& calls) : Steam({}), pid_(pid), calls_(calls) {}
    std::optional<DWORD> runningPid() const override { return pid_; }

protected:
    DWORD run(DWORD pid, const std::wstring& arguments) override {
        calls_.emplace_back(L"steam " + std::to_wstring(pid), arguments);
        return 0;
    }

private:
    std::optional<DWORD> pid_;
    Pairs& calls_;
};

class TestStarter : public gz::GameStarter {
public:
    explicit TestStarter(std::optional<DWORD> steam)
        : GameStarter(std::make_unique<TestSteam>(steam, calls)) {}
    Pairs calls;
    std::set<DWORD> elevated;

protected:
    bool isElevated(DWORD pid) const override { return elevated.contains(pid); }
    DWORD open(const std::wstring& target, const std::wstring& folder) override {
        calls.emplace_back(target, folder);
        return 0;
    }
};

const SteamLookup kApp{SteamMatch::Found, 1637320, false};
const SteamLookup kShortcut{SteamMatch::Found, 3367081756, true};

}  // namespace

TEST_CASE("start: through the Steam that runs") {
    TestStarter starter(17);
    CHECK(starter.start(L"Q:\\missing.exe", kApp) == 0);
    CHECK(starter.start(L"Q:\\missing.exe", kShortcut) == 0);
    CHECK(starter.calls ==
          Pairs{{L"steam 17", L"-- \"steam://rungameid/1637320\""},
                {L"steam 17", L"-- \"steam://rungameid/14461506025011806208\""}});
}

TEST_CASE("start: Steam is started too if it does not run") {
    TestStarter starter(std::nullopt);
    CHECK(starter.start(L"Q:\\missing.exe", kApp) == 0);
    CHECK(starter.calls == Pairs{{L"steam://rungameid/1637320", L""}});
}

TEST_CASE("start: a Steam with more rights would not hear it") {
    TestStarter starter(17);
    starter.elevated = {17};
    CHECK(starter.start(L"Q:\\missing.exe", kApp) == ERROR_ELEVATION_REQUIRED);
    CHECK(starter.calls.empty());
}

TEST_CASE("start: from its exe if Steam does not know which one") {
    const TempDir dir;
    const std::wstring exe = dir.path() / L"game.exe";
    std::ofstream(exe).put('x');
    TestStarter starter(17);
    CHECK(starter.start(exe, {}) == 0);
    CHECK(starter.start(exe, {SteamMatch::Ambiguous}) == 0);
    CHECK(starter.calls == Pairs{{exe, dir.path().native()}, {exe, dir.path().native()}});
    CHECK(starter.start(dir.path() / L"missing.exe", {}) == ERROR_FILE_NOT_FOUND);
    CHECK(starter.calls.size() == 2);
}
