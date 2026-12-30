#include "core/process.h"

#include "dummy_window.h"
#include "temp_dir.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <vector>
#include <algorithm>
#include <filesystem>
#include <string>

using gz::processId;

namespace {
constexpr DWORD kNoProcess = 0xFFFFFFFC;
}

TEST_CASE("process id: the same for the same process") {
    const auto first = processId(GetCurrentProcessId());
    REQUIRE(first.has_value());
    CHECK(first->pid == GetCurrentProcessId());
    CHECK(first->startTime != 0);
    CHECK(processId(GetCurrentProcessId()) == first);
}

TEST_CASE("process id: another start time for another process") {
    const DummyGame game;
    const auto mine = processId(GetCurrentProcessId());
    const auto other = processId(game.pid());
    REQUIRE(mine.has_value());
    REQUIRE(other.has_value());
    CHECK(other->startTime > mine->startTime);
}

TEST_CASE("process id: none without a process") {
    CHECK_FALSE(processId(kNoProcess).has_value());
    CHECK_FALSE(gz::isElevated(kNoProcess).has_value());
}

TEST_CASE("running: only the very process, and only until it ends") {
    const auto mine = processId(GetCurrentProcessId());
    REQUIRE(mine.has_value());
    CHECK(gz::isRunning(*mine));
    CHECK_FALSE(gz::isRunning({mine->pid, mine->startTime + 1}));
    gz::ProcessId ended;
    HANDLE held = nullptr;  // Keeps Windows from forgetting it.
    {
        const DummyGame game;
        ended = processId(game.pid()).value();
        held = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, game.pid());
        CHECK(gz::isRunning(ended));
    }
    CHECK_FALSE(gz::isRunning(ended));
    CloseHandle(held);
}

TEST_CASE("elevated: as this process says of itself") {
    HANDLE token = nullptr;
    REQUIRE(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token));
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    REQUIRE(GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &size));
    CloseHandle(token);
    CHECK(gz::isElevated(GetCurrentProcessId()) == (elevation.TokenIsElevated != 0));
}

TEST_CASE("starters: the nearest first") {
    const DummyGame game;
    std::wstring self(32768, L'\0');
    self.resize(GetModuleFileNameW(nullptr, self.data(), static_cast<DWORD>(self.size())));
    std::vector<std::wstring> expected{self.substr(self.find_last_of(L'\\') + 1)};
    const auto mine = gz::startersOf(GetCurrentProcessId());
    expected.insert(expected.end(), mine.begin(), mine.end());
    CHECK(gz::startersOf(game.pid()) == expected);
    CHECK(gz::startersOf(kNoProcess).empty());
}

TEST_CASE("user: a SID") {
    CHECK(gz::currentUserSid().starts_with(L"S-1-5-"));
    CHECK(gz::currentUserSid() == gz::currentUserSid());
}

TEST_CASE("start same program: that of the process, wherever it is") {
    CHECK(gz::startSameProgram(kNoProcess, L"") != 0);

    const TempDir dir;
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    const std::filesystem::path exe = dir.path() / L"a b.exe";
    std::filesystem::copy_file(std::filesystem::path(system) / L"cmd.exe", exe);
    // Waits for input that never comes.
    std::wstring command = L"\"" + exe.native() + L"\" /d /k";
    HANDLE input = nullptr;
    HANDLE keepOpen = nullptr;
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    REQUIRE(CreatePipe(&input, &keepOpen, &inherit, 0));
    SetHandleInformation(keepOpen, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = input;
    PROCESS_INFORMATION info{};
    REQUIRE(CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                           nullptr, nullptr, &startup, &info));

    // %~f0 is not known outside a script, but %CMDCMDLINE% tells what was started.
    const std::filesystem::path told = dir.path() / L"told.txt";
    CHECK(gz::startSameProgram(info.dwProcessId,
                               L"/d /c \"echo %CMDCMDLINE%>\"" + told.native() + L"\"\"") == 0);
    CHECK(eventually([&] {
        std::error_code error;
        return std::filesystem::file_size(told, error) > 0 && !error;
    }));
    TerminateProcess(info.hProcess, 0);
    WaitForSingleObject(info.hProcess, 5000);
    for (const HANDLE handle : {info.hProcess, info.hThread, input, keepOpen}) {
        CloseHandle(handle);
    }
    Sleep(100);  // The second one has just ended, and holds the file.
}

TEST_CASE("current exe: this program, by its whole path") {
    const std::filesystem::path exe = gz::currentExe();
    CHECK(exe.is_absolute());
    CHECK(exe.filename() == L"core_tests.exe");
    CHECK(std::filesystem::exists(exe));
}

TEST_CASE("processes of a program: by its whole path") {
    std::wstring own(32768, L'\0');
    own.resize(GetModuleFileNameW(nullptr, own.data(), static_cast<DWORD>(own.size())));
    const std::vector<DWORD> found = gz::processesOf(own);
    CHECK(std::ranges::find(found, GetCurrentProcessId()) != found.end());
    const std::filesystem::path path(own);
    CHECK(gz::processesOf(path.parent_path() / L"else" / path.filename()).empty());
    CHECK(gz::processesOf({}).empty());
}
