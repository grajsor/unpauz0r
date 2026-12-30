#include "app/scan_log.h"

#include "app/view_model.h"
#include "core/game_path.h"
#include "core/log.h"

#include <windows.h>
#include <shellscalingapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cstdint>
#include <format>
#include <set>
#include <string>
#include <utility>

namespace gz {
namespace {

const wchar_t* text(Reason reason) {
    switch (reason) {
        case Reason::GameEngine:
            return L"listed: it uses a game engine";
        case Reason::StoreFolder:
            return L"listed: it is in the folder of a game store";
        case Reason::GamesFolder:
            return L"listed: it is in a folder with games of the user";
        case Reason::Saved:
            return L"listed: it is saved";
        case Reason::ShowAll:
            return L"listed: all apps are shown";
        case Reason::ThisApp:
            return L"not listed: it is this app";
        case Reason::WindowsFolder:
            return L"not listed: it is in the Windows folder";
        case Reason::EpicLauncher:
            return L"not listed: it is the Epic launcher";
        case Reason::NoSignOfGame:
            break;
    }
    return L"not listed: no game engine found, not in the folder of a game store, and not saved";
}

const wchar_t* text(SkipReason reason) {
    switch (reason) {
        case SkipReason::NoProcess:
            return L"its process cannot be opened";
        case SkipReason::NoTitle:
            return L"its window has no title";
        case SkipReason::Cloaked:
            return L"its window is hidden by Windows, as on another virtual desktop";
        case SkipReason::ToolWindow:
            return L"it only has a tool window";
        case SkipReason::Owned:
            break;
    }
    return L"its window belongs to another window";
}

template <typename Pids>
std::wstring pidList(const Pids& pids) {
    std::wstring list;
    for (const DWORD pid : pids) {
        list += (list.empty() ? L"" : L", ") + std::to_wstring(pid);
    }
    return list;
}

std::wstring describe(const Decision& decision) {
    const bool fixed =
        decision.reason == Reason::ThisApp || decision.reason == Reason::WindowsFolder;
    return std::format(L"pid {}, engine {}: {}", pidList(decision.pids),
                       decision.engine ? engineLabel(*decision.engine)
                       : fixed         ? L"not checked"
                                       : L"not checked, as the file cannot be found",
                       text(decision.reason));
}

// The apps with visible windows, none of which counts as an app window.
struct WindowlessApp {
    std::set<DWORD> pids;
    SkipReason reason = SkipReason::Owned;
};

// Works without opening the process. Empty if it has ended.
std::wstring processName(DWORD pid) {
    std::wstring name;
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return name;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more;
         more = Process32NextW(snapshot, &entry)) {
        if (entry.th32ProcessID == pid) {
            name = entry.szExeFile;
            break;
        }
    }
    CloseHandle(snapshot);
    return name;
}

std::wstring describe(const Monitor& monitor, const std::vector<Monitor>& all) {
    const RECT& bounds = monitor.bounds;
    std::wstring line = std::format(L"monitor {}, bounds ({}, {}) to ({}, {})",
                                    describe(monitor.id), bounds.left, bounds.top, bounds.right,
                                    bounds.bottom);
    UINT dpi = 0;
    UINT same = 0;
    line += SUCCEEDED(GetDpiForMonitor(monitor.handle, MDT_EFFECTIVE_DPI, &dpi, &same))
                ? std::format(L", {} DPI", dpi)
                : L", unknown DPI";
    if (monitor.primary) {
        line += L", primary";
    }
    std::set<uint32_t> mirrors;
    for (const Monitor& other : all) {
        if (&other != &monitor && other.handle == monitor.handle) {
            mirrors.insert(other.id.targetId);
        }
    }
    if (!mirrors.empty()) {
        line += L", mirrors target id " + pidList(mirrors);
    }
    return line;
}

}  // namespace

