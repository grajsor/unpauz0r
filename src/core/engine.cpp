#include "core/engine.h"

#include "core/game_path.h"

#include <windows.h>

#include <cstring>
#include <cwchar>
#include <string>
#include <string_view>
#include <system_error>

namespace gz {
namespace {

namespace fs = std::filesystem;

bool isFile(const fs::path& path) {
    std::error_code ignored;
    return fs::is_regular_file(path, ignored);
}

bool isFolder(const fs::path& path) {
    std::error_code ignored;
    return fs::is_directory(path, ignored);
}

bool isNamed(const fs::path& path, const wchar_t* name) {
    return _wcsicmp(path.filename().c_str(), name) == 0;
}

bool isUnreal(const fs::path& exe) {
    const std::wstring name = exe.filename().wstring();
    // The second one is for games from the Xbox app.
    for (const std::wstring_view suffix : {L"-Win64-Shipping.exe", L"-WinGDK-Shipping.exe"}) {
        if (name.size() >= suffix.size() &&
            _wcsicmp(name.c_str() + name.size() - suffix.size(), suffix.data()) == 0) {
            return true;
        }
    }
    // <root>\<project>\Binaries\Win64\<exe>
    const fs::path platform = exe.parent_path();
    const fs::path binaries = platform.parent_path();
    const fs::path project = binaries.parent_path();
    return (isNamed(platform, L"Win64") || isNamed(platform, L"WinGDK")) && isNamed(binaries, L"Binaries") &&
           project.has_filename() && isFolder(project.parent_path() / L"Engine" / L"Binaries");
}

// Godot can append the game's data to the exe, which then ends with this mark.
bool endsWithGodotMark(const fs::path& exe) {
    // Shares everything, as the game may be running.
    const HANDLE file = CreateFileW(exe.c_str(), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    char mark[4];
    LARGE_INTEGER offset;
    offset.QuadPart = -static_cast<LONGLONG>(sizeof(mark));
    DWORD count = 0;
    // Moving to before the start of a shorter file fails.
    const bool read = SetFilePointerEx(file, offset, nullptr, FILE_END) &&
                      ReadFile(file, mark, sizeof(mark), &count, nullptr) && count == sizeof(mark);
    CloseHandle(file);
    return read && std::memcmp(mark, "GDPC", sizeof(mark)) == 0;
}

}  // namespace

Engine detectEngine(const fs::path& exePath) {
    const fs::path exe = extendedPath(exePath.native());
    if (!isFile(exe)) {
        return Engine::Unknown;
    }
    const fs::path dir = exe.parent_path();
    const std::wstring stem = exe.stem().wstring();

    // The first match wins. The order matters: Source games also ship SDL2.dll.
    if (isUnreal(exe)) {
        return Engine::Unreal;
    }
    if (isFile(dir / L"UnityPlayer.dll") || isFolder(dir / (stem + L"_Data"))) {
        return Engine::Unity;
    }
    if (isFile(dir / L"engine2.dll")) {
        return Engine::Source2;
    }
    if (isFile(dir / L"engine.dll") || isFile(dir / L"bin" / L"engine.dll")) {
        return Engine::Source;
    }
    if (isFile(dir / (stem + L".pck")) || endsWithGodotMark(exe)) {
        return Engine::Godot;
    }
    if (isFile(dir / L"SDL2.dll")) {
        return Engine::Sdl2;
    }
    return Engine::Unknown;
}

}  // namespace gz
