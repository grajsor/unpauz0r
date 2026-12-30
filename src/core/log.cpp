#include "core/log.h"

#include "core/game_path.h"

#include <algorithm>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <format>
#include <iterator>
#include <system_error>
#include <typeinfo>
#include <vector>

namespace gz::log {
namespace {

namespace fs = std::filesystem;

constexpr wchar_t kName[] = L"debug.log";
constexpr wchar_t kOldName[] = L"debug.old.log";
constexpr DWORD kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

const char* levelName(Level level) {
    switch (level) {
        case Level::Info:
            return "INFO ";
        case Level::Warning:
            return "WARN ";
        case Level::Error:
            break;
    }
    return "ERROR";
}

// Everything before the message. Returns the length. Does not allocate.
size_t formatStart(char* out, size_t size, const Event& event) {
    const SYSTEMTIME& time = event.time;
    const int offset = std::abs(event.utcOffsetMinutes);
    const auto result = std::format_to_n(
        out, static_cast<ptrdiff_t>(size),
        "{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03} {}{:02}:{:02} {} P{} T{} {}: ", time.wYear,
        time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond, time.wMilliseconds,
        event.utcOffsetMinutes < 0 ? '-' : '+', offset / 60, offset % 60, levelName(event.level),
        event.pid, event.tid, event.area);
    return static_cast<size_t>(result.out - out);
}

bool isLineBreakOrControl(wchar_t c) {
    return c < 0x20 || (c >= 0x7F && c < 0xA0) || c == 0x2028 || c == 0x2029;
}

int64_t ticks(const SYSTEMTIME& time) {
    FILETIME file{};
    SystemTimeToFileTime(&time, &file);
    return static_cast<int64_t>(static_cast<uint64_t>(file.dwHighDateTime) << 32 |
                                file.dwLowDateTime);
}

Event eventNow(Level level, std::string_view area) {
    Event event;
    event.level = level;
    event.area = area;
    event.pid = GetCurrentProcessId();
    event.tid = GetCurrentThreadId();
    SYSTEMTIME utc{};
    GetSystemTime(&utc);
    if (SystemTimeToTzSpecificLocalTime(nullptr, &utc, &event.time)) {
        constexpr int64_t kTicksPerMinute = 600'000'000;
        event.utcOffsetMinutes =
            static_cast<int>((ticks(event.time) - ticks(utc)) / kTicksPerMinute);
    } else {
        event.time = utc;
    }
    return event;
}

// Appends whole lines, also next to other writers: Windows finds the end of the file anew for each
// write.
HANDLE openForAppend(const fs::path& path) {
    return CreateFileW(path.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                       kShareAll, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
}

// The size, or no limit if the file has been deleted or cannot be asked.
uint64_t sizeOf(HANDLE file) {
    FILE_STANDARD_INFO info{};
    if (!GetFileInformationByHandleEx(file, FileStandardInfo, &info, sizeof(info)) ||
        info.DeletePending || info.NumberOfLinks == 0) {
        return UINT64_MAX;
    }
    return static_cast<uint64_t>(info.EndOfFile.QuadPart);
}

bool renameTo(HANDLE file, const std::wstring& target) {
    const size_t size = sizeof(FILE_RENAME_INFO) + target.size() * sizeof(wchar_t);
    std::vector<std::byte> buffer(size);
    auto* const info = reinterpret_cast<FILE_RENAME_INFO*>(buffer.data());
    info->FileNameLength = static_cast<DWORD>(target.size() * sizeof(wchar_t));
    std::memcpy(info->FileName, target.data(), info->FileNameLength);
    // Also replaces a file that others are reading. Not all file systems can do that.
    info->Flags = FILE_RENAME_FLAG_REPLACE_IF_EXISTS | FILE_RENAME_FLAG_POSIX_SEMANTICS;
    if (SetFileInformationByHandle(file, FileRenameInfoEx, info, static_cast<DWORD>(size))) {
        return true;
    }
    info->Flags = 0;
    info->ReplaceIfExists = TRUE;
    return SetFileInformationByHandle(file, FileRenameInfo, info, static_cast<DWORD>(size)) !=
           FALSE;
}

// Makes a full log the old one. The size is asked of the very file that is renamed. So if another
// process does the same at the same time, the new file, which is not full, is left alone.
void rotateIfFull(const fs::path& path, uint64_t maxSize) {
    const HANDLE file = CreateFileW(path.c_str(), DELETE | FILE_READ_ATTRIBUTES | SYNCHRONIZE,
                                    kShareAll, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return;
    }
    if (const uint64_t size = sizeOf(file); size >= maxSize && size != UINT64_MAX) {
        renameTo(file, (path.parent_path() / kOldName).native());
    }
    CloseHandle(file);
}

class Lock {
public:
    explicit Lock(SRWLOCK& lock) : lock_(lock) { AcquireSRWLockExclusive(&lock_); }
    ~Lock() { ReleaseSRWLockExclusive(&lock_); }
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;

private:
    SRWLOCK& lock_;
};

LPTOP_LEVEL_EXCEPTION_FILTER earlierFilter = nullptr;
_crt_signal_t earlierAbort = SIG_DFL;
_invalid_parameter_handler earlierInvalidParameter = nullptr;

void writeException(const EXCEPTION_RECORD& record) {
    // Of a longer module path only the end is told, which has the file name. In UTF-8 it takes up
    // to three bytes for each unit, and has to fit into the line of writeInCrash().
    constexpr DWORD kMaxName = 1000;
    // Inte på stacken, för den kan vara åt helvete slut.
    static wchar_t name[32768];
    static char text[3 * kMaxName + 100];

    // Neither of these waits for another thread, unlike the functions about modules.
    MEMORY_BASIC_INFORMATION memory{};
    const bool inModule =
        VirtualQuery(record.ExceptionAddress, &memory, sizeof(memory)) != 0 &&
        memory.Type == MEM_IMAGE;
    const auto address = reinterpret_cast<uintptr_t>(record.ExceptionAddress);
    const auto module = inModule ? reinterpret_cast<uintptr_t>(memory.AllocationBase) : 0;
    char* out = text;
    const auto left = [&] { return static_cast<ptrdiff_t>(std::end(text) - out); };
    out = std::format_to_n(out, left(), "exception 0x{:08X} at 0x{:016X}", record.ExceptionCode,
                           address)
              .out;
    if (inModule) {
        out = std::format_to_n(out, left(), ", module at 0x{:016X} + 0x{:X}", module,
                               address - module)
                  .out;
    }
    if ((record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION ||
         record.ExceptionCode == EXCEPTION_IN_PAGE_ERROR) &&
        record.NumberParameters >= 2) {
        const ULONG_PTR kind = record.ExceptionInformation[0];
        out = std::format_to_n(out, left(), ", {} 0x{:016X}",
                               kind == 0   ? "reading"
                               : kind == 1 ? "writing"
                                           : "executing",
                               record.ExceptionInformation[1])
                  .out;
    }
    file().writeInCrash("crash", {text, static_cast<size_t>(out - text)});

    // Sist, för den kan få vänta på en tråd som håller på att ladda en jävla modul.
    if (inModule) {
        const DWORD length = GetModuleFileNameW(static_cast<HMODULE>(memory.AllocationBase), name,
                                                static_cast<DWORD>(std::size(name)));
        DWORD start = length > kMaxName ? length - kMaxName : 0;
        if (start > 0 && IS_LOW_SURROGATE(name[start])) {
            ++start;  // Not half a character.
        }
        out = text;
        out = std::format_to_n(out, left(), "module at 0x{:016X} is \"{}", module,
                               start > 0 ? "..." : "")
                  .out;
        out += WideCharToMultiByte(CP_UTF8, 0, name + start, static_cast<int>(length - start), out,
                                   static_cast<int>(left() - 1), nullptr, nullptr);
        *out++ = '"';
        file().writeInCrash("crash", {text, static_cast<size_t>(out - text)});
    }
}

LONG WINAPI onException(EXCEPTION_POINTERS* exception) {
    // Only the first, as other threads may crash too, and so may this function.
    static std::atomic_flag done;
    if (!done.test_and_set()) {
        try {
            writeException(*exception->ExceptionRecord);
        } catch (...) {
            // Själva kraschen är för fan viktigare.
        }
    }
    return earlierFilter != nullptr ? earlierFilter(exception) : EXCEPTION_CONTINUE_SEARCH;
}

void onAbort(int signal) {
    file().writeInCrash("crash", "abort() was called, as for an exception that nothing handles");
    if (earlierAbort != SIG_DFL && earlierAbort != SIG_IGN) {
        earlierAbort(signal);
    }
}

// The C library calls this for a wrong argument, such as a buffer that is too small. Without it,
// the process would end past the two handlers above. What it is told is empty in a Release build.
void onInvalidParameter(const wchar_t* expression, const wchar_t* function, const wchar_t* source,
                        unsigned line, uintptr_t reserved) {
    file().writeInCrash("crash", "a C library function was called with an invalid argument");
    if (earlierInvalidParameter == nullptr) {
        __fastfail(FAST_FAIL_INVALID_ARG);  // As the C library does by itself.
    }
    earlierInvalidParameter(expression, function, source, line, reserved);
}

}  // namespace

std::string formatLine(const Event& event) {
    std::wstring message;
    message.reserve(event.message.size());
    for (const wchar_t c : event.message) {
        if (isLineBreakOrControl(c)) {
            std::format_to(std::back_inserter(message), L"<U+{:04X}>", static_cast<unsigned>(c));
        } else {
            message += c;
        }
    }
    char start[128];
    std::string line(start, formatStart(start, sizeof(start), event));
    const size_t used = line.size();
    const int size = static_cast<int>(message.size());
    const int length =
        WideCharToMultiByte(CP_UTF8, 0, message.data(), size, nullptr, 0, nullptr, nullptr);
    line.resize(used + static_cast<size_t>(length));
    WideCharToMultiByte(CP_UTF8, 0, message.data(), size, line.data() + used, length, nullptr,
                        nullptr);
    return line + "\r\n";
}

bool File::open(const fs::path& folder, const fs::path& fallback) noexcept {
    const KeepLastError keep;
    close();
    try {
        const auto tryFolder = [&](const fs::path& candidate) {
            const fs::path path = extendedPath((candidate / kName).native());
            const HANDLE file = openForAppend(path);
            if (file == INVALID_HANDLE_VALUE) {
                return false;
            }
            const Lock lock(lock_);
            path_ = path;
            plainPath_ = candidate / kName;
            handle_ = file;
            open_ = true;
            return true;
        };
        DWORD error = ERROR_PATH_NOT_FOUND;
        if (!folder.empty()) {
            if (tryFolder(folder)) {
                return true;
            }
            error = GetLastError();
        }
        if (fallback.empty()) {
            return false;
        }
        std::error_code ignored;  // Without the folder, opening the file fails.
        fs::create_directories(extendedPath(fallback.native()), ignored);
        if (!tryFolder(fallback)) {
            return false;
        }
        write(Level::Warning, "log",
              std::format(L"this log is here because \"{}\" cannot be written: {}",
                          (folder / kName).native(), errorText(error)));
        return true;
    } catch (...) {
        return isOpen();
    }
}

void File::close() noexcept {
    const KeepLastError keep;
    const Lock lock(lock_);
    open_ = false;
    if (const HANDLE file = handle_.exchange(INVALID_HANDLE_VALUE); file != INVALID_HANDLE_VALUE) {
        CloseHandle(file);
    }
}

// Makes sure that `handle_` is a log with room. False if there can be none right now. The caller
// holds the lock.
bool File::prepare() {
    const HANDLE current = handle_;
    const uint64_t size = current != INVALID_HANDLE_VALUE ? sizeOf(current) : UINT64_MAX;
    if (size < maxSize_) {
        return true;
    }
    // Full, or no longer there. Another process may have started a new one already.
    rotateIfFull(path_, maxSize_);
    const HANDLE fresh = openForAppend(path_);
    if (fresh == INVALID_HANDLE_VALUE) {
        return size < 2 * maxSize_;
    }
    handle_ = fresh;
    if (current != INVALID_HANDLE_VALUE) {
        CloseHandle(current);
    }
    return sizeOf(fresh) < 2 * maxSize_;
}

void File::write(Level level, std::string_view area, std::wstring_view message) noexcept {
    if (!isOpen()) {
        return;
    }
    const KeepLastError keep;
    try {
        const Lock lock(lock_);  // Before the time is taken, so that the lines are in order.
        Event event = eventNow(level, area);
        event.message = message;
        const std::string line = formatLine(event);
        if (isOpen() && prepare()) {
            DWORD written = 0;
            WriteFile(handle_, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
        }
    } catch (...) {
        // Minnet kan vara slut, till exempel. Då klarar vi oss utan raden, skit samma.
    }
}

void File::writeInCrash(std::string_view area, std::string_view text) noexcept {
    if (!isOpen()) {
        return;
    }
    const KeepLastError keep;
    // The lock may be held by the very thread that crashed. Without it, the worst that can happen
    // is that another thread is just closing the file, and the line is lost.
    bool locked = false;
    for (int attempt = 0; attempt < 50 && !locked; ++attempt) {
        locked = TryAcquireSRWLockExclusive(&lock_) != FALSE;
        if (!locked) {
            Sleep(1);
        }
    }
    static char line[4096];
    try {
        size_t size = formatStart(line, 256, eventNow(Level::Error, area));
        const size_t length = std::min(text.size(), sizeof(line) - 2 - size);
        std::memcpy(line + size, text.data(), length);
        size += length;
        line[size++] = '\r';
        line[size++] = '\n';
        DWORD written = 0;
        WriteFile(handle_, line, static_cast<DWORD>(size), &written, nullptr);
    } catch (...) {
    }
    if (locked) {
        ReleaseSRWLockExclusive(&lock_);
    }
}

File& file() noexcept {
    // Never destroyed: a scan that is left behind may still write while the process ends.
    alignas(File) static std::byte memory[sizeof(File)];
    static File* const instance = new (memory) File;
    return *instance;
}

std::wstring errorText(DWORD error) {
    wchar_t text[512];
    const DWORD length =
        FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error,
                       0, text, static_cast<DWORD>(std::size(text)), nullptr);
    std::wstring_view meaning(text, length);
    while (!meaning.empty() && (isLineBreakOrControl(meaning.back()) || meaning.back() == L' ')) {
        meaning.remove_suffix(1);
    }
    return meaning.empty() ? std::format(L"error {}", error)
                           : std::format(L"error {} ({})", error, meaning);
}

std::wstring currentException() {
    try {
        throw;
    } catch (const std::exception& exception) {
        const std::string text = std::format("{}: {}", typeid(exception).name(), exception.what());
        const int size = static_cast<int>(text.size());
        const int length = MultiByteToWideChar(CP_ACP, 0, text.data(), size, nullptr, 0);
        std::wstring result(static_cast<size_t>(length), L'\0');
        MultiByteToWideChar(CP_ACP, 0, text.data(), size, result.data(), length);
        return result;
    } catch (...) {
        return L"unknown exception";
    }
}

void installCrashHandler() noexcept {
    // Leaves room on the stack of this thread to handle that it is used up.
    ULONG stack = 64 * 1024;
    SetThreadStackGuarantee(&stack);
    earlierFilter = SetUnhandledExceptionFilter(onException);
    if (const _crt_signal_t earlier = std::signal(SIGABRT, onAbort); earlier != SIG_ERR) {
        earlierAbort = earlier;
    }
    earlierInvalidParameter = _set_invalid_parameter_handler(onInvalidParameter);
}

}  // namespace gz::log
