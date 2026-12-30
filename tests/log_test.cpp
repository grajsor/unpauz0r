#include "app/scan_log.h"
#include "core/game_path.h"
#include "core/log.h"
#include "core/store.h"
#include "temp_dir.h"

#include <crtdbg.h>
#include <doctest/doctest.h>
#include <sddl.h>
#include <windows.h>

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <regex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

using gz::Decision;
using gz::Engine;
using gz::Reason;
using gz::ScanLog;
using gz::ScanReport;
using gz::SkipReason;

namespace {

// In here, as the C library has a global function of that name.
namespace log = gz::log;

constexpr wchar_t kName[] = L"debug.log";
constexpr wchar_t kOldName[] = L"debug.old.log";

std::string read(const fs::path& path) {
    std::ifstream in(longPath(path), std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> result;
    size_t start = 0;
    for (size_t end; (end = text.find("\r\n", start)) != std::string::npos; start = end + 2) {
        result.push_back(text.substr(start, end - start));
    }
    CHECK(start == text.size());  // No line without its end.
    return result;
}

bool contains(std::string_view text, std::string_view part) {
    return text.find(part) != std::string_view::npos;
}

// Not path::string(), which is in the code page of the PC.
std::string utf8(const fs::path& path) {
    const std::u8string text = path.u8string();
    return {text.begin(), text.end()};
}

bool isUtf8(const std::string& text) {
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
                               static_cast<int>(text.size()), nullptr, 0) != 0;
}

bool isWellFormed(const std::string& line) {
    static const std::regex pattern(
        R"(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d\.\d{3} [+-]\d\d:\d\d (INFO |WARN |ERROR) P\d+ T\d+ [a-z]+: .*)");
    return std::regex_match(line, pattern);
}

std::string format(std::wstring_view message, log::Level level = log::Level::Info,
                   int offset = 60) {
    return log::formatLine({{2026, 12, 0, 27, 14, 3, 5, 7}, offset, level, 12, 34, "store",
                            message});
}

// The log of this process, in a folder of its own, until the end of the test.
class AppLog {
public:
    AppLog() { REQUIRE(log::file().open(dir_.path(), {})); }
    ~AppLog() { log::file().close(); }
    AppLog(const AppLog&) = delete;
    AppLog& operator=(const AppLog&) = delete;

    std::string text() const { return read(dir_.path() / kName); }

    std::string added() {
        const std::string all = text();
        const std::string result = all.substr(seen_);
        seen_ = all.size();
        return result;
    }

private:
    TempDir dir_;
    size_t seen_ = 0;
};

std::wstring ownExe() {
    std::wstring exe(32768, L'\0');
    exe.resize(GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size())));
    return exe;
}

// This test program or a copy of it, started again to run only the "log helper" case below.
class LogHelper {
public:
    LogHelper(const wchar_t* mode, const fs::path& folder, const std::wstring& exe = ownExe()) {
        SetEnvironmentVariableW(L"GAMEZ0R_TEST_MODE", mode);
        SetEnvironmentVariableW(L"GAMEZ0R_TEST_FOLDER", folder.c_str());
        std::wstring command = L"helper --no-skip --test-case=\"log helper\"";
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        const BOOL started =
            CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                           nullptr, nullptr, &startup, &info_);
        SetEnvironmentVariableW(L"GAMEZ0R_TEST_MODE", nullptr);
        SetEnvironmentVariableW(L"GAMEZ0R_TEST_FOLDER", nullptr);
        REQUIRE(started);
    }
    ~LogHelper() {
        TerminateProcess(info_.hProcess, 1);
        WaitForSingleObject(info_.hProcess, 10000);
        CloseHandle(info_.hThread);
        CloseHandle(info_.hProcess);
    }
    LogHelper(const LogHelper&) = delete;
    LogHelper& operator=(const LogHelper&) = delete;

    DWORD exitCode() const {
        CHECK(WaitForSingleObject(info_.hProcess, 60000) == WAIT_OBJECT_0);
        DWORD code = 0;
        GetExitCodeProcess(info_.hProcess, &code);
        return code;
    }
    DWORD pid() const { return info_.dwProcessId; }

private:
    PROCESS_INFORMATION info_{};
};

int useUpStack(int depth) {
    volatile char room[1000];
    room[0] = static_cast<char>(depth);
    return depth < 0 ? 0 : useUpStack(depth + 1) + room[0];
}

