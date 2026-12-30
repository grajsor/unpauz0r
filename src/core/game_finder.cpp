#include "core/game_finder.h"

#include "core/discovery.h"
#include "core/engine.h"
#include "core/game_path.h"

#include <optional>
#include <system_error>
#include <windows.h>
#include <winioctl.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <fstream>
#include <iterator>
#include <set>
#include <string_view>
#include <utility>

namespace gz {
namespace {

namespace fs = std::filesystem;

// How far below the folder of a game its exe may be, as in `Content\Project\Binaries\WinGDK`.
constexpr int kExeDepth = 5;
// How far below the chosen folder one of a game may be, as in `Library\steamapps\common\Game`.
constexpr int kGameDepth = 4;

std::wstring lower(std::wstring_view text) {
    std::wstring result(text);
    std::ranges::transform(result, result.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return result;
}

bool containsAny(const std::wstring& text, std::initializer_list<std::wstring_view> parts) {
    return std::ranges::any_of(parts, [&](std::wstring_view part) {
        return text.find(part) != std::wstring::npos;
    });
}

bool startsWithAny(const std::wstring& text, std::initializer_list<std::wstring_view> starts) {
    return std::ranges::any_of(starts,
                               [&](std::wstring_view start) { return text.starts_with(start); });
}

// Folders that never hold the exe of a game. What comes with it, or its data.
bool isSkipped(const std::wstring& folder) {
    static const std::set<std::wstring> kNames{
        L"engine",      L"redist",       L"redistributables", L"commonredist",
        L"directx",     L"dotnet",       L"dotnetcore",       L"vcredist",         L"prerequisites",
        L"install",     L"installer",    L"installers",       L"custominstall",
        L"easyanticheat", L"battleye",   L"epiconlineservices", L"errorreporting",
        L"build-cache", L"backup",       L"monobleedingedge", L"$recycle.bin",
        L"system volume information",    L"steamworks shared"};
    const std::wstring name = lower(folder);
    return name.starts_with(L"_") || name.starts_with(L".") || name.ends_with(L"_data") ||
           kNames.contains(name);
}

bool isUnlikely(const std::wstring& exe) {
    return containsAny(lower(exe),
                       {L"launch", L"config", L"settings", L"editor", L"server", L"tool",
                        L"trainer", L"benchmark", L"helper", L"patch", L"updat", L"bootstrap",
                        L"console", L"checker"});
}

// Folders within a game that say nothing about it.
bool isGeneric(const std::wstring& folder) {
    static const std::set<std::wstring> kNames{
        L"bin",   L"binaries", L"content", L"game", L"build", L"release", L"app",
        L"win64", L"win32",    L"win",     L"x64",  L"x86",   L"windows", L"client"};
    return kNames.contains(lower(folder));
}

bool isBin(const std::wstring& folder) {
    const std::wstring name = lower(folder);
    return name == L"bin" || name == L"binaries";
}

std::wstring bare(std::wstring_view text) {
    std::wstring result;
    for (const wchar_t c : lower(text)) {
        if (std::iswalnum(c) != 0) {
            result += c;
        }
    }
    return result;
}

// Whether an exe is called like the game: one name in the other, or the same beginning.
bool isNamedLike(std::wstring_view exe, std::wstring_view game) {
    const std::wstring a = bare(exe);
    const std::wstring b = bare(game);
    static const std::set<std::wstring> kSayNothing{L"game", L"games", L"app", L"client",
                                                    L"main", L"start", L"play"};
    if (a.size() < 3 || b.size() < 3 || kSayNothing.contains(a) || kSayNothing.contains(b)) {
        return false;
    }
    const auto same = std::ranges::mismatch(a, b).in1 - a.begin();
    return same >= 5 || a.find(b) != std::wstring::npos || b.find(a) != std::wstring::npos;
}

struct Candidate {
    fs::path path;
    std::vector<std::wstring> folders;
    uint64_t size = 0;
};

void collect(const fs::path& folder, std::vector<std::wstring>& below, int depth,
             const std::stop_token& stop, std::vector<Candidate>& found) {
    WIN32_FIND_DATAW entry;
    const HANDLE search =
        FindFirstFileExW((extendedPath(folder.native()) + L"\\*").c_str(), FindExInfoBasic, &entry,
                         FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (search == INVALID_HANDLE_VALUE) {
        return;
    }
    std::vector<std::wstring> folders;
    do {
        const std::wstring name = entry.cFileName;
        if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
            if (name == L"." || name == L".." || isSkipped(name)) {
                continue;
            }
            // Only links to games, on top. Others could lead in circles.
            const bool isLink = (entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                                IsReparseTagNameSurrogate(entry.dwReserved0);
            if (!isLink || (below.empty() && !isInFolder(folder.native() + L"\\x",
                                                         resolvedPath((folder / name).native())))) {
                folders.push_back(name);
            }
        } else if (lower(name).ends_with(L".exe") && !isNoGame(name)) {
            found.push_back({folder / name, below,
                             (static_cast<uint64_t>(entry.nFileSizeHigh) << 32) |
                                 entry.nFileSizeLow});
        }
    } while (!stop.stop_requested() && FindNextFileW(search, &entry));
    FindClose(search);
    for (const std::wstring& name : folders) {
        if (depth == 0 || stop.stop_requested()) {
            return;
        }
        below.push_back(name);
        collect(folder / name, below, depth - 1, stop, found);
        below.pop_back();
    }
}

double score(const Candidate& candidate, size_t above, const std::vector<std::wstring>& names) {
    const std::wstring stem = candidate.path.stem().native();
    double result = 0;
    std::error_code ignored;
    const Engine engine = detectEngine(candidate.path);
    if (engine == Engine::Unreal ||
        fs::is_directory(
            extendedPath((candidate.path.parent_path() / (stem + L"_Data")).native()), ignored)) {
        result += 60;
    } else if (engine != Engine::Unknown) {
        result += 20;
    }
    if (std::ranges::any_of(names, [&](const std::wstring& name) {
            return isNamedLike(stem, name);
        })) {
        result += 40;
    }
    if (isUnlikely(candidate.path.filename().native())) {
        result -= 60;
    }
    result -= 5.0 * static_cast<double>(candidate.folders.size() - above);
    // Större är bättre, men mycket större är inte mycket bättre. Storleken är inte allt, för fan.
    const double megabytes = static_cast<double>(candidate.size) / (1024 * 1024);
    return result + std::min(2 * std::log2(1 + megabytes), 20.0);
}

// Null if none is likely enough. `above` is how many of the folders come before that of the game.
const Candidate* best(const std::vector<const Candidate*>& candidates, size_t above,
                      const std::vector<std::wstring>& names) {
    const Candidate* result = nullptr;
    double highest = -30;
    for (const Candidate* const candidate : candidates) {
        if (const double value = score(*candidate, above, names); value > highest) {
            highest = value;
            result = candidate;
        }
    }
    return result;
}

std::wstring readable(std::wstring name) {
    std::ranges::replace(name, L'_', L' ');
    constexpr std::wstring_view kNoise = L" Application";
    if (name.ends_with(kNoise)) {
        name.resize(name.size() - kNoise.size());
    }
    return name;
}

bool isSteamPart(uint32_t appId, const std::wstring& name) {
    constexpr uint32_t kSharedParts = 228980;
    constexpr uint32_t kSteamVr = 250820;
    return appId == kSharedParts || appId == kSteamVr ||
           containsAny(lower(name), {L" driver", L"dedicated server", L" sdk", L"soundtrack"});
}

std::wstring toWide(const std::string& text) {
    const int size = static_cast<int>(text.size());
    std::wstring result(
        static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), size, result.data(),
                        static_cast<int>(result.size()));
    return result;
}

// Unity writes the maker and the name of a game into a file with its data. Empty for others.
std::wstring unityName(const fs::path& exe) {
    const fs::path data = exe.parent_path() / (exe.stem().native() + L"_Data");
    std::ifstream file(extendedPath((data / L"app.info").native()));
    std::string maker;
    std::string name;
    if (!std::getline(file, maker) || !std::getline(file, name)) {
        return {};
    }
    const auto clean = [](std::string& line) {
        line.erase(std::ranges::find(line, '\r'), line.end());
    };
    clean(maker);
    clean(name);
    if (const std::string by = " by " + maker; !maker.empty() && name.ends_with(by)) {
        name.resize(name.size() - by.size());
    }
    return toWide(name);
}

std::wstring betterName(const std::wstring& own, const std::wstring& folder) {
    const bool alike = isNamedLike(own, folder);
    // Ofta hopskrivet, eller i VERSALER som om någon jävel skriker, där mappen inte är det.
    const bool isWord = own.find(L' ') == std::wstring::npos;
    return own.empty() || bare(own) == bare(folder) || (alike && isWord) ? folder : own;
}

FoundGame gameOf(const Candidate& candidate, const std::wstring& folderName) {
    FoundGame game;
    game.exePath = normalizeExePath(realExe(candidate.path.native()));
    game.engine = detectEngine(game.exePath);
    const std::wstring folder = readable(folderName);
    game.name = betterName(readable(unityName(game.exePath)), folder);
    const std::wstring description = readable(fileDescription(game.exePath));
    if (game.name == folder && !description.empty() && isNamedLike(description, folder)) {
        game.name = description;
    }
    return game;
}

// Whether one of the exes is where Unreal Engine puts it, right below this folder.
bool isUnrealRoot(const std::vector<const Candidate*>& candidates, size_t above) {
    return std::ranges::any_of(candidates, [&](const Candidate* candidate) {
        const auto& folders = candidate->folders;
        return folders.size() == above + 3 && lower(folders[above + 1]) == L"binaries";
    });
}

// `candidates` are all those below the folder that `above` folders lead to.
void split(const std::vector<const Candidate*>& candidates, size_t above,
           const std::wstring& folderName, bool mayBeGame, std::vector<FoundGame>& found) {
    if (candidates.empty()) {
        return;
    }
    std::vector<std::pair<std::wstring, std::vector<const Candidate*>>> children;
    bool direct = false;
    for (const Candidate* const candidate : candidates) {
        if (candidate->folders.size() == above) {
            direct = direct || !isUnlikely(candidate->path.filename().native());
            continue;
        }
        const std::wstring& child = candidate->folders[above];
        if (children.empty() || children.back().first != child) {
            children.emplace_back(child, std::vector<const Candidate*>());
        }
        children.back().second.push_back(candidate);
    }
    const Candidate* const game = best(candidates, above, {folderName});
    const bool isGame =
        mayBeGame && game != nullptr &&
        (direct || children.empty() || isUnrealRoot(candidates, above) ||
         isNamedLike(game->path.stem().native(), folderName) ||
         // Only a game has such a folder. A collection has one for each game.
         std::ranges::any_of(children, [](const auto& child) { return isBin(child.first); }) ||
         std::ranges::all_of(children, [](const auto& child) { return isGeneric(child.first); }));
    if (isGame) {
        found.push_back(gameOf(*game, folderName));
    } else if (above < kGameDepth) {
        for (const auto& [name, below] : children) {
            split(below, above + 1, name, true, found);
        }
    }
}

void sortByName(std::vector<FoundGame>& games) {
    std::ranges::sort(games, [](const FoundGame& a, const FoundGame& b) {
        const int order = CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE,
                                          a.name.c_str(), -1, b.name.c_str(), -1, nullptr, nullptr,
                                          0);
        return order == CSTR_EQUAL ? PathLess()(a.exePath, b.exePath) : order == CSTR_LESS_THAN;
    });
}

void dropDoubles(std::vector<FoundGame>& games) {
    std::set<std::wstring, PathLess> known;
    std::erase_if(games, [&](const FoundGame& game) { return !known.insert(game.exePath).second; });
}

// Windows calls USB disks fixed too, so this asks the disk.
bool isExternal(wchar_t letter) {
    const std::wstring device = std::wstring(L"\\\\.\\") + letter + L":";
    // Without any access, so it needs no administrator.
    const HANDLE volume = CreateFileW(device.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_EXISTING, 0, nullptr);
    if (volume == INVALID_HANDLE_VALUE) {
        return false;
    }
    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;
    STORAGE_DEVICE_DESCRIPTOR disk{};
    DWORD size = 0;
    const bool known = DeviceIoControl(volume, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query),
                                       &disk, sizeof(disk), &size, nullptr) != 0;
    CloseHandle(volume);
    return known && (disk.BusType == BusTypeUsb || disk.BusType == BusType1394 ||
                     disk.BusType == BusTypeSd);
}

bool hasGameFolder(const fs::path& folder) {
    std::error_code error;
    for (fs::directory_iterator entry(folder, error), end; !error && entry != end;
         entry.increment(error)) {
        std::error_code ignored;
        // Xbox-appen gör den här även på diskar utan ett enda jävla spel.
        if (entry->is_directory(ignored) && lower(entry->path().filename().native()) != L"gamesave") {
            return true;
        }
    }
    return false;
}

bool isFile(const std::wstring& path) {
    std::error_code ignored;
    return !path.empty() && fs::is_regular_file(extendedPath(path), ignored);
}

}  // namespace

