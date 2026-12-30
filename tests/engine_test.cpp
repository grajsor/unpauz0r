#include "core/engine.h"

#include "temp_dir.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

using gz::detectEngine;
using gz::Engine;

namespace fs = std::filesystem;

namespace {

class GameDir : public TempDir {
public:
    fs::path file(std::wstring_view relative, std::string_view bytes = "fake") const {
        const fs::path full = path() / relative;
        fs::create_directories(longPath(full.parent_path()));
        std::ofstream out(longPath(full), std::ios::binary);
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        REQUIRE(out.good());
        return full;
    }

    void folder(std::wstring_view relative) const {
        REQUIRE(fs::create_directories(longPath(path() / relative)));
    }
};

}  // namespace

TEST_CASE("Unreal by shipping name") {
    const GameDir dir;
    CHECK(detectEngine(dir.file(L"Game-Win64-Shipping.exe")) == Engine::Unreal);
    CHECK(detectEngine(dir.file(L"other-WIN64-shipping.EXE")) == Engine::Unreal);
    CHECK(detectEngine(dir.file(L"Game-Win64-Shipping-old.exe")) == Engine::Unknown);
}

TEST_CASE("Unreal by folder layout") {
    const GameDir dir;
    const fs::path exe = dir.file(L"Project\\Binaries\\Win64\\Game.exe");
    CHECK(detectEngine(exe) == Engine::Unknown);
    dir.folder(L"Engine");
    CHECK(detectEngine(exe) == Engine::Unknown);

    dir.folder(L"Engine\\Binaries");
    CHECK(detectEngine(exe) == Engine::Unreal);
    CHECK(detectEngine(dir.file(L"Second\\binaries\\WIN64\\Game.exe")) == Engine::Unreal);
    CHECK(detectEngine(dir.file(L"Project\\Binaries\\Win32\\Game.exe")) == Engine::Unknown);
    CHECK(detectEngine(dir.file(L"Project\\Other\\Win64\\Game.exe")) == Engine::Unknown);
}

TEST_CASE("Unity by UnityPlayer.dll") {
    const GameDir dir;
    dir.file(L"unityplayer.DLL");
    CHECK(detectEngine(dir.file(L"Game.exe")) == Engine::Unity);
}

TEST_CASE("Unity by data folder") {
    const GameDir dir;
    dir.folder(L"My Game v1.2_Data");
    CHECK(detectEngine(dir.file(L"My Game v1.2.exe")) == Engine::Unity);
    CHECK(detectEngine(dir.file(L"Other.exe")) == Engine::Unknown);
}

TEST_CASE("Source2 by engine2.dll") {
    const GameDir dir;
    dir.file(L"engine2.dll");
    CHECK(detectEngine(dir.file(L"game.exe")) == Engine::Source2);
}

TEST_CASE("Source by engine.dll beside the exe") {
    const GameDir dir;
    dir.file(L"engine.dll");
    CHECK(detectEngine(dir.file(L"hl2.exe")) == Engine::Source);
}

TEST_CASE("Source by engine.dll in bin") {
    const GameDir dir;
    dir.file(L"bin\\engine.dll");
    CHECK(detectEngine(dir.file(L"hl2.exe")) == Engine::Source);
}

TEST_CASE("Source with SDL2.dll is Source") {
    const GameDir dir;
    dir.file(L"SDL2.dll");
    dir.file(L"bin\\engine.dll");
    CHECK(detectEngine(dir.file(L"hl2.exe")) == Engine::Source);
}

TEST_CASE("Godot by pck file") {
    const GameDir dir;
    dir.file(L"My Game v1.2.pck");
    CHECK(detectEngine(dir.file(L"My Game v1.2.exe")) == Engine::Godot);
    CHECK(detectEngine(dir.file(L"Other.exe")) == Engine::Unknown);
}

TEST_CASE("Godot by the end of the exe") {
    const GameDir dir;
    CHECK(detectEngine(dir.file(L"game.exe", "MZ and a pack GDPC")) == Engine::Godot);
    CHECK(detectEngine(dir.file(L"only.exe", "GDPC")) == Engine::Godot);
    CHECK(detectEngine(dir.file(L"middle.exe", "MZ GDPC and more")) == Engine::Unknown);
    CHECK(detectEngine(dir.file(L"short.exe", "DPC")) == Engine::Unknown);
    CHECK(detectEngine(dir.file(L"empty.exe", "")) == Engine::Unknown);
}