constexpr UINT kEarlierHandler = 77;  // Exit code that shows that it was reached.

// Makes a folder read-only for everyone.
void denyWriting(const fs::path& folder) {
    PSECURITY_DESCRIPTOR security = nullptr;
    REQUIRE(ConvertStringSecurityDescriptorToSecurityDescriptorW(
        L"D:P(A;OICI;GRGX;;;WD)", SDDL_REVISION_1, &security, nullptr));
    const BOOL done = SetFileSecurityW(folder.c_str(), DACL_SECURITY_INFORMATION, security);
    LocalFree(security);
    REQUIRE(done);
}

ScanReport makeReport() {
    ScanReport report;
    report.windows.skipped = {
        {41, L"C:\\Apps\\Tray.exe", SkipReason::ToolWindow, 0},
        {41, L"C:\\Apps\\Tray.exe", SkipReason::NoTitle, 0},
        {42, L"", SkipReason::NoProcess, ERROR_ACCESS_DENIED},
    };
    report.decisions = {
        {L"C:\\Games\\Größe 東京\\Game.exe", {7, 9}, Engine::Unity, Reason::GameEngine},
        {L"C:\\Apps\\Editor.exe", {8}, Engine::Unknown, Reason::NoSignOfGame},
    };
    report.monitors = {
        {{"DEL", 16658, 10, 4352, L"DELL U2720Q"}, reinterpret_cast<HMONITOR>(1),
         {0, 0, 3840, 2160}, true},
        {{"GSM", 23305, 5, 4353, L"LG"}, reinterpret_cast<HMONITOR>(1), {0, 0, 3840, 2160}, true},
    };
    return report;
}

}  // namespace

TEST_CASE("log format: time with offset, level, process, thread, area and message") {
    CHECK(format(L"text") == "2026-12-27 14:03:05.007 +01:00 INFO  P12 T34 store: text\r\n");
    CHECK(format(L"a", log::Level::Warning, -210) ==
          "2026-12-27 14:03:05.007 -03:30 WARN  P12 T34 store: a\r\n");
    CHECK(format(L"a", log::Level::Error, 0) ==
          "2026-12-27 14:03:05.007 +00:00 ERROR P12 T34 store: a\r\n");
}

TEST_CASE("log format: line breaks and control characters are escaped") {
    const std::string line = format(L"C:\\new\\read\r\nb\nc\x85\x2028\x2029\t\x1B\x7F");
    CHECK(contains(line, "store: C:\\new\\read<U+000D><U+000A>b<U+000A>c<U+0085><U+2028><U+2029>"
                         "<U+0009><U+001B><U+007F>\r\n"));
    CHECK(contains(format({L"a\0b", 3}), "a<U+0000>b\r\n"));
}

TEST_CASE("log format: text outside English is UTF-8") {
    CHECK(contains(format(L"Größe 東京 \xD83C\xDFAE"),
                   "store: Gr\xC3\xB6\xC3\x9F"
                   "e \xE6\x9D\xB1\xE4\xBA\xAC \xF0\x9F\x8E\xAE\r\n"));
    CHECK(contains(format(L"lone \xD83C."), "lone \xEF\xBF\xBD.\r\n"));
}

TEST_CASE("log file: adds to what is there, and each line is there at once") {
    const TempDir dir;
    for (int run = 1; run <= 2; ++run) {
        log::File file;
        CHECK_FALSE(file.isOpen());
        REQUIRE(file.open(dir.path(), {}));
        CHECK(file.isOpen());
        file.write(log::Level::Info, "test", L"run");
        const std::vector<std::string> all = lines(read(dir.path() / kName));
        REQUIRE(all.size() == static_cast<size_t>(run));
        CHECK(isWellFormed(all.back()));
        CHECK(contains(all.back(), " P" + std::to_string(GetCurrentProcessId()) + " T" +
                                       std::to_string(GetCurrentThreadId()) + " test: run"));
    }
}

