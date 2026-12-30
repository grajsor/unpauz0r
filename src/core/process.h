#pragma once

#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace gz {

// A process for good: Windows uses a pid again, but not with the same start time.
struct ProcessId {
    DWORD pid = 0;
    uint64_t startTime = 0;

    bool operator==(const ProcessId&) const = default;
};

// Empty if there is no such process, or it may not be asked.
std::optional<ProcessId> processId(DWORD pid);

// Whether this very process still runs. False if it may not be asked.
bool isRunning(const ProcessId& process);

// Whether it runs as administrator. Empty if that cannot be told.
std::optional<bool> isElevated(DWORD pid);

// The exe names of what has started this process, the nearest first. Ends at the first one that does
// not run any more.
std::vector<std::wstring> startersOf(DWORD pid);

std::wstring currentExe();

std::vector<DWORD> processesOf(const std::filesystem::path& exe);

// Starts the program that the process `pid` runs again, with `arguments` and with no more rights
// than that process has. So whoever can choose `pid` gains nothing from an administrator. Returns 0
// or a Windows error.
DWORD startSameProgram(DWORD pid, const std::wstring& arguments);

// The user this process runs as. Empty if Windows cannot tell.
std::wstring currentUserSid();

}  // namespace gz
