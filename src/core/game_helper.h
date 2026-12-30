#pragma once

#include <windows.h>

#include <filesystem>
#include <string>

namespace gz {

// The helper that keeps one game believing that it is in front. See src/helper.
class GameHelper {
public:
    GameHelper() = default;
    ~GameHelper() { stop(); }
    GameHelper(const GameHelper&) = delete;
    GameHelper& operator=(const GameHelper&) = delete;

    // Loads it into the game. Does not wait for the game, see works(). Returns 0 or a Windows error,
    // such as ERROR_EXE_MACHINE_TYPE_MISMATCH for a 32-bit game.
    DWORD start(HWND window, const std::filesystem::path& file, bool believe);
    // If not, the game gets the messages of Windows, and what was held back before. Has no effect
    // until works(), so keep calling it.
    void believe(bool inFront);
    void stop();

    HWND window() const { return window_; }
    bool works() const;
    std::wstring found() const;

private:
    HWND window_ = nullptr;
    HHOOK hook_ = nullptr;
    HMODULE module_ = nullptr;
    bool believe_ = false;
};

std::filesystem::path helperFile();

}  // namespace gz