TEST_CASE("log file: the time is the local time now") {
    const TempDir dir;
    log::File file;
    REQUIRE(file.open(dir.path(), {}));
    SYSTEMTIME before{};
    SYSTEMTIME after{};
    GetLocalTime(&before);
    file.write(log::Level::Info, "test", L"x");
    GetLocalTime(&after);
    const std::string line = read(dir.path() / kName);
    char low[32];
    char high[32];
    for (const auto& [time, text] : {std::pair{&before, low}, std::pair{&after, high}}) {
        sprintf_s(text, 32, "%04u-%02u-%02u %02u:%02u:%02u.%03u", time->wYear, time->wMonth,
                  time->wDay, time->wHour, time->wMinute, time->wSecond, time->wMilliseconds);
    }
    CHECK(line.substr(0, 23) >= std::string(low));
    CHECK(line.substr(0, 23) <= std::string(high));

    TIME_ZONE_INFORMATION zone{};
    const DWORD season = GetTimeZoneInformation(&zone);
    const LONG bias = zone.Bias + (season == TIME_ZONE_ID_DAYLIGHT   ? zone.DaylightBias
                                   : season == TIME_ZONE_ID_STANDARD ? zone.StandardBias
                                                                     : 0);
    char offset[16];
    sprintf_s(offset, " %c%02ld:%02ld ", bias > 0 ? '-' : '+', std::abs(bias) / 60,
              std::abs(bias) % 60);
    CHECK(line.substr(23, 8) == offset);
}

TEST_CASE("log file: a full file becomes the old one, which is replaced") {
    const TempDir dir;
    constexpr uint64_t kMax = 2000;
    log::File file(kMax);
    REQUIRE(file.open(dir.path(), {}));
    int count = 0;
    for (; count < 200; ++count) {
        file.write(log::Level::Info, "test", L"line " + std::to_wstring(count) + L".");
        CHECK(fs::file_size(dir.path() / kName) < kMax + 200);
    }
    const std::string old = read(dir.path() / kOldName);
    CHECK(old.size() >= kMax);
    CHECK(old.size() < kMax + 200);
    // Nothing is missing between the two files or at the end.
    const std::vector<std::string> kept = lines(old + read(dir.path() / kName));
    REQUIRE(kept.size() > 10);
    for (size_t i = 0; i < kept.size(); ++i) {
        CHECK(contains(kept[i], "line " + std::to_string(count - kept.size() + i) + "."));
    }
    CHECK(std::distance(fs::directory_iterator(dir.path()), {}) == 2);
}

TEST_CASE("log file: can be read, copied and renamed while open") {
    const TempDir dir;
    log::File file;
    REQUIRE(file.open(dir.path(), {}));
    file.write(log::Level::Info, "test", L"one");
    {
        std::ifstream tail(dir.path() / kName, std::ios::binary);
        CHECK(tail.good());
        fs::copy_file(dir.path() / kName, dir.path() / L"copy.log");
        file.write(log::Level::Info, "test", L"two");
    }
    CHECK(lines(read(dir.path() / kName)).size() == 2);
    REQUIRE(fs::remove(dir.path() / kName));
    file.write(log::Level::Info, "test", L"three");
    CHECK(contains(read(dir.path() / kName), "three"));
}

TEST_CASE("log file: stays bounded if another program is in the way") {
    const TempDir dir;
    constexpr uint64_t kMax = 2000;
    log::File file(kMax);
    REQUIRE(file.open(dir.path(), {}));
    file.write(log::Level::Info, "test", L"x");
    const HANDLE held = CreateFileW((dir.path() / kName).c_str(), GENERIC_READ,
                                    FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0,
                                    nullptr);
    REQUIRE(held != INVALID_HANDLE_VALUE);
    for (int i = 0; i < 200; ++i) {
        file.write(log::Level::Info, "test", L"line");
    }
    CHECK(fs::file_size(dir.path() / kName) >= 2 * kMax);
    CHECK(fs::file_size(dir.path() / kName) < 2 * kMax + 200);
    CloseHandle(held);
    file.write(log::Level::Info, "test", L"free again");
    CHECK(fs::exists(dir.path() / kOldName));
    CHECK(lines(read(dir.path() / kName)).size() == 1);
}

TEST_CASE("log file: several threads and objects lose and mix nothing") {
    const TempDir dir;
    constexpr int kWriters = 4;
    constexpr int kLines = 500;
    {
        log::File shared;
        log::File other;
        REQUIRE(shared.open(dir.path(), {}));
        REQUIRE(other.open(dir.path(), {}));
        std::vector<std::thread> threads;
        for (int writer = 0; writer < kWriters; ++writer) {
            threads.emplace_back([&, writer] {
                for (int i = 0; i < kLines; ++i) {
                    (writer < 2 ? shared : other)
                        .write(log::Level::Info, "test",
                               std::to_wstring(writer) + L" " + std::to_wstring(i) + L".");
                }
            });
        }
        for (std::thread& thread : threads) {
            thread.join();
        }
    }
    int next[kWriters] = {};
    for (const std::string& line : lines(read(dir.path() / kName))) {
        CHECK(isWellFormed(line));
        const size_t message = line.find("test: ") + 6;
        const int writer = line[message] - '0';
        REQUIRE((writer >= 0 && writer < kWriters));
        CHECK(line.substr(message + 2) == std::to_string(next[writer]++) + ".");
    }
    for (const int count : next) {
        CHECK(count == kLines);
    }
}

