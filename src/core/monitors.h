#pragma once

#include "core/store.h"

#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gz {

// A monitor as it is connected right now. Only `id` may be saved.
struct Monitor {
    MonitorId id;
    HMONITOR handle;
    RECT bounds;
    bool primary;
};

// The screens that show the desktop, one entry each. Mirrored screens have their own ids but share
// the same handle and bounds. Empty if Windows cannot tell, for example without an interactive
// desktop. Call again on WM_DISPLAYCHANGE: the result goes stale, and one made during the change
// may miss a screen or give it the handle and bounds of another. What Windows failed to tell is
// added to `problems`, for the log.
std::vector<Monitor> connectedMonitors(std::vector<std::wstring>* problems = nullptr);

// The id of a screen from what Windows tells about it. `name` is all zeros if it cannot be read.
MonitorId makeMonitorId(const DISPLAYCONFIG_PATH_TARGET_INFO& target,
                        const DISPLAYCONFIG_TARGET_DEVICE_NAME& name);

// The three-letter maker code from the EDID bytes as Windows returns them. Empty if they do not
// hold three letters.
std::string decodeMaker(uint16_t edidManufactureId);

// Finds the monitor by maker, product, connector and target id, never by label. Also finds it
// after a switch between mirrored and extended, although its target id may then be another one.
// Null if it is not in the list, which must outlive the result, or if several fit equally well.
const Monitor* findMonitor(const std::vector<Monitor>& monitors, const MonitorId& id);

// Whether the very same is saved, but for the label.
bool sameMonitor(const std::optional<MonitorId>& a, const std::optional<MonitorId>& b);

std::wstring describe(const MonitorId& id);

std::wstring describe(const std::optional<MonitorId>& id);

// Whether the monitor is connected, for the log. With its target id if that is another one now.
std::wstring describeConnection(const std::vector<Monitor>& monitors, const MonitorId& id);

}  // namespace gz
