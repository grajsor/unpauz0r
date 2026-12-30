#include "app/maintenance.h"

#include "app/game_actions.h"

#include "core/data_file.h"
#include "core/game_path.h"
#include "core/log.h"
#include "core/store.h"

#include <shlobj.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <system_error>

namespace gz {
namespace {

namespace fs = std::filesystem;

bool isInside(const fs::path& file, const fs::path& folder) {
    const std::wstring& name = file.native();
    const std::wstring start = (folder / L"").native();
    return name.size() > start.size() &&
           CompareStringOrdinal(name.c_str(), static_cast<int>(start.size()), start.c_str(),
                                static_cast<int>(start.size()), TRUE) == CSTR_EQUAL;
}

bool isOurs(const std::wstring& name) {
    constexpr std::wstring_view kNames[] = {L"games.json", L"settings.json", L"restore.json",
                                            L"debug.log", L"debug.old.log"};
    return std::ranges::any_of(kNames, [&](std::wstring_view ours) {
        return name == ours || name == std::wstring(ours) + L".tmp" ||
               name.starts_with(std::wstring(ours) + L".corrupt-");
    });
}

}  // namespace

std::vector<fs::path> programFolders() {
    std::vector<fs::path> folders;
    for (const KNOWNFOLDERID& id : {FOLDERID_ProgramFiles, FOLDERID_ProgramFilesX86}) {
        PWSTR folder = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &folder))) {
            folders.emplace_back(folder);
        }
        CoTaskMemFree(folder);
    }
    return folders;
}

fs::path logFolder(const fs::path& exe, const std::vector<fs::path>& programFolders,
                   const fs::path& dataDir) {
    const bool installed = std::ranges::any_of(
        programFolders, [&](const fs::path& folder) { return isInside(exe, folder); });
    return installed ? dataDir : exe.parent_path();
}

DWORD removeAutostart(AutostartEntry& entry, const std::wstring& exe) {
    return entry.current(exe) == Autostart::Off ? 0 : entry.apply(Autostart::Off, exe);
}

bool forgetEverything(const fs::path& dataDir, CompatFlags& flags) {
    if (dataDir.empty()) {
        return true;
    }
    bool done = true;
    {
        Store store(dataDir);
        store.load();
        for (const GameProfile& game : store.games()) {
            if (game.options.scalingFlagAdded && flags.remove(game.exePath) != 0) {
                done = false;
            }
        }
    }
    const fs::path folder = extendedPath(dataDir.native());
    std::error_code error;
    std::vector<fs::path> files;
    for (fs::directory_iterator entry(folder, error); !error && entry != fs::directory_iterator();
         entry.increment(error)) {
        if (isOurs(entry->path().filename().native())) {
            files.push_back(entry->path());
        }
    }
    for (const fs::path& file : files) {
        std::error_code failed;
        fs::remove(file, failed);
        done = done && !failed;
    }
    if (const fs::path pictures = picturesIn(folder); isOwnFolder(pictures)) {
        std::vector<fs::path> own;
        for (fs::directory_iterator entry(pictures, error), end; !error && entry != end;
             entry.increment(error)) {
            if (!pictureFile(pictures, entry->path().filename().native()).empty()) {
                own.push_back(entry->path());
            }
        }
        for (const fs::path& file : own) {
            std::error_code failed;
            fs::remove(file, failed);
            done = done && !failed;
        }
        fs::remove(pictures, error);
    }
    fs::remove(folder, error);  // Går åt helvete om någon har lagt något eget där, och det är meningen.
    return done;
}

fs::path adoptOldData(const fs::path& old, const fs::path& current, bool oldRuns) {
    const std::wstring from = extendedPath(old.native());
    const std::wstring to = extendedPath(current.native());
    std::error_code ignored;
    if (old.empty() || current.empty() || !fs::is_directory(from, ignored)) {
        return current;
    }
    RemoveDirectoryW(to.c_str());
    if (fs::exists(to, ignored)) {
        return current;
    }
    return !oldRuns && MoveFileExW(from.c_str(), to.c_str(), 0) ? current : old;
}

}  // namespace gz
