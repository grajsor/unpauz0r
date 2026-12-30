#include "app/elevation.h"

#include <doctest/doctest.h>
#include <windows.h>
#include <shellapi.h>

#include <chrono>
#include <string>
#include <vector>

using namespace gz;

namespace {

std::vector<std::wstring> split(const std::wstring& text) {
    int count = 0;
    wchar_t** const list = CommandLineToArgvW((L"app.exe " + text).c_str(), &count);
    std::vector<std::wstring> result(list + 1, list + count);
    LocalFree(list);
    return result;
}

// Ends at once with `code`, or after a while if it is negative.
Launched startOther(int code) {
    std::wstring command = code < 0 ? L"ping.exe -n 20 127.0.0.1"
                                    : L"cmd.exe /d /c exit " + std::to_wstring(code);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    REQUIRE(CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                           nullptr, nullptr, &startup, &info));
    CloseHandle(info.hThread);
    return {info.hProcess, 0};
}

const std::wstring kInstance = L"unpauz0r-test-elevation-" + std::to_wstring(GetCurrentProcessId());

}  // namespace

TEST_CASE("quoting: Windows gives back each argument as it was") {
    for (const std::wstring argument :
         {L"C:\\Games", L"C:\\Program Files\\Åäö b", L"C:\\With space\\", L"", L"a\"b", L"a\\\"b c",
          L"\\\\server\\share x\\\\", L"tab\there"}) {
        const auto parts = split(quoteArgument(argument) + L" next");
        REQUIRE(parts.size() == 2);
        CHECK(parts[0] == argument);
        CHECK(parts[1] == L"next");
    }
}

TEST_CASE("command line: goes on to another process") {
    CHECK(commandLineText({}).empty());
    const CommandLine all{.dataDir = L"C:\\Åäö b\\", .tray = true, .elevatedForUser = L"S-1-5-21"};
    const CommandLine back = parseCommandLine(split(commandLineText(all)));
    CHECK(back.error.empty());
    CHECK(back.dataDir == all.dataDir);
    CHECK(back.tray);
    CHECK(back.elevatedForUser == L"S-1-5-21");
}

TEST_CASE("restart as administrator: the new process gets all it needs") {
    std::wstring arguments;
    restartElevated({.dataDir = L"C:\\a b", .tray = true}, kInstance, [&](const std::wstring& given) {
        arguments = given;
        return Launched{nullptr, ERROR_CANCELLED};
    });
    const CommandLine started = parseCommandLine(split(arguments));
    CHECK(started.dataDir == std::filesystem::path(L"C:\\a b"));
    CHECK(started.tray);
    CHECK(started.elevatedForUser.starts_with(L"S-1-"));
}

TEST_CASE("restart as administrator: what can come of it") {
    const auto start = std::chrono::steady_clock::now();
    const auto resultOf = [](const Launcher& launch) {
        return restartElevated({}, kInstance, launch);
    };
    SUBCASE("the user says no") {
        CHECK(resultOf([](const std::wstring&) { return Launched{nullptr, ERROR_CANCELLED}; }) ==
              ElevationResult::Refused);
    }
    SUBCASE("Windows cannot start it") {
        CHECK(resultOf([](const std::wstring&) {
                  return Launched{nullptr, ERROR_FILE_NOT_FOUND};
              }) == ElevationResult::Failed);
    }
    SUBCASE("it runs as somebody else") {
        CHECK(resultOf([](const std::wstring&) { return startOther(kOtherAccountCode); }) ==
              ElevationResult::OtherAccount);
    }
    SUBCASE("it ends at once") {
        CHECK(resultOf([](const std::wstring&) { return startOther(1); }) ==
              ElevationResult::Failed);
    }
    SUBCASE("it takes over") {
        HANDLE process = nullptr;
        CHECK(resultOf([&](const std::wstring&) {
                  const Launched other = startOther(-1);
                  DuplicateHandle(GetCurrentProcess(), other.process, GetCurrentProcess(), &process,
                                  PROCESS_TERMINATE, FALSE, 0);
                  announceTakeOver(kInstance);
                  return other;
              }) == ElevationResult::TakenOver);
        TerminateProcess(process, 0);
        CloseHandle(process);
    }
    CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(3));
}

TEST_CASE("restart as administrator: nobody waits for the announcement") {
    announceTakeOver(kInstance);  // Such as after the other one has given up.
}
