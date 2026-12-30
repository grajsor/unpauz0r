#pragma once

#include "core/discovery.h"
#include "core/monitors.h"

#include <chrono>
#include <map>
#include <string>
#include <vector>

namespace gz {

struct ScanReport {
    WindowScan windows;
    std::vector<Decision> decisions;
    std::vector<Monitor> monitors;
    std::vector<std::wstring> monitorProblems;
    bool showAll = false;
    std::chrono::milliseconds duration{0};
};

// Writes to the log what differs from the scan before. Keep one object for repeated scans.
class ScanLog {
public:
    static constexpr std::chrono::milliseconds kSlow{250};

    void update(const ScanReport& report) noexcept;

private:
    bool updateApps(const ScanReport& report);
    bool updateMonitors(const ScanReport& report);
    bool isNewlySlow(std::chrono::milliseconds duration);

    std::map<std::wstring, std::wstring, PathLess> apps_;
    std::map<DWORD, DWORD> unopened_;                      // Windows error by process id.
    std::vector<std::wstring> monitors_;
    bool monitorsKnown_ = false;
    int fastScans_ = kFastScans;

    // So many fast scans have to pass until a slow one is news again.
    static constexpr int kFastScans = 30;
};

}  // namespace gz
