#pragma once

#include <windows.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>

// The debug log: one event per line, in UTF-8. Nothing here throws, shows a message or changes what
// GetLastError() returns, unless stated. Never log window titles, file contents or environment
// variables.
namespace gz::log {

enum class Level { Info, Warning, Error };

struct Event {
    SYSTEMTIME time{};
    int utcOffsetMinutes = 0;
    Level level = Level::Info;
    DWORD pid = 0;
    DWORD tid = 0;
    std::string_view area;
    std::wstring_view message;
};

// With the line end. Control characters and line breaks in the message become `<U+000A>` and so on,
// which cannot be mistaken for a part of a path. May throw if there is no memory.
std::string formatLine(const Event& event);

// `debug.log` in a folder. Any number of objects, threads and processes may write to the same file,
// and others may read, copy or rename it meanwhile.
class File {
public:
    static constexpr uint64_t kMaxSize = 5 * 1024 * 1024;

    // A file that has reached `maxSize` becomes `debug.old.log`. If that is not possible, because
    // another program holds one of the two, the file grows to twice the size and lines are dropped.
    explicit File(uint64_t maxSize = kMaxSize) : maxSize_(maxSize) {}
    ~File() { close(); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;

    // Uses `fallback`, which is created if needed, if there can be no log in `folder`. The first
    // line then says so. If false, there is no log and write() does nothing.
    bool open(const std::filesystem::path& folder, const std::filesystem::path& fallback) noexcept;
    void close() noexcept;
    bool isOpen() const noexcept { return open_; }
    // Where it was opened. Empty if it never was. Not while open() runs on another thread.
    const std::filesystem::path& path() const noexcept { return plainPath_; }

    void write(Level level, std::string_view area, std::wstring_view message) noexcept;

    // For a process that is crashing: neither allocates nor waits long. `text` is written as it is
    // after the usual start of a line, up to about 4000 bytes.
    void writeInCrash(std::string_view area, std::string_view text) noexcept;

private:
    bool prepare();

    const uint64_t maxSize_;
    SRWLOCK lock_ = SRWLOCK_INIT;
    std::filesystem::path path_;
    std::filesystem::path plainPath_;  // As the user knows it.
    std::atomic<HANDLE> handle_ = INVALID_HANDLE_VALUE;  // May be invalid between two writes.
    std::atomic<bool> open_ = false;
};

// The log of this process. Until open() has been called, for example in tests, nothing is written.
File& file() noexcept;

class KeepLastError {
public:
    KeepLastError() : error_(GetLastError()) {}
    ~KeepLastError() { SetLastError(error_); }
    KeepLastError(const KeepLastError&) = delete;
    KeepLastError& operator=(const KeepLastError&) = delete;

private:
    DWORD error_;
};

// `makeText` returns the message. It is only called if there is a log, and may throw.
template <typename MakeText>
void write(Level level, std::string_view area, const MakeText& makeText) noexcept {
    if (!file().isOpen()) {
        return;
    }
    const KeepLastError keep;
    try {
        file().write(level, area, makeText());
    } catch (...) {
        // Such as no memory. The app goes on without this line.
    }
}

template <typename MakeText>
void info(std::string_view area, const MakeText& makeText) noexcept {
    write(Level::Info, area, makeText);
}

template <typename MakeText>
void warning(std::string_view area, const MakeText& makeText) noexcept {
    write(Level::Warning, area, makeText);
}

template <typename MakeText>
void error(std::string_view area, const MakeText& makeText) noexcept {
    write(Level::Error, area, makeText);
}

// For something that is looked at again and again: writes only what differs from the last time.
class OnChange {
public:
    template <typename MakeText>
    void write(Level level, std::string_view area, const MakeText& makeText) noexcept {
        if (!file().isOpen()) {
            return;
        }
        const KeepLastError keep;
        try {
            std::wstring text = makeText();
            if (text != last_) {
                file().write(level, area, text);
                last_ = std::move(text);
            }
        } catch (...) {
        }
    }
    void reset() noexcept { last_.clear(); }

private:
    std::wstring last_;
};

// For messages. These may throw if there is no memory, so call them in `makeText`.

// Such as `error 5 (Access is denied.)`.
std::wstring errorText(DWORD error);

// Type and text of the exception being handled. Only inside a `catch`.
std::wstring currentException();

// Logs crashes: exceptions that nothing handles, abort(), and wrong arguments for the C library.
// Then goes on to whatever handled them before. Call it once, on the main thread.
void installCrashHandler() noexcept;

}  // namespace gz::log
