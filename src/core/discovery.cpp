#include "core/discovery.h"

#include "core/engine.h"
#include "core/game_finder.h"
#include "core/game_path.h"

#include <dwmapi.h>

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <filesystem>
#include <iterator>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>

namespace gz {
namespace {

namespace fs = std::filesystem;

constexpr size_t kMaxPathLength = 32767;
constexpr std::wstring_view kSteamFolder = L"\\steamapps\\common\\";
constexpr std::wstring_view kStoreFolders[] = {kSteamFolder, L"\\Epic Games\\", L"\\GOG Games\\",
                                               L"\\XboxGames\\"};
constexpr std::wstring_view kEpicLauncherFolder = L"\\Epic Games\\Launcher\\";

// Empty if it cannot be read. GetLastError() then tells why.
std::wstring processExePath(HANDLE process) {
    std::wstring path(MAX_PATH, L'\0');
    for (;;) {
        DWORD length = static_cast<DWORD>(path.size());
        if (QueryFullProcessImageNameW(process, 0, path.data(), &length)) {
            path.resize(length);
            return path;
        }
        if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || path.size() > kMaxPathLength) {
            return {};
        }
        path.resize(std::min(path.size() * 2, kMaxPathLength + 1));
    }
}

struct ProcessPath {
    std::wstring path;
    DWORD error = 0;
};

ProcessPath processExePath(DWORD pid) {
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process == nullptr) {
        return {{}, GetLastError()};
    }
    ProcessPath result{processExePath(process), 0};
    if (result.path.empty()) {
        result.error = GetLastError();
    }
    CloseHandle(process);
    return result;
}

std::wstring windowTitle(HWND window) {
    std::wstring title(256, L'\0');
    for (;;) {
        // Unlike GetWindowText, never sends a message, not even to a window of this process.
        const int length =
            InternalGetWindowText(window, title.data(), static_cast<int>(title.size()));
        if (length <= 0) {
            return {};
        }
        // En titel som fyller hela bufferten kan ha blivit avhuggen, den stackarn.
        if (static_cast<size_t>(length) + 1 < title.size()) {
            title.resize(static_cast<size_t>(length));
            return title;
        }
        title.resize(title.size() * 2);
    }
}

// Why a visible window is not the main window of an app. Empty if it is one.
std::optional<SkipReason> skipReason(HWND window, const std::wstring& title) {
    if (GetWindow(window, GW_OWNER) != nullptr) {
        return SkipReason::Owned;
    }
    if ((GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0) {
        return SkipReason::ToolWindow;
    }
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
        cloaked != 0) {
        return SkipReason::Cloaked;
    }
    return title.empty() ? std::optional(SkipReason::NoTitle) : std::nullopt;
}

struct Enumeration {
    WindowScan scan;
    std::map<DWORD, ProcessPath> processes;
};

BOOL CALLBACK addWindow(HWND window, LPARAM data) {
    if (!IsWindowVisible(window)) {
        return TRUE;
    }
    auto& [scan, processes] = *reinterpret_cast<Enumeration*>(data);
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    auto known = processes.find(pid);
    if (known == processes.end()) {
        known = processes.emplace(pid, processExePath(pid)).first;
    }
    const auto& [path, error] = known->second;
    std::wstring title = windowTitle(window);
    if (path.empty()) {
        scan.skipped.push_back({pid, {}, SkipReason::NoProcess, error});
    } else if (const auto reason = skipReason(window, title)) {
        scan.skipped.push_back({pid, path, *reason, 0});
    } else {
        scan.windows.push_back({window, pid, path, std::move(title)});
    }
    return TRUE;
}

std::wstring windowsFolder() {
    wchar_t buffer[MAX_PATH];
    const UINT length = GetSystemWindowsDirectoryW(buffer, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        return {};
    }
    std::wstring folder(buffer, length);
    if (folder.back() != L'\\') {
        folder += L'\\';
    }
    return folder;
}

// Where `part` starts in `path`, or -1. Letter case is ignored, as in sameGame().
int findIn(std::wstring_view path, std::wstring_view part, DWORD how) {
    return FindStringOrdinal(how, path.data(), static_cast<int>(path.size()), part.data(),
                             static_cast<int>(part.size()), TRUE);
}

bool isInStoreFolder(const std::wstring& path) {
    return std::ranges::any_of(kStoreFolders, [&](std::wstring_view folder) {
        return findIn(path, folder, FIND_FROMSTART) >= 0;
    });
}

// The folder after `steamapps\common`. Empty if there is none.
std::wstring steamGameFolder(const std::wstring& path) {
    const int found = findIn(path, kSteamFolder, FIND_FROMSTART);
    if (found < 0) {
        return {};
    }
    const size_t start = static_cast<size_t>(found) + kSteamFolder.size();
    const size_t end = path.find(L'\\', start);
    return end == std::wstring::npos ? std::wstring() : path.substr(start, end - start);
}

std::wstring trimmed(std::wstring_view text) {
    const auto isSpace = [](wchar_t c) { return c == L'\x00A0' || std::iswspace(c) != 0; };
    const auto first = std::find_if_not(text.begin(), text.end(), isSpace);
    const auto last = std::find_if_not(text.rbegin(), std::make_reverse_iterator(first), isSpace);
    return std::wstring(first, last.base());
}

}  // namespace

