#pragma once

#include "core/store.h"

#include <windows.h>

#include <string>

namespace gz {

enum class Autostart {
    Off,
    RunKey,
    Task,    // A scheduled task, as only that can start an app as administrator without asking.
};

Autostart wantedAutostart(const Settings& settings);

// Only an administrator can make the task. Until then the Run key has to do.
Autostart possibleAutostart(const Settings& settings, bool elevated, Autostart current);

inline constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

class AutostartEntry {
public:
    // `runKey` is below HKEY_CURRENT_USER. `name` is that of its value and of the task.
    // `arguments` are for the app.
    AutostartEntry(std::wstring runKey, std::wstring name, std::wstring arguments)
        : runKey_(std::move(runKey)), name_(std::move(name)), arguments_(std::move(arguments)) {}

    // Makes it the only entry, and right for `exe`. Changes only what has to be. Returns 0 or a
    // Windows error.
    DWORD apply(Autostart wanted, const std::wstring& exe);

    Autostart current(const std::wstring& exe) const;

private:
    std::wstring runCommand(const std::wstring& exe) const;

    const std::wstring runKey_;
    const std::wstring name_;
    const std::wstring arguments_;
};

// The task: when `user` (a SID) signs in, with the highest rights the user has.
std::wstring taskXml(const std::wstring& exe, const std::wstring& arguments,
                     const std::wstring& user);

}  // namespace gz