TEST_CASE("log file: two processes fill it up together") {
    const TempDir dir;
    // Together one and a half times the size at which the helpers start a new file.
    const LogHelper first(L"write", dir.path());
    const LogHelper second(L"write", dir.path());
    CHECK(first.exitCode() == 0);
    CHECK(second.exitCode() == 0);

    REQUIRE(fs::exists(dir.path() / kOldName));
    int next[2] = {};
    for (const wchar_t* const name : {kOldName, kName}) {
        for (const std::string& line : lines(read(dir.path() / name))) {
            REQUIRE(isWellFormed(line));
            const bool isFirst = contains(line, " P" + std::to_string(first.pid()) + " ");
            CHECK(contains(line, " line " + std::to_string(next[isFirst ? 0 : 1]++) + "."));
        }
    }
    CHECK(next[0] == 600);
    CHECK(next[1] == 600);
}

TEST_CASE("log file: falls back to the other folder and says so first") {
    const TempDir dir;
    const fs::path locked = dir.path() / L"locked 東京";
    const fs::path data = dir.path() / L"data" / L"new";
    fs::create_directory(locked);
    denyWriting(locked);
    const std::pair<fs::path, const char*> cases[] = {{locked, ": error 5 ("},
                                                      {dir.path() / L"missing", ": error 3 ("},
                                                      {fs::path(), ": error 3 ("}};
    for (const auto& [folder, error] : cases) {
        log::File file;
        REQUIRE(file.open(folder, data));
        file.write(log::Level::Info, "test", L"next");
        const std::vector<std::string> all = lines(read(data / kName));
        REQUIRE(all.size() == 2);
        CHECK(isWellFormed(all[0]));
        CHECK(contains(all[0], "WARN "));
        CHECK(contains(all[0], '"' + utf8(folder / kName) + '"'));
        CHECK(contains(all[0], error));
        CHECK(contains(all[1], "next"));
        file.close();
        fs::remove(data / kName);
    }
    CHECK(fs::is_empty(locked));
}

TEST_CASE("log file: without any folder nothing happens") {
    const TempDir dir;
    const fs::path blocked = dir.path() / L"file";
    std::ofstream(blocked) << "x";
    log::File file;
    CHECK_FALSE(file.open(dir.path() / L"missing", blocked));
    CHECK_FALSE(file.open({}, {}));
    CHECK_FALSE(file.isOpen());
    file.write(log::Level::Info, "test", L"x");
    file.writeInCrash("test", "x");
}

TEST_CASE("log file: folder over 260 characters") {
    const TempDir dir;
    fs::path folder = dir.path();
    while (folder.native().size() < 300) {
        folder /= std::wstring(50, L'd');
    }
    log::File file;
    REQUIRE(file.open({}, folder));
    file.write(log::Level::Info, "test", L"x");
    CHECK(lines(read(folder / kName)).size() == 2);
}

TEST_CASE("log: the last Windows error is kept") {
    const auto message = [] {
        SetLastError(5);
        return std::wstring(L"x");
    };
    log::OnChange changes;
    const auto check = [&] {
        SetLastError(1234);
        log::info("test", message);
        CHECK(GetLastError() == 1234);
        SetLastError(1234);
        changes.write(log::Level::Info, "test", message);
        CHECK(GetLastError() == 1234);
    };
    check();
    {
        AppLog appLog;
        check();
        CHECK(lines(appLog.added()).size() == 2);
    }
    const TempDir dir;
    log::File file(1);  // Starts a new file for each line.
    REQUIRE(file.open(dir.path(), {}));
    for (int i = 0; i < 3; ++i) {
        SetLastError(1234);
        file.write(log::Level::Info, "test", L"x");
        CHECK(GetLastError() == 1234);
    }
}

