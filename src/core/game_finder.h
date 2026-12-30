#pragma once

#include "core/steam.h"
#include "core/store.h"

#include <windows.h>

#include <filesystem>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <vector>

namespace gz {

struct FoundGame {
    std::wstring exePath;
    std::wstring name;
    Engine engine = Engine::Unknown;
    // See addFacts().
    bool inSteam = false;      // So Steam can give it the controller.
    bool is32Bit = false;      // The helper for games that still pause does not work in it.
    bool isProtected = false;  // Windows lets nobody read it, as with games of the Xbox app.
};

// By its file name: setups, tools and what else comes with games.
bool isNoGame(const std::wstring& fileName);

// Unreal Engine puts a small program on top of a packaged game, which starts the real one. It holds
// the path of that. Empty for any other program.
std::optional<std::wstring> starterTarget(const std::wstring& exe);

// The program that such a starter leads to, or else `exe` itself, where Windows says that it is.
std::wstring realExe(const std::wstring& exe);

// The most likely exe of the one game in `folder`. `names` are what the game is called.
std::optional<std::wstring> findGameExe(const std::filesystem::path& folder,
                                        const std::vector<std::wstring>& names,
                                        std::stop_token stop = {});

// All games below `folder`, which may also be the folder of a single one. Sorted by name.
std::vector<FoundGame> findGamesInFolder(const std::filesystem::path& folder,
                                         std::stop_token stop = {});

// Where the file of a game that is gone is now: the one file below `folders`, or below what is left of
// its old path, that has the longest end of the path in common with it. Empty if there is none, or if
// several fit equally well.
// The name of the file alone counts only if nothing speaks against it.
std::optional<std::wstring> findMoved(const std::wstring& exe, std::span<const std::wstring> folders);

// Those that Steam has installed, and those that the user has added to it. Sorted by name.
struct SteamGames {
    std::vector<FoundGame> installed;
    std::vector<FoundGame> added;
    std::vector<std::wstring> missing;  // Names of added ones whose exe is not there.
};
SteamGames findSteamGames(Steam& steam, std::stop_token stop = {});

// Those that GOG has installed, from its list in the registry. Sorted by name.
std::vector<FoundGame> findGogGames(std::stop_token stop = {}, HKEY root = HKEY_LOCAL_MACHINE,
                                    const std::wstring& key = L"SOFTWARE\\GOG.com\\Games");

// Roots such as `D:\`. Not those of USB, network and optical drives.
std::vector<std::wstring> builtInDrives();

// The folders on these drives that usually hold games, if there is anything in them.
std::vector<std::wstring> usualGameFolders(const std::vector<std::wstring>& roots);

// Looks up what the user should know before adding the game.
void addFacts(FoundGame& game, Steam& steam);

}  // namespace gz
