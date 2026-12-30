#include "app/icons.h"

#include "temp_dir.h"
#include "ui/picture.h"

#include <doctest/doctest.h>

#include <atomic>
#include <chrono>
#include <fstream>
#include <thread>

using namespace std::chrono_literals;

TEST_CASE("icons: come later and are kept") {
    std::atomic<int> news = 0;
    gz::Icons icons([&news] { ++news; });
    wchar_t folder[MAX_PATH]{};
    GetSystemDirectoryW(folder, MAX_PATH);
    const std::wstring exe = std::wstring(folder) + L"\\cmd.exe";

    const auto start = std::chrono::steady_clock::now();
    const HICON general = icons.get(exe, 16);
    CHECK(std::chrono::steady_clock::now() - start < 50ms);
    CHECK(general != nullptr);
    for (int i = 0; i < 300 && news == 0; ++i) {
        std::this_thread::sleep_for(10ms);
    }
    CHECK(news == 1);
    const HICON own = icons.get(exe, 16);
    CHECK(own != general);
    CHECK(icons.get(exe, 16) == own);
}

TEST_CASE("icons: a file without one keeps the general one") {
    TempDir dir;
    const std::filesystem::path file = dir.path() / L"game.exe";
    std::ofstream(file) << "no exe at all";
    std::atomic<int> news = 0;
    gz::Icons icons([&news] { ++news; });
    const HICON general = icons.get(file.native(), 32);
    icons.get(L"C:\\no\\such\\file.exe", 32);
    // A later one tells that both have been looked at.
    wchar_t folder[MAX_PATH]{};
    GetSystemDirectoryW(folder, MAX_PATH);
    icons.get(std::wstring(folder) + L"\\cmd.exe", 32);
    for (int i = 0; i < 300 && news < 3; ++i) {
        std::this_thread::sleep_for(10ms);
    }
    CHECK(news == 3);
    CHECK(icons.get(file.native(), 32) == general);
}

TEST_CASE("icons: one that is still read can be told from one that is not there") {
    std::atomic<int> news = 0;
    gz::Icons icons([&news] { ++news; });
    wchar_t folder[MAX_PATH]{};
    GetSystemDirectoryW(folder, MAX_PATH);
    const std::wstring exe = std::wstring(folder) + L"\\cmd.exe";
    const std::wstring none = L"C:\\no\\such\\file.exe";
    CHECK(icons.find(exe, 24) == nullptr);
    CHECK(icons.find(none, 24) == nullptr);
    for (int i = 0; i < 300 && news < 2; ++i) {
        std::this_thread::sleep_for(10ms);
    }
    CHECK(news == 2);
    CHECK(icons.find(exe, 24) != nullptr);
    CHECK(icons.find(exe, 24) == icons.get(exe, 24));
    CHECK(icons.find(none, 24) == LoadIconW(nullptr, IDI_APPLICATION));
}

TEST_CASE("icons: a picture comes before the icon of the file, if it can be read") {
    TempDir dir;
    std::ofstream(dir.path() / L"bad.png") << "no picture at all";
    wchar_t folder[MAX_PATH]{};
    GetSystemDirectoryW(folder, MAX_PATH);
    const std::wstring exe = std::wstring(folder) + L"\\cmd.exe";
    const std::wstring good = (dir.path() / L"good.png").native();
    REQUIRE(gz::copyAsPicture(exe, good));
    std::atomic<int> news = 0;
    gz::Icons icons([&news] { ++news; });
    const auto get = [&](const std::wstring& file, const std::wstring& picture) {
        const int before = news;
        icons.find(file, 24, picture);
        for (int i = 0; i < 300 && news == before; ++i) {
            std::this_thread::sleep_for(10ms);
        }
        return icons.find(file, 24, picture);
    };
    const HICON general = LoadIconW(nullptr, IDI_APPLICATION);
    CHECK(get(L"C:\\no\\such.exe", L"") == general);
    CHECK(get(L"C:\\no\\such.exe", good) != general);
    CHECK(get(L"C:\\no\\such.exe", good + L"?17") != general);  // With a version.
    CHECK(get(exe, (dir.path() / L"bad.png").native()) != general);  // The icon of the file then.
}
