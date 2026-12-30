#pragma once

#include <windows.h>

#include <filesystem>

namespace gz {

// Opens the folder with this file in it chosen. By the Explorer that runs, so not as administrator.
HRESULT showInExplorer(const std::filesystem::path& file);

// Whether this program is where only administrators can change files.
bool isInProgramFiles();

}  // namespace gz
