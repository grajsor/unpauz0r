#include "app/start_log.h"

#include "app/maintenance.h"
#include "core/log.h"
#include "core/process.h"
#include "git_commit.h"

#include <windows.h>

#include <format>
#include <string>

namespace gz {
namespace {

#ifdef _DEBUG
constexpr wchar_t kBuildType[] = L"Debug";
#else
constexpr wchar_t kBuildType[] = L"Release";
#endif

std::wstring windowsBuild() {
    constexpr wchar_t kKey[] = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    wchar_t build[32] = L"unknown";
    DWORD size = sizeof(build);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, kKey, L"CurrentBuildNumber", RRF_RT_REG_SZ, nullptr,
                     build, &size) != ERROR_SUCCESS) {
        return L"unknown";
    }
    DWORD revision = 0;
    size = sizeof(revision);
    RegGetValueW(HKEY_LOCAL_MACHINE, kKey, L"UBR", RRF_RT_REG_DWORD, nullptr, &revision, &size);
    return std::format(L"{}.{}", build, revision);
}

const wchar_t* elevation() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return L"unknown whether elevated";
    }
    TOKEN_ELEVATION state{};
    DWORD size = 0;
    const BOOL known = GetTokenInformation(token, TokenElevation, &state, sizeof(state), &size);
    CloseHandle(token);
    return !known                 ? L"unknown whether elevated"
           : state.TokenIsElevated ? L"elevated"
                                   : L"not elevated";
}

}  // namespace

void startLog(const std::filesystem::path& dataDir) noexcept {
    try {
        const std::wstring exe = currentExe();
        log::file().open(logFolder(exe, programFolders(), dataDir), dataDir);
        log::installCrashHandler();
        log::info("start", [] {
            return std::format(L"===== unpauz0r {} started: commit {}, {} build, Windows build {}, "
                               L"process {}, {}, system DPI {} =====",
                               GZ_VERSION, GZ_GIT_COMMIT, kBuildType, windowsBuild(),
                               GetCurrentProcessId(), elevation(), GetDpiForSystem());
        });
        log::info("start", [&] { return std::format(L"exe \"{}\"", exe); });
        log::info("start", [&] { return std::format(L"data folder \"{}\"", dataDir.native()); });
        log::info("start", [] { return std::format(L"command line: {}", GetCommandLineW()); });
    } catch (...) {
    }
}

}  // namespace gz
