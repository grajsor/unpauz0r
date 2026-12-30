#pragma once

#include "core/store.h"

#include <filesystem>

namespace gz {

// Tells the engine from the files around an executable, given by its full path. Only reads, and
// never throws. Unknown if the executable is missing or cannot be looked at.
Engine detectEngine(const std::filesystem::path& exe);

}  // namespace gz