TEST_CASE("log: a message that cannot be made is left out") {
    AppLog appLog;
    log::info("test", []() -> std::wstring { throw std::bad_alloc(); });
    log::OnChange().write(log::Level::Info, "test",
                          []() -> std::wstring { throw std::bad_alloc(); });
    CHECK(appLog.added().empty());
}

TEST_CASE("log: text that is looked at again is written when it changes") {
    AppLog appLog;
    log::OnChange changes;
    for (const wchar_t* const text : {L"a", L"a", L"b", L"b", L"a"}) {
        changes.write(log::Level::Info, "test", [&] { return text; });
    }
    CHECK(lines(appLog.added()).size() == 3);
    changes.reset();
    changes.write(log::Level::Info, "test", [] { return L"a"; });
    CHECK(lines(appLog.added()).size() == 1);
}

TEST_CASE("log texts: Windows errors and exceptions") {
    const std::wstring text = log::errorText(ERROR_ACCESS_DENIED);
    CHECK(text.starts_with(L"error 5 ("));
    CHECK(text.ends_with(L")"));
    CHECK(text.size() > 12);
    CHECK(text.find_first_of(L"\r\n") == std::wstring::npos);
    CHECK(log::errorText(0xDEADBEEF) == L"error 3735928559");
    try {
        throw std::runtime_error("why");
    } catch (...) {
        CHECK(log::currentException() == L"class std::runtime_error: why");
    }
    try {
        throw 1;
    } catch (...) {
        CHECK(log::currentException() == L"unknown exception");
    }
}

TEST_CASE("log: a crash is written and then handled as before") {
    const TempDir dir;
    CHECK(LogHelper(L"crash", dir.path()).exitCode() == kEarlierHandler);
    const std::vector<std::string> all = lines(read(dir.path() / kName));
    REQUIRE(all.size() == 3);
    for (const std::string& line : all) {
        CHECK(isWellFormed(line));
    }
    CHECK(contains(all[0], "before"));
    const std::regex pattern(
        R"(.* ERROR .* crash: exception 0xC0000005 at 0x[0-9A-F]{16}, module at 0x[0-9A-F]{16} \+ 0x[0-9A-F]+, writing 0x0000000000000000)");
    CHECK(std::regex_match(all[1], pattern));
    CHECK(contains(all[2], "core_tests.exe"));
}

TEST_CASE("log: a crash in a module with a long path tells the file name") {
    const TempDir dir;
    std::wstring folder = longPath(dir.path());
    const auto crashAt = [&](const wchar_t* name) {
        const std::wstring exe = folder + L"\\" + name;
        fs::copy_file(ownExe(), exe);
        CHECK(LogHelper(L"crash", dir.path(), exe).exitCode() == kEarlierHandler);
        const std::string text = read(dir.path() / kName);
        fs::remove(dir.path() / kName);
        CHECK(isUtf8(text));
        const std::vector<std::string> all = lines(text);
        REQUIRE(all.size() == 3);
        CHECK(isWellFormed(all[2]));
        return all[2];
    };
    const auto addFolder = [&](std::wstring_view part) {
        folder += L'\\';
        for (int i = 0; i < 100; ++i) {
            folder += part;
        }
        fs::create_directory(folder);
    };

    // In full if it is not extreme.
    addFolder(L"東京");
    addFolder(L"東京");
    CHECK(contains(crashAt(L"Größe.exe"), utf8(folder) + "\\Gr\xC3\xB6\xC3\x9F"
                                                         "e.exe\""));
    // Else the end. One of the two names puts the cut inside a character of two units.
    for (int i = 0; i < 6; ++i) {
        addFolder(L"\xD83C\xDFAE");
    }
    for (const wchar_t* const name : {L"game.exe", L"game1.exe"}) {
        const std::string line = crashAt(name);
        CHECK(contains(line, " is \"...\xF0\x9F\x8E\xAE"));
        CHECK(line.ends_with("\xF0\x9F\x8E\xAE\\" + utf8(name) + "\""));
    }
}

TEST_CASE("log: abort is written and then handled as before") {
    const TempDir dir;
    CHECK(LogHelper(L"abort", dir.path()).exitCode() == kEarlierHandler);
    const std::vector<std::string> all = lines(read(dir.path() / kName));
    REQUIRE(all.size() == 2);
    CHECK(contains(all[1], "crash: abort"));
}

TEST_CASE("log: a stack overflow is written too") {
    const TempDir dir;
    CHECK(LogHelper(L"stack", dir.path()).exitCode() == kEarlierHandler);
    CHECK(contains(read(dir.path() / kName), "exception 0xC00000FD"));
}