TEST_CASE("Godot exe that is in use can still be read") {
    const GameDir dir;
    const fs::path exe = dir.file(L"game.exe", "MZ and a pack GDPC");
    // Opening it again only works if every kind of access held here is shared.
    const HANDLE held =
        CreateFileW(exe.c_str(), GENERIC_READ | GENERIC_WRITE | DELETE,
                    FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                    OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(held != INVALID_HANDLE_VALUE);
    const Engine engine = detectEngine(exe);
    CloseHandle(held);
    CHECK(engine == Engine::Godot);
}

TEST_CASE("Sdl2 by SDL2.dll") {
    const GameDir dir;
    dir.file(L"sdl2.dll");
    CHECK(detectEngine(dir.file(L"game.exe")) == Engine::Sdl2);
}

TEST_CASE("first matching engine wins") {
    const GameDir dir;
    // Markers are added from the last rule to the first, so each must beat all before it.
    const fs::path exe = dir.file(L"Project\\Binaries\\Win64\\Game.exe");
    dir.file(L"Project\\Binaries\\Win64\\SDL2.dll");
    CHECK(detectEngine(exe) == Engine::Sdl2);
    dir.file(L"Project\\Binaries\\Win64\\Game.pck");
    CHECK(detectEngine(exe) == Engine::Godot);
    dir.file(L"Project\\Binaries\\Win64\\engine.dll");
    CHECK(detectEngine(exe) == Engine::Source);
    dir.file(L"Project\\Binaries\\Win64\\engine2.dll");
    CHECK(detectEngine(exe) == Engine::Source2);
    dir.file(L"Project\\Binaries\\Win64\\UnityPlayer.dll");
    CHECK(detectEngine(exe) == Engine::Unity);
    dir.folder(L"Engine\\Binaries");
    CHECK(detectEngine(exe) == Engine::Unreal);
}

TEST_CASE("paths over 260 characters") {
    const GameDir dir;
    const std::wstring deep = std::wstring(120, L'a') + L"\\" + std::wstring(120, L'b') + L"\\";
    dir.file(deep + L"source\\SDL2.dll");
    dir.file(deep + L"source\\bin\\engine.dll");
    CHECK(detectEngine(dir.file(deep + L"source\\hl2.exe")) == Engine::Source);
    CHECK(detectEngine(dir.file(deep + L"godot\\game.exe", "MZ GDPC")) == Engine::Godot);
    dir.folder(deep + L"Engine\\Binaries");
    CHECK(detectEngine(dir.file(deep + L"Project\\Binaries\\Win64\\Game.exe")) == Engine::Unreal);
}

TEST_CASE("only the marker's path is over 260 characters") {
    const GameDir dir;
    REQUIRE(dir.path().native().size() < 249);
    const std::wstring folder(249 - dir.path().native().size(), L'a');
    const fs::path exe = dir.file(folder + L"\\g.exe");
    REQUIRE(exe.native().size() == 256);
    REQUIRE(dir.file(folder + L"\\engine.dll").native().size() == 261);
    CHECK(detectEngine(exe) == Engine::Source);
}

TEST_CASE("plain exe is Unknown") {
    const GameDir dir;
    CHECK(detectEngine(dir.file(L"notepad.exe")) == Engine::Unknown);
}

TEST_CASE("missing exe is Unknown") {
    const GameDir dir;
    dir.file(L"UnityPlayer.dll");
    CHECK(detectEngine(dir.path() / L"Game.exe") == Engine::Unknown);
    CHECK(detectEngine(dir.path() / L"Game-Win64-Shipping.exe") == Engine::Unknown);
    CHECK(detectEngine(dir.path() / L"no folder" / L"Game.exe") == Engine::Unknown);
}

TEST_CASE("paths that are no exe are Unknown and do not throw") {
    const GameDir dir;
    dir.file(L"UnityPlayer.dll");
    const fs::path paths[] = {
        L"",
        L"\\",
        L"C:",
        L"C:\\",
        L"\\\\?\\",
        L"..",
        L"C:\\bad<>|?*\\\xD800.exe",
        dir.path(),
        dir.path() / L"",
        dir.path() / std::wstring(40000, L'x'),
    };
    for (const fs::path& path : paths) {
        Engine engine = Engine::Sdl2;
        CHECK_NOTHROW(engine = detectEngine(path));
        CHECK(engine == Engine::Unknown);
    }
}
