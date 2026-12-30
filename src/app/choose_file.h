#pragma once

#include <windows.h>

#include <string>
#include <vector>

namespace gz {

enum class FileKind { Folders, Program, Picture };

// Lets the user choose folders, or one file, at first in `start`. Empty if they do not.
std::vector<std::wstring> chooseFile(HWND window, FileKind kind, const std::wstring& start);

}  // namespace gz