bool isNoGame(const std::wstring& exe) {
    const std::wstring name = lower(exe);
    return startsWithAny(name, {L"unins", L"vcredist", L"vc_redist", L"dxsetup", L"dxwebsetup",
                                L"dotnet", L"windowsdesktop-runtime", L"ndp4", L"ueprereq", L"start_protected_game",
                                L"easyanticheat", L"eaclauncher", L"beservice", L"curl.", L"gdb.",
                                L"ffmpeg", L"7z", L"steamcmd", L"steamservice"}) ||
           containsAny(name, {L"crashhandler", L"crashreport", L"crashpad", L"crashmailer",
                              L"crashsender", L"crash_", L"setup", L"installer", L"redist",
                              L"subprocess", L"cefprocess", L"webhelper", L"blizzarderror",
                              L"blizzardbrowser"});
}

std::optional<std::wstring> starterTarget(const std::wstring& exe) {
    // In its bootstrap program, Unreal Engine calls this one IDI_EXEC_FILE.
    constexpr int kExecFile = 201;
    const HMODULE file =
        LoadLibraryExW(extendedPath(exe).c_str(), nullptr,
                       LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (file == nullptr) {
        return std::nullopt;
    }
    std::wstring target;
    const HRSRC resource = FindResourceW(file, MAKEINTRESOURCEW(kExecFile), RT_RCDATA);
    const DWORD size = resource != nullptr ? SizeofResource(file, resource) : 0;
    if (const HGLOBAL loaded = size != 0 ? LoadResource(file, resource) : nullptr) {
        const auto* const text = static_cast<const wchar_t*>(LockResource(loaded));
        const size_t length = std::min<size_t>(size / sizeof(wchar_t), 1024);
        target.assign(text, wcsnlen(text, length));
    }
    FreeLibrary(file);
    // Other programs can have something else there. The real one is always below the starter.
    const fs::path relative = target;
    if (!lower(target).ends_with(L".exe") || relative.is_absolute() || relative.has_root_path() ||
        std::ranges::any_of(relative, [](const fs::path& part) { return part == L".."; })) {
        return std::nullopt;
    }
    return normalizeExePath((fs::path(exe).parent_path() / relative).native());
}

std::wstring realExe(const std::wstring& exe) {
    const std::optional<std::wstring> target = starterTarget(exe);
    return resolvedPath(target && isFile(*target) ? *target : exe);
}

std::optional<std::wstring> findGameExe(const fs::path& folder,
                                        const std::vector<std::wstring>& names,
                                        std::stop_token stop) {
    std::vector<Candidate> all;
    std::vector<std::wstring> below;
    collect(folder, below, kExeDepth, stop, all);
    std::vector<const Candidate*> candidates;
    for (const Candidate& candidate : all) {
        candidates.push_back(&candidate);
    }
    const Candidate* const game = best(candidates, 0, names);
    return game == nullptr || stop.stop_requested()
               ? std::nullopt
               : std::optional(normalizeExePath(realExe(game->path.native())));
}

std::vector<FoundGame> findGamesInFolder(const fs::path& folder, std::stop_token stop) {
    std::vector<FoundGame> games;
    if (folder.empty() || !folder.is_absolute()) {
        return games;
    }
    const fs::path root = normalizeExePath(folder.native());
    std::vector<Candidate> all;
    std::vector<std::wstring> below;
    collect(root, below, kGameDepth + kExeDepth, stop, all);
    std::vector<const Candidate*> candidates;
    std::set<std::wstring> folders;
    for (const Candidate& candidate : all) {
        candidates.push_back(&candidate);
        if (!candidate.folders.empty()) {
            folders.insert(candidate.folders.front());
        }
    }
    // A stray exe on top does not make one game of a whole collection.
    constexpr size_t kCollection = 3;
    split(candidates, 0, root.filename().native(),
          root.has_filename() && folders.size() < kCollection, games);
    if (stop.stop_requested()) {
        return {};
    }
    dropDoubles(games);
    sortByName(games);
    return games;
}

SteamGames findSteamGames(Steam& steam, std::stop_token stop) {
    SteamGames result;
    for (const SteamApp& app : steam.apps()) {
        const std::wstring folder = app.folder.filename().native();
        const std::wstring name = app.name.empty() ? folder : app.name;
        if (stop.stop_requested() || isSteamPart(app.appId, name)) {
            continue;
        }
        if (const auto exe = findGameExe(app.folder, {name, folder}, stop)) {
            result.installed.push_back({*exe, name, detectEngine(*exe)});
        }
    }
    for (const SteamShortcut& shortcut : steam.shortcuts()) {
        const std::wstring exe = normalizeExePath(shortcut.exe);
        if (isInWindowsFolder(exe)) {
            continue;
        }
        const std::wstring name =
            shortcut.name.empty() ? fs::path(exe).stem().native() : shortcut.name;
        if (!isFile(exe)) {
            result.missing.push_back(name);
            continue;
        }
        const std::wstring real = normalizeExePath(realExe(exe));
        result.added.push_back({real, name, detectEngine(real)});
    }
    dropDoubles(result.installed);
    dropDoubles(result.added);
    sortByName(result.installed);
    sortByName(result.added);
    return result;
}

std::vector<FoundGame> findGogGames(std::stop_token stop, HKEY root, const std::wstring& key) {
    std::vector<FoundGame> games;
    HKEY list = nullptr;
    // GOG skriver till delen för 32-bitarsprogram, som om det vore det jävla nittiotalet.
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_READ | KEY_WOW64_32KEY, &list) != ERROR_SUCCESS) {
        return games;
    }
    wchar_t id[256];
    for (DWORD i = 0; !stop.stop_requested(); ++i) {
        DWORD length = static_cast<DWORD>(std::size(id));
        if (RegEnumKeyExW(list, i, id, &length, nullptr, nullptr, nullptr, nullptr) !=
            ERROR_SUCCESS) {
            break;
        }
        const auto read = [&](const wchar_t* name) {
            wchar_t value[1024]{};
            DWORD size = sizeof(value);
            return RegGetValueW(list, id, name, RRF_RT_REG_SZ, nullptr, value, &size) ==
                           ERROR_SUCCESS
                       ? std::wstring(value)
                       : std::wstring();
        };
        const std::wstring name = read(L"gameName");
        const std::wstring exe = read(L"exe");
        if (name.empty() || !isFile(exe)) {
            continue;
        }
        std::optional<std::wstring> real = realExe(exe);
        if (isUnlikely(fs::path(*real).filename().native())) {
            real = findGameExe(read(L"path"), {name}, stop).value_or(*real);
        }
        games.push_back({normalizeExePath(*real), name, detectEngine(*real)});
    }
    RegCloseKey(list);
    dropDoubles(games);
    sortByName(games);
    return games;
}

