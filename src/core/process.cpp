#include "core/process.h"

#include <sddl.h>
#include <tlhelp32.h>

#include <map>
#include <memory>
#include <vector>

namespace gz {
namespace {

struct Closer {
    using pointer = HANDLE;
    void operator()(HANDLE handle) const { CloseHandle(handle); }
};
using Handle = std::unique_ptr<HANDLE, Closer>;

Handle openProcess(DWORD pid) {
    return Handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
}

Handle openToken(HANDLE process, DWORD access = TOKEN_QUERY) {
    HANDLE token = nullptr;
    OpenProcessToken(process, access, &token);
    return Handle(token);
}

std::optional<bool> isElevatedProcess(HANDLE process) {
    const Handle token = openToken(process);
    TOKEN_ELEVATION elevation{};
    DWORD size = 0;
    if (!token || !GetTokenInformation(token.get(), TokenElevation, &elevation, sizeof(elevation),
                                       &size)) {
        return std::nullopt;
    }
    return elevation.TokenIsElevated != 0;
}

}  // namespace

std::optional<ProcessId> processId(DWORD pid) {
    const Handle process = openProcess(pid);
    FILETIME start{};
    FILETIME end{};
    FILETIME kernel{};
    FILETIME user{};
    if (!process || !GetProcessTimes(process.get(), &start, &end, &kernel, &user)) {
        return std::nullopt;
    }
    return ProcessId{pid, (static_cast<uint64_t>(start.dwHighDateTime) << 32) |
                              start.dwLowDateTime};
}

bool isRunning(const ProcessId& process) {
    // En död process svarar fortfarande så länge någon jävel håller kvar i den.
    const Handle handle = openProcess(process.pid);
    DWORD code = 0;
    return handle && processId(process.pid) == process &&
           GetExitCodeProcess(handle.get(), &code) && code == STILL_ACTIVE;
}

std::optional<bool> isElevated(DWORD pid) {
    const Handle process = openProcess(pid);
    return process ? isElevatedProcess(process.get()) : std::nullopt;
}

std::vector<std::wstring> startersOf(DWORD pid) {
    struct Entry {
        DWORD parent = 0;
        std::wstring name;
    };
    std::map<DWORD, Entry> all;
    const Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W entry{sizeof(entry)};
    for (BOOL more = Process32FirstW(snapshot.get(), &entry); more;
         more = Process32NextW(snapshot.get(), &entry)) {
        all[entry.th32ProcessID] = {entry.th32ParentProcessID, entry.szExeFile};
    }
    std::vector<std::wstring> names;
    auto current = all.find(pid);
    while (current != all.end() && names.size() < all.size()) {
        const auto parent = all.find(current->second.parent);
        if (parent == all.end()) {
            break;
        }
        // The parent may have ended, och Windows kan ha gett dess pid till någon helt annan jävel.
        const auto child = processId(current->first);
        const auto before = processId(parent->first);
        if (!child || !before || before->startTime > child->startTime) {
            break;
        }
        names.push_back(parent->second.name);
        current = parent;
    }
    return names;
}

std::vector<DWORD> processesOf(const std::filesystem::path& exe) {
    const auto same = [](const std::wstring& a, const std::wstring& b) {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
    };
    std::vector<DWORD> found;
    if (exe.empty()) {
        return found;
    }
    const std::wstring name = exe.filename().native();
    const Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    PROCESSENTRY32W entry{sizeof(entry)};
    for (BOOL more = Process32FirstW(snapshot.get(), &entry); more;
         more = Process32NextW(snapshot.get(), &entry)) {
        if (!same(entry.szExeFile, name)) {
            continue;
        }
        const Handle process = openProcess(entry.th32ProcessID);
        std::wstring path(32768, L'\0');
        DWORD size = static_cast<DWORD>(path.size());
        if (process && QueryFullProcessImageNameW(process.get(), 0, path.data(), &size)) {
            path.resize(size);
            if (same(path, exe.native())) {
                found.push_back(entry.th32ProcessID);
            }
        }
    }
    return found;
}

DWORD startSameProgram(DWORD pid, const std::wstring& arguments) {
    // Held all the time, so that Windows cannot give the pid to another process.
    const Handle process = openProcess(pid);
    std::wstring exe(32768, L'\0');
    DWORD size = static_cast<DWORD>(exe.size());
    if (!process || !QueryFullProcessImageNameW(process.get(), 0, exe.data(), &size)) {
        return GetLastError();
    }
    exe.resize(size);
    std::wstring command = L"\"" + exe + L"\" " + arguments;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    BOOL started = FALSE;
    if (!isElevatedProcess(GetCurrentProcess()).value_or(true) ||
        isElevatedProcess(process.get()).value_or(false)) {
        started = CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE,
                                 CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info);
    } else {
        // This process has more rights, which are not to be handed on.
        const Handle theirs =
            openToken(process.get(), TOKEN_QUERY | TOKEN_DUPLICATE | TOKEN_ASSIGN_PRIMARY);
        HANDLE copy = nullptr;
        if (!theirs || !DuplicateTokenEx(theirs.get(), MAXIMUM_ALLOWED, nullptr,
                                         SecurityImpersonation, TokenPrimary, &copy)) {
            return GetLastError();
        }
        const Handle token(copy);
        started = CreateProcessWithTokenW(token.get(), 0, exe.c_str(), command.data(), 0, nullptr,
                                          nullptr, &startup, &info);
    }
    if (!started) {
        return GetLastError();
    }
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    return 0;
}

std::wstring currentExe() {
    std::wstring path(32768, L'\0');  // No path is longer.
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return path;
}

std::wstring currentUserSid() {
    const Handle token = openToken(GetCurrentProcess());
    DWORD size = 0;
    GetTokenInformation(token.get(), TokenUser, nullptr, 0, &size);
    std::vector<BYTE> buffer(size);
    wchar_t* text = nullptr;
    if (size == 0 ||
        !GetTokenInformation(token.get(), TokenUser, buffer.data(), size, &size) ||
        !ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(buffer.data())->User.Sid,
                                &text)) {
        return {};
    }
    const std::wstring sid = text;
    LocalFree(text);
    return sid;
}

}  // namespace gz
