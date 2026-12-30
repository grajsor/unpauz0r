#include "core/monitors.h"

#include "core/log.h"

#include <algorithm>
#include <cwchar>
#include <format>
#include <iterator>
#include <utility>

namespace gz {
namespace {

struct DesktopMonitor {
    HMONITOR handle;
    MONITORINFOEXW info;
};

BOOL CALLBACK addDesktopMonitor(HMONITOR handle, HDC, LPRECT, LPARAM list) {
    DesktopMonitor monitor{handle, {}};
    monitor.info.cbSize = sizeof(monitor.info);
    if (GetMonitorInfoW(handle, &monitor.info)) {
        reinterpret_cast<std::vector<DesktopMonitor>*>(list)->push_back(monitor);
    }
    return TRUE;
}

// The active connections from a desktop picture (source) to a screen (target).
std::vector<DISPLAYCONFIG_PATH_INFO> activePaths(std::vector<std::wstring>& problems) {
    // Skärmarna kan ändras mellan de två anropen, och då räcker inte de jävla buffertarna.
    for (int attempt = 0; attempt < 10; ++attempt) {
        UINT32 pathCount = 0;
        UINT32 modeCount = 0;
        LONG result = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount);
        if (result != ERROR_SUCCESS) {
            problems.push_back(L"GetDisplayConfigBufferSizes failed: " +
                               log::errorText(static_cast<DWORD>(result)));
            return {};
        }
        std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
        result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount,
                                    modes.data(), nullptr);
        if (result == ERROR_SUCCESS) {
            paths.resize(pathCount);
            return paths;
        }
        if (result != ERROR_INSUFFICIENT_BUFFER) {
            problems.push_back(L"QueryDisplayConfig failed: " +
                               log::errorText(static_cast<DWORD>(result)));
            return {};
        }
    }
    problems.push_back(L"QueryDisplayConfig failed, as the displays kept changing");
    return {};
}

MonitorId readId(const DISPLAYCONFIG_PATH_TARGET_INFO& target,
                 std::vector<std::wstring>& problems) {
    DISPLAYCONFIG_TARGET_DEVICE_NAME name{};
    name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
    name.header.size = sizeof(name);
    name.header.adapterId = target.adapterId;
    name.header.id = target.id;
    if (const LONG result = DisplayConfigGetDeviceInfo(&name.header); result != ERROR_SUCCESS) {
        problems.push_back(std::format(L"the name of target id {} cannot be read: {}", target.id,
                                       log::errorText(static_cast<DWORD>(result))));
        name = {};
    }
    return makeMonitorId(target, name);
}

}  // namespace

std::vector<Monitor> connectedMonitors(std::vector<std::wstring>* problems) {
    std::vector<std::wstring> found;
    std::vector<DesktopMonitor> desktop;
    EnumDisplayMonitors(nullptr, nullptr, addDesktopMonitor, reinterpret_cast<LPARAM>(&desktop));

    std::vector<Monitor> monitors;
    for (const DISPLAYCONFIG_PATH_INFO& path : activePaths(found)) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof(source);
        source.header.adapterId = path.sourceInfo.adapterId;
        source.header.id = path.sourceInfo.id;
        if (const LONG result = DisplayConfigGetDeviceInfo(&source.header);
            result != ERROR_SUCCESS) {
            found.push_back(std::format(L"target id {} is left out, as its source cannot be read: "
                                        L"{}",
                                        path.targetInfo.id,
                                        log::errorText(static_cast<DWORD>(result))));
            continue;
        }
        // The device name holds the display number, so it is only good for this lookup.
        const auto match = std::ranges::find_if(desktop, [&](const DesktopMonitor& monitor) {
            return _wcsicmp(monitor.info.szDevice, source.viewGdiDeviceName) == 0;
        });
        if (match == desktop.end()) {
            found.push_back(
                std::format(L"target id {} is left out, as it shows no part of the desktop",
                            path.targetInfo.id));
            continue;
        }
        monitors.push_back({readId(path.targetInfo, found), match->handle, match->info.rcMonitor,
                            (match->info.dwFlags & MONITORINFOF_PRIMARY) != 0});
    }
    if (problems != nullptr) {
        problems->insert(problems->end(), std::make_move_iterator(found.begin()),
                         std::make_move_iterator(found.end()));
    }
    return monitors;
}

MonitorId makeMonitorId(const DISPLAYCONFIG_PATH_TARGET_INFO& target,
                        const DISPLAYCONFIG_TARGET_DEVICE_NAME& name) {
    MonitorId id;
    id.connector = static_cast<uint32_t>(target.outputTechnology);
    id.targetId = target.id;
    id.label = name.monitorFriendlyDeviceName;
    if (name.flags.edidIdsValid) {
        id.maker = decodeMaker(name.edidManufactureId);
        id.product = name.edidProductCodeId;
    }
    return id;
}

std::string decodeMaker(uint16_t edidManufactureId) {
    const unsigned bits = ((edidManufactureId & 0xFFu) << 8) | (edidManufactureId >> 8);
    std::string maker;
    for (const int shift : {10, 5, 0}) {
        const unsigned letter = (bits >> shift) & 0x1F;  // 1 is A.
        if (letter < 1 || letter > 26) {
            return {};
        }
        maker += static_cast<char>('A' + letter - 1);
    }
    return maker;
}

const Monitor* findMonitor(const std::vector<Monitor>& monitors, const MonitorId& id) {
    // Windows can add a bit in the high byte of the target id while a screen is mirrored: the same
    // TV on the same port was 0x04007105 mirrored and 0x00007105 extended. We know of no
    // documentation for this. It was observed on one PC, where the other screen of the mirrored
    // pair kept its id.
    constexpr uint32_t kPort = 0x00FFFFFF;
    for (const uint32_t mask : {UINT32_MAX, kPort}) {  // The very same target id wins.
        const auto fits = [&](const Monitor& monitor) {
            return monitor.id.maker == id.maker && monitor.id.product == id.product &&
                   monitor.id.connector == id.connector &&
                   (monitor.id.targetId & mask) == (id.targetId & mask);
        };
        const auto match = std::ranges::find_if(monitors, fits);
        if (match != monitors.end()) {
            // Hellre ingen alls än fel jävel av två.
            return std::ranges::count_if(monitors, fits) == 1 ? &*match : nullptr;
        }
    }
    return nullptr;
}

bool sameMonitor(const std::optional<MonitorId>& a, const std::optional<MonitorId>& b) {
    return a.has_value() == b.has_value() &&
           (!a || (a->maker == b->maker && a->product == b->product &&
                   a->connector == b->connector && a->targetId == b->targetId));
}

std::wstring describe(const MonitorId& id) {
    const std::wstring maker(id.maker.begin(), id.maker.end());
    return std::format(L"\"{}\", maker {}, product {}, connector {}, target id {}", id.label,
                       maker.empty() ? L"unknown" : maker, id.product, id.connector, id.targetId);
}

std::wstring describe(const std::optional<MonitorId>& id) {
    return id ? L"monitor " + describe(*id) : L"no monitor";
}

std::wstring describeConnection(const std::vector<Monitor>& monitors, const MonitorId& id) {
    const Monitor* const match = findMonitor(monitors, id);
    if (match == nullptr) {
        return L"not connected";
    }
    return match->id.targetId == id.targetId
               ? L"connected"
               : std::format(L"connected, now with target id {}", match->id.targetId);
}

}  // namespace gz