void ScanLog::update(const ScanReport& report) noexcept {
    if (!log::file().isOpen()) {
        return;
    }
    const log::KeepLastError keep;
    try {
        const bool appsChanged = updateApps(report);
        const bool monitorsChanged = updateMonitors(report);
        const bool slow = isNewlySlow(report.duration);
        if (appsChanged || monitorsChanged || slow) {
            log::info("scan", [&] {
                return std::format(
                    L"listed {} of {} apps in {} ms{}, show all apps is {}",
                    std::ranges::count_if(report.decisions, &Decision::listed),
                    report.decisions.size(), report.duration.count(), slow ? L" (slow)" : L"",
                    report.showAll ? L"on" : L"off");
            });
        }
    } catch (...) {
    }
}

bool ScanLog::updateApps(const ScanReport& report) {
    std::map<std::wstring, std::wstring, PathLess> apps;
    for (const Decision& decision : report.decisions) {
        apps.emplace(decision.exePath, describe(decision));
    }
    std::map<std::wstring, WindowlessApp, PathLess> windowless;
    std::map<DWORD, DWORD> unopened;
    for (const SkippedWindow& window : report.windows.skipped) {
        if (window.reason == SkipReason::NoProcess) {
            unopened.emplace(window.pid, window.error);
            continue;
        }
        // Delar av Windows kommer och går hela jävla tiden och listas ändå aldrig.
        const std::wstring path = normalizeExePath(window.exePath);
        if (!apps.contains(path) && !isInWindowsFolder(path)) {
            WindowlessApp& app = windowless[path];
            app.pids.insert(window.pid);
            app.reason = std::min(app.reason, window.reason);
        }
    }
    for (const auto& [path, app] : windowless) {
        apps.emplace(path, std::format(L"pid {}: not listed: {}", pidList(app.pids),
                                       text(app.reason)));
    }

    bool changed = false;
    for (const auto& [path, now] : apps) {
        const auto before = apps_.find(path);
        if (before != apps_.end() && before->second == now) {
            continue;
        }
        changed = true;
        log::info("scan", [&] {
            return std::format(L"app {}: \"{}\", {}",
                               before == apps_.end() ? L"found" : L"changed", path, now);
        });
    }
    for (const auto& [path, before] : apps_) {
        if (!apps.contains(path)) {
            changed = true;
            log::info("scan",
                      [&] { return std::format(L"app gone: \"{}\", was {}", path, before); });
        }
    }
    for (const auto& [pid, error] : unopened) {
        const auto before = unopened_.find(pid);
        if (before == unopened_.end() || before->second != error) {
            changed = true;
            log::warning("scan", [&] {
                return std::format(L"app found: \"{}\", pid {}: not listed: {}: {}",
                                   processName(pid), pid, text(SkipReason::NoProcess),
                                   log::errorText(error));
            });
        }
    }
    for (const auto& [pid, error] : unopened_) {
        if (!unopened.contains(pid)) {
            changed = true;
            log::info("scan", [&] {
                return std::format(L"app gone: pid {}, which could not be opened", pid);
            });
        }
    }
    apps_ = std::move(apps);
    unopened_ = std::move(unopened);
    return changed;
}

bool ScanLog::updateMonitors(const ScanReport& report) {
    std::vector<std::wstring> lines;
    for (const Monitor& monitor : report.monitors) {
        lines.push_back(describe(monitor, report.monitors));
    }
    for (const std::wstring& problem : report.monitorProblems) {
        lines.push_back(L"problem: " + problem);
    }
    std::ranges::sort(lines);  // Windows kan rada upp dem i vilken jävla ordning som helst.
    if (monitorsKnown_ && lines == monitors_) {
        return false;
    }
    log::info("monitors", [&] {
        const size_t count = report.monitors.size();
        return count == 0 ? L"no monitors are connected"
                          : std::format(L"{} connected{}", count, monitorsKnown_ ? L" now" : L"");
    });
    for (const std::wstring& line : lines) {
        log::info("monitors", [&] { return line; });
    }
    monitors_ = std::move(lines);
    monitorsKnown_ = true;
    return true;
}

bool ScanLog::isNewlySlow(std::chrono::milliseconds duration) {
    if (duration <= kSlow) {
        fastScans_ = std::min(fastScans_ + 1, kFastScans);
        return false;
    }
    return std::exchange(fastScans_, 0) == kFastScans;
}

}  // namespace gz
