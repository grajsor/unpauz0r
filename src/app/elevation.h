#pragma once

#include "app/autostart.h"
#include "app/view_model.h"

#include <windows.h>

#include <functional>
#include <string>

namespace gz {

// The exit code of a process that was started for another user, see CommandLine.
constexpr int kOtherAccountCode = 3;

std::wstring quoteArgument(const std::wstring& argument);

std::wstring commandLineText(const CommandLine& commandLine);

// Starts this exe with `arguments`. Gives its process, or null and the Windows error.
struct Launched {
    HANDLE process = nullptr;
    DWORD error = 0;
};
using Launcher = std::function<Launched(const std::wstring& arguments)>;

Launcher administratorLauncher(HWND owner);

// If TakenOver, the new process waits for this one to undo its changes and to let go of `instance`.
// Else this one goes on. Waits for the user's answer, and then a few seconds at most.
ElevationResult restartElevated(CommandLine commandLine, const std::wstring& instance,
                                const Launcher& launch);

// The start entry of an instance with this data folder. Another one than the default has an entry of
// its own.
AutostartEntry autostartEntry(const std::optional<std::filesystem::path>& dataDir);

// By the new process, once it is sure that it takes over.
void announceTakeOver(const std::wstring& instance);

}  // namespace gz
