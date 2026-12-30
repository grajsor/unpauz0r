#include "core/anti_cheat.h"

#include "core/game_path.h"

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <filesystem>
#include <string_view>
#include <system_error>

namespace gz {
namespace {

namespace fs = std::filesystem;

constexpr wchar_t kEasyAntiCheat[] = L"Easy Anti-Cheat";
constexpr wchar_t kBattlEye[] = L"BattlEye";
constexpr wchar_t kVanguard[] = L"Riot Vanguard";

// Services and drivers that only run along with their games, and that of Vanguard, which always runs.
constexpr const wchar_t* kServices[] = {
    L"EasyAntiCheat", L"EasyAntiCheat_EOS", L"EasyAntiCheatSys", L"EasyAntiCheat_EOSSys",
    L"BEService",     L"BEDaisy",           L"vgc",              L"vgk",
    L"EAAntiCheatService", L"EAAntiCheat"};

// How far above the exe the folder of a game may be, as in `Game\Project\Binaries\Win64`.
constexpr int kLevels = 4;

// Folders that hold games, so that no game is above them.
constexpr std::wstring_view kGameHolders[] = {L"common",    L"Epic Games", L"GOG Games",
                                              L"XboxGames", L"Games",      L"Program Files",
                                              L"Program Files (x86)"};

bool same(std::wstring_view a, std::wstring_view b) {
    return CompareStringOrdinal(a.data(), static_cast<int>(a.size()), b.data(),
                                static_cast<int>(b.size()), TRUE) == CSTR_EQUAL;
}

bool startsWith(std::wstring_view text, std::wstring_view start) {
    return text.size() >= start.size() && same(text.substr(0, start.size()), start);
}

bool endsWith(std::wstring_view text, std::wstring_view end) {
    return text.size() >= end.size() && same(text.substr(text.size() - end.size()), end);
}

bool contains(std::wstring_view text, std::wstring_view part) {
    return !text.empty() &&
           FindStringOrdinal(FIND_FROMSTART, text.data(), static_cast<int>(text.size()),
                             part.data(), static_cast<int>(part.size()), TRUE) >= 0;
}

std::optional<std::wstring> productOf(const std::wstring& name) {
    if (startsWith(name, L"EasyAntiCheat") || same(name, L"start_protected_game.exe")) {
        return kEasyAntiCheat;
    }
    if (same(name, L"BattlEye") || (startsWith(name, L"BEClient") && endsWith(name, L".dll")) ||
        (startsWith(name, L"BEService") && endsWith(name, L".exe"))) {
        return kBattlEye;
    }
    if (same(name, L"GameGuard")) {
        return L"nProtect GameGuard";
    }
    // There are more products than can be listed, and most say what they are.
    if (contains(name, L"AntiCheat") || contains(name, L"Anti-Cheat")) {
        return name;
    }
    return std::nullopt;
}

bool serviceRuns(SC_HANDLE manager, const wchar_t* name) {
    const SC_HANDLE service = OpenServiceW(manager, name, SERVICE_QUERY_STATUS);
    if (service == nullptr) {
        return GetLastError() != ERROR_SERVICE_DOES_NOT_EXIST;
    }
    SERVICE_STATUS status{};
    const bool runs =
        !QueryServiceStatus(service, &status) || status.dwCurrentState != SERVICE_STOPPED;
    CloseServiceHandle(service);
    return runs;
}

bool processRuns() {
    const HANDLE all = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (all == INVALID_HANDLE_VALUE) {
        return true;
    }
    PROCESSENTRY32W process{sizeof(process)};
    bool found = false;
    for (BOOL more = Process32FirstW(all, &process); more && !found;
         more = Process32NextW(all, &process)) {
        found = productOf(process.szExeFile).has_value();
    }
    CloseHandle(all);
    return found;
}

}  // namespace

std::optional<std::wstring> findAntiCheat(const std::wstring& exe) {
    if (exe.empty()) {
        return std::nullopt;
    }
    const std::wstring path = normalizeExePath(exe);
    if (contains(path, L"\\Riot Games\\")) {
        return kVanguard;
    }
    fs::path folder = fs::path(path).parent_path();
    for (int level = 0; level < kLevels && folder.has_relative_path(); ++level) {
        const std::wstring name = folder.filename().native();
        if (std::ranges::any_of(kGameHolders,
                                [&](std::wstring_view holder) { return same(name, holder); })) {
            break;
        }
        std::error_code error;
        for (fs::directory_iterator it(extendedPath(folder.native()), error), end;
             !error && it != end; it.increment(error)) {
            if (auto product = productOf(it->path().filename().native())) {
                return product;
            }
        }
        folder = folder.parent_path();
    }
    return std::nullopt;
}

bool antiCheatRuns(const std::optional<std::wstring>& product) {
    if (product && *product != kEasyAntiCheat && *product != kBattlEye && *product != kVanguard) {
        return true;
    }
    const SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (manager == nullptr) {
        return true;
    }
    const bool runs = std::ranges::any_of(
        kServices, [&](const wchar_t* name) { return serviceRuns(manager, name); });
    CloseServiceHandle(manager);
    return runs || processRuns();
}

}  // namespace gz
