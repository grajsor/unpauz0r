#pragma once

#include "app/autostart.h"
#include "core/scaling.h"

#include <filesystem>
#include <vector>

namespace gz {

// `Program Files` and the one for 32 bits, where only an administrator can write.
std::vector<std::filesystem::path> programFolders();

// Beside the exe, or in the data folder if the exe is in one of `programFolders`.
std::filesystem::path logFolder(const std::filesystem::path& exe,
                                const std::vector<std::filesystem::path>& programFolders,
                                const std::filesystem::path& dataDir);

// Takes away the entry only if it starts `exe`. Another copy of unpauz0r keeps its own. Returns 0 or
// a Windows error.
DWORD removeAutostart(AutostartEntry& entry, const std::wstring& exe);

// Takes back the scaling flags that unpauz0r has set, and deletes its files in the data folder, and
// the folder if nothing else is in it. False if something was left. unpauz0r must not be running, and
// the log must be closed.
bool forgetEverything(const std::filesystem::path& dataDir, CompatFlags& flags);

// The app was called gamez0r up to version 0.7.2. Moves its data to `current`, all or nothing, and
// returns the folder to use. That is `old` while it cannot be moved, such as when the old app runs.
std::filesystem::path adoptOldData(const std::filesystem::path& old,
                                   const std::filesystem::path& current, bool oldRuns);

}  // namespace gz