TEST_CASE("log: a wrong argument for the C library is written and then handled as before") {
    const TempDir dir;
    SUBCASE("by an earlier handler") {
        CHECK(LogHelper(L"argument", dir.path()).exitCode() == kEarlierHandler);
    }
    SUBCASE("by ending the process") {
        CHECK(LogHelper(L"argument only", dir.path()).exitCode() ==
              static_cast<DWORD>(STATUS_STACK_BUFFER_OVERRUN));  // The code of any fast fail.
    }
    const std::vector<std::string> all = lines(read(dir.path() / kName));
    REQUIRE(all.size() == 2);
    CHECK(isWellFormed(all[1]));
    CHECK(contains(all[1], "crash: a C library function"));
}

TEST_CASE("log helper" * doctest::skip()) {
    wchar_t mode[16] = {};
    wchar_t folder[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"GAMEZ0R_TEST_MODE", mode, 16) == 0 ||
        GetEnvironmentVariableW(L"GAMEZ0R_TEST_FOLDER", folder, MAX_PATH) == 0) {
        return;
    }
    // Whatever goes wrong, no dialog may stay open.
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    _CrtSetReportMode(_CRT_ASSERT, 0);

    if (mode == std::wstring_view(L"write")) {
        log::File file(60000);
        REQUIRE(file.open(folder, {}));
        for (int i = 0; i < 600; ++i) {
            file.write(log::Level::Info, "test", L"line " + std::to_wstring(i) + L".");
        }
        return;
    }
    REQUIRE(log::file().open(folder, {}));
    log::info("test", [] { return L"before"; });
    SetUnhandledExceptionFilter([](EXCEPTION_POINTERS*) -> LONG {
        TerminateProcess(GetCurrentProcess(), kEarlierHandler);
        return EXCEPTION_CONTINUE_SEARCH;
    });
    std::signal(SIGABRT, [](int) { TerminateProcess(GetCurrentProcess(), kEarlierHandler); });
    if (mode == std::wstring_view(L"argument")) {
        _set_invalid_parameter_handler(
            [](const wchar_t*, const wchar_t*, const wchar_t*, unsigned, uintptr_t) {
                TerminateProcess(GetCurrentProcess(), kEarlierHandler);
            });
    }
    log::installCrashHandler();
    if (mode == std::wstring_view(L"crash")) {
        int* volatile nowhere = nullptr;
        *nowhere = 1;
    } else if (mode == std::wstring_view(L"abort")) {
        std::abort();
    } else if (mode == std::wstring_view(L"stack")) {
        useUpStack(0);
    } else if (std::wstring_view(mode).starts_with(L"argument")) {
        wchar_t tooSmall[1];
        swprintf_s(tooSmall, L"%d", 10);
    }
}

TEST_CASE("scan log: apps with their path, process, engine and reason") {
    AppLog appLog;
    ScanLog scans;
    scans.update(makeReport());
    const std::string text = appLog.added();
    for (const std::string& line : lines(text)) {
        CHECK(isWellFormed(line));
    }
    CHECK(contains(text, "app found: \"C:\\Games\\Gr\xC3\xB6\xC3\x9F"
                         "e \xE6\x9D\xB1\xE4\xBA\xAC\\Game.exe\", pid 7, 9, engine Unity: listed"));
    CHECK(contains(text, "app found: \"C:\\Apps\\Editor.exe\", pid 8, engine Unknown: not listed"));
    CHECK(contains(text, "app found: \"C:\\Apps\\Tray.exe\", pid 41"));
    CHECK(contains(text, "no title"));
    CHECK(contains(text, "pid 42"));
    CHECK(contains(text, "error 5 ("));
    CHECK(contains(text, "listed 1 of 2"));
}