void addFacts(FoundGame& game, Steam& steam) {
    game.inSteam = steam.find(game.exePath).match != SteamMatch::None;
    const std::wstring path = extendedPath(game.exePath);
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        game.isProtected = GetLastError() == ERROR_ACCESS_DENIED;
        return;
    }
    CloseHandle(file);
    DWORD type = 0;
    game.is32Bit = GetBinaryTypeW(path.c_str(), &type) && type == SCS_32BIT_BINARY;
}

std::vector<std::wstring> builtInDrives() {
    std::vector<std::wstring> drives;
    const DWORD present = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        const auto letter = static_cast<wchar_t>(L'A' + i);
        const std::wstring root = std::wstring(1, letter) + L":\\";
        if ((present & (1u << i)) != 0 && GetDriveTypeW(root.c_str()) == DRIVE_FIXED &&
            !isExternal(letter)) {
            drives.push_back(root);
        }
    }
    return drives;
}

std::vector<std::wstring> usualGameFolders(const std::vector<std::wstring>& roots) {
    std::vector<std::wstring> folders;
    std::set<std::wstring, PathLess> known;
    for (const std::wstring& root : roots) {
        for (const wchar_t* const name : {L"Games", L"XboxGames"}) {
            const std::wstring folder = resolvedPath(root + name);
            if (hasGameFolder(folder) && known.insert(folder).second) {
                folders.push_back(folder);
            }
        }
    }
    return folders;
}

