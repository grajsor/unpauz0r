#pragma once

#include <doctest/doctest.h>
#include <windows.h>

#include <filesystem>
#include <string>
#include <system_error>

// Lets a test use an absolute path over 260 characters. Written out here rather than taken from
// the app, so that a fault there cannot hide itself.
inline std::filesystem::path longPath(const std::filesystem::path& path) {
    return L"\\\\?\\" + path.native();
}

// A fresh folder, removed again at the end of the test. All of them are in `unpauz0r` in the folder for
// temporary files, which can be excluded in a virus scanner: some tests do what looks like malware.
class TempDir {
public:
    TempDir() {
        static int counter = 0;
        const std::filesystem::path all = std::filesystem::temp_directory_path() / L"unpauz0r";
        std::filesystem::create_directory(all);
        path_ = all / (L"test-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                       std::to_wstring(GetTickCount64()) + L"-" + std::to_wstring(++counter));
        REQUIRE(std::filesystem::create_directory(path_));
    }
    ~TempDir() {
        std::error_code ignored;
        std::filesystem::remove_all(longPath(path_), ignored);
    }
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
};