TEST_CASE("scan log: each reason in words") {
    AppLog appLog;
    const std::pair<Reason, const char*> reasons[] = {
        {Reason::GameEngine, ": listed: it uses a game engine\r\n"},
        {Reason::StoreFolder, ": listed: it is in the folder of a game store\r\n"},
        {Reason::GamesFolder, ": listed: it is in a folder with games of the user\r\n"},
        {Reason::Saved, ": listed: it is saved\r\n"},
        {Reason::ShowAll, ": listed: all apps are shown\r\n"},
        {Reason::ThisApp, ": not listed: it is this app\r\n"},
        {Reason::WindowsFolder, ": not listed: it is in the Windows folder\r\n"},
        {Reason::EpicLauncher, ": not listed: it is the Epic launcher\r\n"},
        {Reason::NoSignOfGame, ": not listed: no game engine found, "},
    };
    for (const auto& [reason, words] : reasons) {
        ScanReport report;
        report.decisions = {{L"C:\\Apps\\App.exe", {7}, Engine::Unknown, reason}};
        ScanLog().update(report);
        CHECK(contains(appLog.added(), words));
    }
    const std::pair<SkipReason, const char*> skipReasons[] = {
        {SkipReason::NoProcess, ": not listed: its process cannot be opened: error 5 ("},
        {SkipReason::NoTitle, ": not listed: its window has no title\r\n"},
        {SkipReason::Cloaked, ": not listed: its window is hidden by Windows, "},
        {SkipReason::ToolWindow, ": not listed: it only has a tool window\r\n"},
        {SkipReason::Owned, ": not listed: its window belongs to another window\r\n"},
    };
    for (const auto& [reason, words] : skipReasons) {
        const bool noProcess = reason == SkipReason::NoProcess;
        ScanReport report;
        report.windows.skipped = {{7, noProcess ? L"" : L"C:\\Apps\\App.exe", reason,
                                   noProcess ? DWORD{ERROR_ACCESS_DENIED} : 0}};
        ScanLog().update(report);
        CHECK(contains(appLog.added(), words));
    }
}

TEST_CASE("scan log: an unchanged scan adds nothing") {
    AppLog appLog;
    ScanLog scans;
    ScanReport report = makeReport();
    scans.update(report);
    CHECK_FALSE(appLog.added().empty());
    scans.update(report);
    // Neither does another order of the windows, which comes from switching between them.
    std::ranges::reverse(report.decisions);
    std::ranges::reverse(report.windows.skipped);
    std::ranges::reverse(report.monitors);
    report.decisions[0].exePath = L"c:\\apps\\EDITOR.exe";
    scans.update(report);
    CHECK(appLog.added().empty());
}

TEST_CASE("scan log: only what changed is added") {
    AppLog appLog;
    ScanLog scans;
    ScanReport report = makeReport();
    scans.update(report);
    appLog.added();

    report.decisions[1].reason = Reason::ShowAll;
    report.showAll = true;
    scans.update(report);
    std::string text = appLog.added();
    CHECK(lines(text).size() == 2);
    CHECK(contains(text, "app changed: \"C:\\Apps\\Editor.exe\""));

    report.decisions.pop_back();
    report.windows.skipped.pop_back();
    scans.update(report);
    text = appLog.added();
    CHECK(lines(text).size() == 3);
    CHECK(contains(text, "app gone: \"C:\\Apps\\Editor.exe\""));
    CHECK(contains(text, "pid 42"));

    report.monitors.pop_back();
    scans.update(report);
    text = appLog.added();
    CHECK(lines(text).size() == 3);
    CHECK(contains(text, "DELL U2720Q"));
}

TEST_CASE("scan log: a window without an own entry is not needed for a listed app") {
    AppLog appLog;
    ScanLog scans;
    ScanReport report = makeReport();
    report.windows.skipped = {
        {8, L"C:\\Apps\\EDITOR.exe", SkipReason::Owned, 0},
        {5, gz::normalizeExePath(L"C:\\Windows\\explorer.exe"), SkipReason::NoTitle, 0},
    };
    scans.update(report);
    const std::string text = appLog.added();
    CHECK_FALSE(contains(text, "EDITOR"));
    CHECK_FALSE(contains(text, "explorer"));
}

TEST_CASE("scan log: monitors with all of their id") {
    AppLog appLog;
    ScanLog scans;
    ScanReport report = makeReport();
    report.monitorProblems = {L"something failed"};
    scans.update(report);
    const std::string text = appLog.added();
    CHECK(contains(text, "\"DELL U2720Q\", maker DEL, product 16658, connector 10, target id 4352"));
    CHECK(contains(text, "bounds (0, 0) to (3840, 2160)"));
    CHECK(contains(text, "primary"));
    CHECK(contains(text, "DPI"));
    CHECK(contains(text, "mirrors target id 4353"));
    CHECK(contains(text, "mirrors target id 4352"));
    CHECK(contains(text, "something failed"));

    report.monitors.clear();
    report.monitorProblems.clear();
    scans.update(report);
    CHECK(contains(appLog.added(), "no monitors"));
    scans.update(report);
    CHECK(appLog.added().empty());
}

