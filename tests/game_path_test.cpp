#include "core/game_path.h"

#include <doctest/doctest.h>

#include <string>

using gz::extendedPath;
using gz::normalizeExePath;
using gz::sameGame;

namespace {

std::wstring makePath400() {
    std::wstring path = L"C:\\Games";
    while (path.size() < 300) {
        path += L"\\" + std::wstring(50, L'd');
    }
    path += L"\\";
    const std::wstring extension = L".exe";
    path += std::wstring(400 - path.size() - extension.size(), L'g') + extension;
    return path;
}

}  // namespace

TEST_CASE("same game: case and slashes are ignored") {
    CHECK(sameGame(L"C:\\Games\\A\\a.exe", L"c:/games/a/A.EXE"));
    CHECK(sameGame(L"C:\\Spel\\Åäö\\a.exe", L"C:\\spel\\ÅÄÖ\\a.exe"));
}

TEST_CASE("same game: prefix and dot segments are ignored") {
    CHECK(sameGame(L"\\\\?\\C:\\Games\\a.exe", L"C:\\Games\\x\\..\\a.exe"));
}

TEST_CASE("same game: another drive is another game") {
    CHECK_FALSE(sameGame(L"C:\\Games\\a.exe", L"D:\\Games\\a.exe"));
}

TEST_CASE("same game: another folder is another game") {
    CHECK_FALSE(sameGame(L"C:\\Games\\A\\game.exe", L"C:\\Games\\B\\game.exe"));
}

TEST_CASE("normalize: resolves segments and keeps case") {
    CHECK(normalizeExePath(L"C:/Games/./X/../MyGame.exe") == L"C:\\Games\\MyGame.exe");
    CHECK(normalizeExePath(L"") == L"");
}

TEST_CASE("normalize: paths over 260 characters are kept whole") {
    const std::wstring longPath400 = makePath400();
    REQUIRE(longPath400.size() == 400);
    CHECK(normalizeExePath(longPath400) == longPath400);
    CHECK(normalizeExePath(L"\\\\?\\" + longPath400) == longPath400);
}

TEST_CASE("normalize: extended UNC paths become ordinary UNC paths") {
    CHECK(normalizeExePath(L"\\\\?\\UNC\\server\\share\\Games\\a.exe") ==
          L"\\\\server\\share\\Games\\a.exe");
    CHECK(sameGame(L"\\\\?\\unc\\server\\share\\a.exe", L"\\\\SERVER\\share\\a.exe"));
}

TEST_CASE("normalize: a prefix without a drive or share form is kept") {
    const std::wstring volumePath =
        L"\\\\?\\Volume{01234567-89ab-cdef-0123-456789abcdef}\\Games\\a.exe";
    CHECK(normalizeExePath(volumePath) == volumePath);
    // Without the prefix these would depend on the current folder.
    CHECK(normalizeExePath(L"\\\\?\\C:") == L"\\\\?\\C:");
    CHECK(normalizeExePath(L"\\\\?\\C:foo.exe") == L"\\\\?\\C:foo.exe");
}

TEST_CASE("extended: drive and share paths get their prefix") {
    CHECK(extendedPath(L"C:/Games/./X/../a.exe") == L"\\\\?\\C:\\Games\\a.exe");
    CHECK(extendedPath(L"\\\\server\\share\\a.exe") == L"\\\\?\\UNC\\server\\share\\a.exe");
    const std::wstring longPath400 = makePath400();
    CHECK(extendedPath(longPath400) == L"\\\\?\\" + longPath400);
}

TEST_CASE("extended: prefixed, device and empty paths are left alone") {
    const std::wstring paths[] = {L"\\\\?\\C:\\Foo.\\a.exe", L"\\\\?\\UNC\\server\\share\\a.exe",
                                  L"\\\\.\\pipe\\x", L""};
    for (const std::wstring& path : paths) {
        CHECK(extendedPath(path) == path);
    }
}

TEST_CASE("in folder: at any depth, with whole names only") {
    using gz::isInFolder;
    CHECK(isInFolder(L"D:\\Games\\A\\a.exe", L"D:\\Games\\A"));
    CHECK(isInFolder(L"D:\\Games\\A\\bin\\a.exe", L"d:/games/a/"));
    CHECK(isInFolder(L"D:\\Spel\\Åäö\\a.exe", L"D:\\spel\\ÅÄÖ"));
    CHECK_FALSE(isInFolder(L"D:\\Games\\A 2\\a.exe", L"D:\\Games\\A"));
    CHECK_FALSE(isInFolder(L"D:\\Games\\a.exe", L"D:\\Games\\A"));
    CHECK_FALSE(isInFolder(L"D:\\Games\\A", L"D:\\Games\\A"));
    CHECK_FALSE(isInFolder(L"D:\\a.exe", L"D:\\"));
    CHECK_FALSE(isInFolder(L"D:\\a.exe", L""));
}
