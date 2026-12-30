#include "core/game_path.h"

#include <windows.h>

#include <algorithm>
#include <utility>

namespace gz {
namespace {

constexpr std::wstring_view kPrefix = L"\\\\?\\";
constexpr std::wstring_view kUncPrefix = L"\\\\?\\UNC\\";

bool equalIgnoringCase(std::wstring_view a, std::wstring_view b) {
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

// `C:\...`, but not `C:` or `C:name`, which depend on the current folder.
bool startsWithDriveRoot(std::wstring_view path) {
    return path.size() > 2 && path[1] == L':' && path[2] == L'\\';
}

// Expects backslashes. A prefix with neither a drive nor a share after it, such as
// `\\?\Volume{...}`, stays: the rest would not be an absolute path.
std::wstring stripExtendedPrefix(std::wstring path) {
    if (equalIgnoringCase(std::wstring_view(path).substr(0, kUncPrefix.size()), kUncPrefix)) {
        return L"\\\\" + path.substr(kUncPrefix.size());
    }
    if (path.starts_with(kPrefix) &&
        startsWithDriveRoot(std::wstring_view(path).substr(kPrefix.size()))) {
        return path.substr(kPrefix.size());
    }
    return path;
}

}  // namespace

std::wstring normalizeExePath(std::wstring_view path) {
    std::wstring input(path);
    std::replace(input.begin(), input.end(), L'/', L'\\');
    input = stripExtendedPrefix(std::move(input));

    // Purely textual: the file does not have to exist. Not limited to MAX_PATH.
    std::wstring full(MAX_PATH, L'\0');
    for (;;) {
        const DWORD length = GetFullPathNameW(input.c_str(), static_cast<DWORD>(full.size()),
                                              full.data(), nullptr);
        if (length == 0) {
            return input;
        }
        const bool fits = length < full.size();
        full.resize(length);
        if (fits) {
            return full;
        }
    }
}

std::wstring extendedPath(std::wstring_view path) {
    if (path.starts_with(kPrefix)) {
        return std::wstring(path);
    }
    // Windows takes a prefixed path literally, so it has to be normalized first.
    std::wstring full = normalizeExePath(path);
    if (startsWithDriveRoot(full)) {
        return std::wstring(kPrefix) + full;
    }
    if (full.starts_with(L"\\\\") && !full.starts_with(kPrefix) &&
        !full.starts_with(L"\\\\.\\")) {
        return std::wstring(kUncPrefix) + full.substr(2);
    }
    return full;
}

std::wstring resolvedPath(const std::wstring& path) {
    const HANDLE file = CreateFileW(extendedPath(path).c_str(), 0,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return path;
    }
    std::wstring real(32768, L'\0');
    const DWORD size = GetFinalPathNameByHandleW(file, real.data(),
                                                 static_cast<DWORD>(real.size()), VOLUME_NAME_DOS);
    CloseHandle(file);
    real.resize(size < real.size() ? size : 0);
    real = real.empty() ? real : normalizeExePath(real);
    return real.size() > 2 && real[1] == L':' ? real : path;
}

bool sameGame(std::wstring_view a, std::wstring_view b) {
    return equalIgnoringCase(normalizeExePath(a), normalizeExePath(b));
}

bool isInFolder(std::wstring_view file, std::wstring_view folder) {
    if (folder.empty()) {
        return false;
    }
    const std::wstring path = normalizeExePath(file);
    std::wstring start = normalizeExePath(folder);
    if (start.ends_with(L':') || start.ends_with(L":\\")) {
        return false;
    }
    if (!start.ends_with(L'\\')) {
        start += L'\\';
    }
    return path.size() > start.size() &&
           CompareStringOrdinal(path.c_str(), static_cast<int>(start.size()), start.c_str(),
                                static_cast<int>(start.size()), TRUE) == CSTR_EQUAL;
}

}  // namespace gz
