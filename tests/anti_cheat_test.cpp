#include "core/anti_cheat.h"

#include "temp_dir.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

using gz::findAntiCheat;

namespace fs = std::filesystem;

namespace {

void addFile(const fs::path& path) {
    fs::create_directories(path.parent_path());
    REQUIRE(std::ofstream(path).put('x').good());
}

}  // namespace

TEST_CASE("anti-cheat: signs beside the exe") {
    const struct {
        const wchar_t* sign;
        bool folder;
        const wchar_t* product;
    } cases[] = {
        {L"EasyAntiCheat", true, L"Easy Anti-Cheat"},
        {L"easyanticheat_eos", true, L"Easy Anti-Cheat"},
        {L"EasyAntiCheat_x64.dll", false, L"Easy Anti-Cheat"},
        {L"start_protected_game.exe", false, L"Easy Anti-Cheat"},
        {L"BattlEye", true, L"BattlEye"},
        {L"BEClient_x64.dll", false, L"BattlEye"},
        {L"BEService.exe", false, L"BattlEye"},
        {L"GameGuard", true, L"nProtect GameGuard"},
        {L"EAAntiCheat.GameServiceLauncher.exe", false, L"EAAntiCheat.GameServiceLauncher.exe"},
        {L"AntiCheatExpert", true, L"AntiCheatExpert"},
    };
    for (const auto& [sign, folder, product] : cases) {
        const TempDir dir;
        addFile(dir.path() / L"game.exe");
        CHECK_FALSE(findAntiCheat(dir.path() / L"game.exe").has_value());
        if (folder) {
            fs::create_directory(dir.path() / sign);
        } else {
            addFile(dir.path() / sign);
        }
        CHECK(findAntiCheat(dir.path() / L"game.exe") == std::optional<std::wstring>(product));
    }
}

TEST_CASE("anti-cheat: found from deep inside the game") {
    const TempDir dir;
    const fs::path game = dir.path() / L"steamapps" / L"common" / L"Game";
    const fs::path exe = game / L"Project" / L"Binaries" / L"Win64" / L"g.exe";
    addFile(exe);
    fs::create_directory(game / L"EasyAntiCheat");
    CHECK(findAntiCheat(exe) == std::optional<std::wstring>(L"Easy Anti-Cheat"));
}

TEST_CASE("anti-cheat: of other games does not count") {
    const TempDir dir;
    const fs::path common = dir.path() / L"steamapps" / L"common";
    addFile(common / L"Game" / L"g.exe");
    addFile(common / L"Other" / L"EasyAntiCheat" / L"e.exe");
    // Not even right beside the folder of the game.
    fs::create_directory(common / L"BattlEye");
    CHECK_FALSE(findAntiCheat(common / L"Game" / L"g.exe").has_value());
}

TEST_CASE("anti-cheat: similar names are no sign") {
    const TempDir dir;
    addFile(dir.path() / L"game.exe");
    addFile(dir.path() / L"BEClientele.txt");
    addFile(dir.path() / L"battle.dll");
    fs::create_directory(dir.path() / L"BattlEyeless");
    CHECK_FALSE(findAntiCheat(dir.path() / L"game.exe").has_value());
}

TEST_CASE("anti-cheat: Riot games") {
    CHECK(findAntiCheat(L"C:\\Riot Games\\VALORANT\\live\\VALORANT.exe") ==
          std::optional<std::wstring>(L"Riot Vanguard"));
}

TEST_CASE("anti-cheat: nothing to look at") {
    CHECK_FALSE(findAntiCheat(L"").has_value());
    CHECK_FALSE(findAntiCheat(L"Q:\\missing\\game.exe").has_value());
    CHECK_FALSE(findAntiCheat(L"C:\\game.exe").has_value());
}

TEST_CASE("anti-cheat: one that cannot be checked counts as running") {
    CHECK(gz::antiCheatRuns(L"nProtect GameGuard"));
    CHECK(gz::antiCheatRuns(L"AntiCheatExpert"));
    // Whether one runs depends on this PC, but not on which of these the game has.
    const bool any = gz::antiCheatRuns(std::nullopt);
    CHECK(gz::antiCheatRuns(L"Easy Anti-Cheat") == any);
    CHECK(gz::antiCheatRuns(L"BattlEye") == any);
}