std::optional<std::wstring> findMoved(const std::wstring& exe, std::span<const std::wstring> folders) {
    const std::filesystem::path old(exe);
    std::error_code error;
    if (!old.has_filename() || std::filesystem::exists(extendedPath(exe), error)) {
        return std::nullopt;
    }
    // Games that share only that are common in Steam, and if a drive is not there, nothing has moved.
    const bool byNameToo = std::filesystem::exists(old.root_path(), error) &&
                           FindStringOrdinal(FIND_FROMSTART, exe.c_str(), -1, L"\\steamapps\\common\\", -1,
                                             TRUE) < 0;
    const size_t least = byNameToo ? 1 : 2;
    std::set<std::filesystem::path> places(folders.begin(), folders.end());
    // Mostly only the folder of the game has another name, or is in another one beside it.
    for (std::filesystem::path left = old.parent_path(); left != left.parent_path();) {
        left = left.parent_path();
        if (std::filesystem::is_directory(left, error)) {
            places.insert(left);
            break;
        }
    }
    std::vector<std::filesystem::path> ends;
    for (std::filesystem::path at = old, end; at.has_filename(); at = at.parent_path()) {
        end = end.empty() ? at.filename() : at.filename() / end;
        ends.push_back(end);
    }
    std::set<std::wstring, PathLess> best;
    size_t most = 0;
    const auto look = [&](const std::filesystem::path& folder) {
        for (size_t same = ends.size(); same >= std::max(least, most); --same) {
            const std::filesystem::path file = folder / ends[same - 1];
            if (std::filesystem::is_regular_file(extendedPath(file.native()), error)) {
                if (same > most) {
                    best.clear();
                    most = same;
                }
                best.insert(file.native());
                return;
            }
        }
    };
    for (const std::filesystem::path& place : places) {
        look(place);
        for (std::filesystem::directory_iterator it(place, error), end; !error && it != end;
             it.increment(error)) {
            std::error_code ignored;
            if (it->is_directory(ignored)) {
                look(it->path());
            }
        }
    }
    // As a running game is known.
    return best.size() == 1 ? std::optional(realExe(*best.begin())) : std::nullopt;
}

}  // namespace gz
