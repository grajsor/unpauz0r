#pragma once

#include <filesystem>

namespace gz {

// Starts the log of this process beside its exe, or in `dataDir` if that is not possible, and logs
// what this process is and runs on. Also logs crashes from now on. Without a log the app works the
// same.
void startLog(const std::filesystem::path& dataDir) noexcept;

}  // namespace gz
