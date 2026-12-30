#include "core/data_file.h"

#include "core/game_path.h"
#include "core/log.h"

#include <windows.h>

#include <format>
#include <system_error>

namespace gz {
namespace {

class Handle {
public:
    explicit Handle(HANDLE handle) : handle_(handle) {}
    ~Handle() {
        if (valid()) {
            CloseHandle(handle_);
        }
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;

    bool valid() const { return handle_ != INVALID_HANDLE_VALUE; }
    HANDLE get() const { return handle_; }

private:
    HANDLE handle_;
};

void logFailure(const wchar_t* action, const std::filesystem::path& path, DWORD error) {
    log::error("store", [&] {
        return std::format(L"could not {} \"{}\": {}", action, path.native(),
                           log::errorText(error));
    });
}

FileStatus readFile(const std::filesystem::path& path, std::string& bytes) {
    const Handle file(CreateFileW(path.c_str(), GENERIC_READ,
                                  FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!file.valid()) {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            return FileStatus::Missing;
        }
        logFailure(L"open", path, error);
        return FileStatus::Unreadable;
    }
    char buffer[4096];
    DWORD count = 0;
    do {
        if (!ReadFile(file.get(), buffer, sizeof(buffer), &count, nullptr)) {
            logFailure(L"read", path, GetLastError());
            return FileStatus::Unreadable;
        }
        bytes.append(buffer, count);
    } while (count != 0);
    return FileStatus::Ok;
}

bool writeAndFlush(HANDLE file, const std::string& bytes) {
    DWORD written = 0;
    return WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
           written == bytes.size() && FlushFileBuffers(file);
}

}  // namespace

FileStatus readDataFile(const std::filesystem::path& path, std::string& bytes) {
    return readFile(extendedPath(path.native()), bytes);
}

bool writeDataFile(const std::filesystem::path& plainPath, const std::string& bytes,
                   const std::optional<std::string>* known) {
    const std::filesystem::path path = extendedPath(plainPath.native());
    if (known != nullptr) {
        std::string found;
        const FileStatus status = readFile(path, found);
        if (status == FileStatus::Unreadable) {
            return false;
        }
        if (status == FileStatus::Ok && found != *known) {
            log::error("store", [&] {
                return std::format(L"did not replace \"{}\", as something else has changed it",
                                   path.native());
            });
            return false;
        }
    }

    std::error_code ignored;  // If the folder is not there, creating the file fails.
    std::filesystem::create_directories(path.parent_path(), ignored);

    std::filesystem::path temporary = path;
    temporary += L".tmp";
    bool written = false;
    {
        const Handle file(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                      FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!file.valid()) {
            logFailure(L"create", temporary, GetLastError());
            return false;
        }
        written = writeAndFlush(file.get(), bytes);
        if (!written) {
            logFailure(L"write", temporary, GetLastError());
        }
    }
    if (written) {
        if (MoveFileExW(temporary.c_str(), path.c_str(),
                        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            return true;
        }
        logFailure(L"replace", path, GetLastError());
    }
    DeleteFileW(temporary.c_str());
    return false;
}

bool setAside(const std::filesystem::path& plainPath) {
    const std::filesystem::path path = extendedPath(plainPath.native());
    SYSTEMTIME now{};
    GetSystemTime(&now);
    wchar_t suffix[40];
    swprintf_s(suffix, L".corrupt-%04u%02u%02u-%02u%02u%02u", now.wYear, now.wMonth, now.wDay,
               now.wHour, now.wMinute, now.wSecond);
    for (int attempt = 1; attempt <= 100; ++attempt) {
        std::filesystem::path target = path;
        target += suffix;
        if (attempt > 1) {
            target += L"-" + std::to_wstring(attempt);
        }
        if (MoveFileExW(path.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) {
            log::warning("store", [&] {
                return std::format(L"set aside \"{}\" as \"{}\"", path.native(), target.native());
            });
            return true;
        }
        if (const DWORD error = GetLastError(); error != ERROR_ALREADY_EXISTS) {
            logFailure(L"set aside", path, error);
            return false;
        }
    }
    logFailure(L"set aside", path, ERROR_ALREADY_EXISTS);
    return false;
}

bool isValidUtf16(const std::wstring& text) {
    return text.empty() ||
           WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                               static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr) != 0;
}

std::string toUtf8(const std::wstring& text) {
    const int size = static_cast<int>(text.size());
    const int length =
        WideCharToMultiByte(CP_UTF8, 0, text.data(), size, nullptr, 0, nullptr, nullptr);
    std::string result(static_cast<size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), size, result.data(), length, nullptr, nullptr);
    return result;
}

std::wstring toWide(const std::string& text) {
    const int size = static_cast<int>(text.size());
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0);
    std::wstring result(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), size, result.data(), length);
    return result;
}

}  // namespace gz