TEST_CASE("scan log: slow scans are told once, and again after 30 fast ones") {
    AppLog appLog;
    ScanLog scans;
    ScanReport report = makeReport();
    scans.update(report);
    appLog.added();
    report.duration = ScanLog::kSlow;
    scans.update(report);
    CHECK(appLog.added().empty());
    report.duration += std::chrono::milliseconds(1);
    scans.update(report);
    const std::string text = appLog.added();
    CHECK(lines(text).size() == 1);
    CHECK(contains(text, "251 ms"));
    // Also if some in between are fast.
    for (int i = 0; i < 10; ++i) {
        scans.update(report);
        ScanReport fast = report;
        fast.duration = {};
        scans.update(fast);
    }
    CHECK(appLog.added().empty());

    const auto slowAfter = [&](int fastScans) {
        ScanReport fast = report;
        fast.duration = {};
        for (int i = 0; i < fastScans; ++i) {
            scans.update(fast);
        }
        scans.update(report);
        return lines(appLog.added()).size();
    };
    CHECK(slowAfter(0) == 0);
    CHECK(slowAfter(29) == 0);
    CHECK(slowAfter(30) == 1);
}

TEST_CASE("store log: loading, saving and setting aside, without the contents") {
    AppLog appLog;
    const TempDir parent;
    const fs::path dir = parent.path() / L"data 東京";
    fs::create_directory(dir);
    gz::Store store(dir);
    store.load();
    std::string text = appLog.added();
    CHECK(contains(text, utf8(dir / L"games.json")));
    CHECK(contains(text, utf8(dir / L"settings.json")));
    CHECK(contains(text, "missing"));

    REQUIRE(store.upsert({L"C:\\Game.exe", L"Secret name", Engine::Unity, std::nullopt}));
    CHECK(contains(appLog.added(), "1 game"));
    {
        fs::create_directory(dir / L"games.json.tmp");
        CHECK_FALSE(store.remove(L"C:\\Game.exe"));
        text = appLog.added();
        CHECK(contains(text, "ERROR"));
        CHECK(contains(text, "error 5 ("));
    }
    std::ofstream(dir / L"games.json") << "{\"secret\": secret}";
    store.load();
    text = appLog.added();
    CHECK(contains(text, "WARN"));
    CHECK(contains(text, "games.json.corrupt-"));
    CHECK_FALSE(contains(text, "ecret"));

    const HANDLE held = CreateFileW((dir / L"games.json").c_str(), GENERIC_WRITE, 0, nullptr,
                                    CREATE_ALWAYS, 0, nullptr);
    REQUIRE(held != INVALID_HANDLE_VALUE);
    store.load();
    CloseHandle(held);
    CHECK(contains(appLog.added(), "error 32 ("));
    CHECK_FALSE(store.upsert({L"C:\\Game.exe", L"Game", Engine::Unity, std::nullopt}));
    CHECK(contains(appLog.added(), "blocked"));
}

TEST_CASE("store log: each saved game at load, with its path and monitor") {
    const TempDir dir;
    {
        gz::Store store(dir.path());
        store.load();
        REQUIRE(store.upsert({L"C:\\Games\\東京.exe", L"Secret name", Engine::Unity,
                              gz::MonitorId{"DEL", 16658, 10, 4352, L"DELL U2720Q"}}));
        REQUIRE(store.upsert({L"C:\\Other.exe", L"Secret name", Engine::Unknown, std::nullopt}));
    }
    AppLog appLog;
    gz::Store store(dir.path());
    store.load();
    const std::string text = appLog.added();
    CHECK(lines(text).size() == 4);
    CHECK(contains(text, "store: saved game \"C:\\Games\\\xE6\x9D\xB1\xE4\xBA\xAC.exe\": monitor "
                         "\"DELL U2720Q\", maker DEL, product 16658, connector 10, "
                         "target id 4352, nothing turned on\r\n"));
    CHECK(contains(text, "store: saved game \"C:\\Other.exe\": no monitor, nothing turned on\r\n"));
    CHECK_FALSE(contains(text, "ecret"));
}

TEST_CASE("log: tells where it is") {
    const TempDir dir;
    gz::log::File file;
    CHECK(file.path().empty());
    REQUIRE(file.open(L"", dir.path()));
    CHECK(file.path() == dir.path() / L"debug.log");
}