std::wstring fileDescription(const std::wstring& path) {
    const std::wstring file = extendedPath(path);
    const DWORD size = GetFileVersionInfoSizeW(file.c_str(), nullptr);
    if (size == 0) {
        return {};
    }
    std::vector<BYTE> info(size);
    if (!GetFileVersionInfoW(file.c_str(), 0, size, info.data())) {
        return {};
    }

    struct Language {
        WORD language;
        WORD codePage;
    };
    std::vector<Language> languages;
    void* value = nullptr;
    UINT length = 0;
    if (VerQueryValueW(info.data(), L"\\VarFileInfo\\Translation", &value, &length)) {
        const Language* const listed = static_cast<const Language*>(value);
        languages.assign(listed, listed + length / sizeof(Language));
    }
    // Some files list no language, or a wrong one. Their text is mostly in English.
    languages.push_back({0x0409, 1200});
    languages.push_back({0x0409, 1252});

    for (const Language& entry : languages) {
        wchar_t key[64];
        swprintf_s(key, L"\\StringFileInfo\\%04x%04x\\FileDescription", entry.language,
                   entry.codePage);
        if (VerQueryValueW(info.data(), key, &value, &length) && length > 0) {
            const wchar_t* const text = static_cast<const wchar_t*>(value);
            std::wstring description = trimmed({text, wcsnlen(text, length)});
            if (!description.empty()) {
                return description;
            }
        }
    }
    return {};
}

std::wstring gameName(const std::wstring& path) {
    std::wstring name = steamGameFolder(path);
    if (name.empty()) {
        name = fileDescription(path);
    }
    if (name.empty()) {
        name = fs::path(path).stem().wstring();
    }
    return name;
}

std::vector<WindowInfo> enumerateAppWindows() {
    return scanWindows().windows;
}

WindowScan scanWindows() {
    Enumeration enumeration;
    EnumWindows(addWindow, reinterpret_cast<LPARAM>(&enumeration));
    return std::move(enumeration.scan);
}

bool isInWindowsFolder(const std::wstring& path) {
    static const std::wstring folder = windowsFolder();
    return !folder.empty() && findIn(path, folder, FIND_STARTSWITH) == 0;
}

bool PathLess::operator()(const std::wstring& a, const std::wstring& b) const {
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                static_cast<int>(b.size()), TRUE) == CSTR_LESS_THAN;
}

std::vector<RunningGame> Discovery::select(const std::vector<WindowInfo>& windows,
                                           const std::vector<GameProfile>& saved, bool showAll,
                                           const std::vector<std::wstring>& gamesFolders) {
    std::set<std::wstring, PathLess> savedPaths;
    for (const GameProfile& game : saved) {
        savedPaths.insert(normalizeExePath(game.exePath));
    }
    const std::wstring thisApp = normalizeExePath(processExePath(GetCurrentProcess()));

    std::vector<RunningGame> games;
    decisions_.clear();
    std::map<std::wstring, size_t, PathLess> seen;
    for (const WindowInfo& window : windows) {
        const std::wstring path = normalizeExePath(window.exePath);
        if (path.empty()) {
            continue;
        }
        const auto [known, isNew] = seen.emplace(path, decisions_.size());
        if (!isNew) {
            std::vector<DWORD>& pids = decisions_[known->second].pids;
            if (const auto place = std::ranges::lower_bound(pids, window.pid);
                place == pids.end() || *place != window.pid) {
                pids.insert(place, window.pid);
            }
            continue;
        }
        Decision& decision = decisions_.emplace_back(Decision{path, {window.pid}});
        if (sameGame(path, thisApp)) {
            decision.reason = Reason::ThisApp;
            continue;
        }
        if (isInWindowsFolder(path)) {
            decision.reason = Reason::WindowsFolder;
            continue;
        }

        App missing;
        App* app = &missing;
        if (const auto remembered = apps_.find(path); remembered != apps_.end()) {
            app = &remembered->second;
        } else if (std::error_code ignored; fs::is_regular_file(extendedPath(path), ignored)) {
            // Only remembered if there is a file, which may otherwise appear later.
            app = &apps_.emplace(path, App{detectEngine(path), std::nullopt}).first->second;
        }

        if (app != &missing) {
            decision.engine = app->engine;
        }

        // Ordinary apps use SDL2 too.
        const bool gameEngine = app->engine != Engine::Unknown && app->engine != Engine::Sdl2;
        // The Epic launcher is in a store folder and made with a game engine, but is not a game.
        const bool launcher = findIn(path, kEpicLauncherFolder, FIND_FROMSTART) >= 0;
        if (gameEngine && !launcher) {
            decision.reason = Reason::GameEngine;
        } else if (isInStoreFolder(path) && !launcher) {
            decision.reason = Reason::StoreFolder;
        } else if (!launcher && !isNoGame(fs::path(path).filename().native()) &&
                   std::ranges::any_of(gamesFolders, [&](const std::wstring& folder) {
                       return isInFolder(path, folder);
                   })) {
            decision.reason = Reason::GamesFolder;
        } else if (savedPaths.contains(path)) {
            decision.reason = Reason::Saved;
        } else if (showAll) {
            decision.reason = Reason::ShowAll;
        } else {
            decision.reason = launcher ? Reason::EpicLauncher : Reason::NoSignOfGame;
            continue;
        }
        if (!app->name) {
            app->name = gameName(path);
        }
        games.push_back({path, *app->name, app->engine, window.pid, window.hwnd});
    }
    return games;
}

const RunningGame* findRunning(const std::vector<RunningGame>& games, std::wstring_view exePath) {
    const auto found = std::ranges::find_if(
        games, [&](const RunningGame& game) { return sameGame(game.exePath, exePath); });
    return found == games.end() ? nullptr : &*found;
}

}  // namespace gz
