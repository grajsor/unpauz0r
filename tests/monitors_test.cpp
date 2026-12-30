#include "core/monitors.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <cstdint>
#include <cwchar>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using gz::connectedMonitors;
using gz::decodeMaker;
using gz::describeConnection;
using gz::findMonitor;
using gz::makeMonitorId;
using gz::Monitor;
using gz::MonitorId;

namespace {

Monitor makeMonitor(MonitorId id, uintptr_t handle, RECT bounds, bool primary = false) {
    return {std::move(id), reinterpret_cast<HMONITOR>(handle), bounds, primary};
}

const Monitor left = makeMonitor({"GSM", 100, 10, 1, L"Left"}, 1, {0, 0, 1920, 1080}, true);
const Monitor right = makeMonitor({"DEL", 200, 5, 2, L"Right"}, 2, {1920, 0, 3840, 1080});

// Two monitors of the same model on different ports.
const Monitor twinPort1 = makeMonitor({"GSM", 100, 10, 11, L"Twin"}, 11, {0, 0, 1920, 1080});
const Monitor twinPort2 = makeMonitor({"GSM", 100, 10, 12, L"Twin"}, 12, {1920, 0, 3840, 1080});

// One real screen, as Windows told it while it was mirrored and while the desktop was extended.
const Monitor tvMirrored =
    makeMonitor({"GSM", 1, 5, 0x04007105, L"LG TV"}, 21, {0, 0, 1920, 1080});
const Monitor tvExtended =
    makeMonitor({"GSM", 1, 5, 0x00007105, L"LG TV"}, 22, {3840, 0, 5760, 1080});
const Monitor tvOtherPort =
    makeMonitor({"GSM", 1, 5, 0x00007102, L"LG TV"}, 23, {1920, 0, 3840, 1080});

DISPLAYCONFIG_PATH_TARGET_INFO makeTarget() {
    DISPLAYCONFIG_PATH_TARGET_INFO target{};
    target.outputTechnology = DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EXTERNAL;
    target.id = 4357;
    return target;
}

DISPLAYCONFIG_TARGET_DEVICE_NAME makeTargetName(bool edidIdsValid) {
    DISPLAYCONFIG_TARGET_DEVICE_NAME name{};
    name.flags.edidIdsValid = edidIdsValid ? 1 : 0;
    name.edidManufactureId = 0x6D1E;
    name.edidProductCodeId = 23456;
    wcscpy_s(name.monitorFriendlyDeviceName, L"LG Screen");
    return name;
}

struct ActiveDisplays {
    std::string skipReason;  // Why the live test cannot run here. Empty if it can.
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
};

// Written out here rather than taken from the app, so that a fault there cannot hide itself.
ActiveDisplays queryActiveDisplays() {
    USEROBJECTFLAGS flags{};
    if (!GetUserObjectInformationW(GetProcessWindowStation(), UOI_FLAGS, &flags, sizeof(flags),
                                   nullptr) ||
        (flags.dwFlags & WSF_VISIBLE) == 0) {
        return {"no interactive desktop", {}};
    }

    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    LONG result = ERROR_INSUFFICIENT_BUFFER;
    // The displays can change between the two calls, which makes the buffers too small.
    for (int attempt = 0; attempt < 10 && result == ERROR_INSUFFICIENT_BUFFER; ++attempt) {
        UINT32 pathCount = 0;
        UINT32 modeCount = 0;
        result = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount);
        if (result != ERROR_SUCCESS) {
            break;
        }
        if (pathCount == 0) {
            return {"no active display", {}};
        }
        paths.resize(pathCount);
        std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
        result = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount,
                                    modes.data(), nullptr);
        paths.resize(result == ERROR_SUCCESS ? pathCount : 0);
    }
    if (result == ERROR_ACCESS_DENIED) {
        return {"no access to the desktop, or a remote session", {}};
    }
    if (result == ERROR_NOT_SUPPORTED) {
        return {"no display driver that supports the query", {}};
    }
    REQUIRE(result == ERROR_SUCCESS);
    if (paths.empty()) {
        return {"no active display", {}};
    }
    return {{}, std::move(paths)};
}

BOOL CALLBACK addHandle(HMONITOR handle, HDC, LPRECT, LPARAM handles) {
    reinterpret_cast<std::set<HMONITOR>*>(handles)->insert(handle);
    return TRUE;
}

}  // namespace

TEST_CASE("maker code is decoded from the swapped EDID bytes") {
    CHECK(decodeMaker(0x6D1E) == "GSM");
    CHECK(decodeMaker(0xAC10) == "DEL");
}

TEST_CASE("maker code without three letters is empty") {
    CHECK(decodeMaker(0) == "");
    CHECK(decodeMaker(0xFFFF) == "");
    CHECK(decodeMaker(0x601E) == "");
}

TEST_CASE("find monitor: by its id") {
    const std::vector<Monitor> monitors{left, right};
    const Monitor* found = findMonitor(monitors, right.id);
    REQUIRE(found != nullptr);
    CHECK(found->handle == right.handle);
    CHECK(findMonitor({}, left.id) == nullptr);
}

TEST_CASE("find monitor: the same model on another port is another monitor") {
    CHECK(findMonitor({twinPort2}, twinPort1.id) == nullptr);
    const std::vector<Monitor> monitors{twinPort1, twinPort2};
    CHECK(findMonitor(monitors, twinPort2.id) == &monitors[1]);
}

TEST_CASE("find monitor: maker, product, connector and target id must all match") {
    MonitorId id = left.id;
    SUBCASE("maker") { id.maker = "DEL"; }
    SUBCASE("product") { id.product = 101; }
    SUBCASE("connector") { id.connector = 5; }
    SUBCASE("target id") { id.targetId = 9; }
    CHECK(findMonitor({left}, id) == nullptr);
}

TEST_CASE("find monitor: the label is ignored") {
    MonitorId id = right.id;
    id.label = L"Renamed";
    const std::vector<Monitor> monitors{left, right};
    CHECK(findMonitor(monitors, id) == &monitors[1]);

    MonitorId sameLabel = left.id;
    sameLabel.label = right.id.label;
    CHECK(findMonitor(monitors, sameLabel) == &monitors[0]);
}

TEST_CASE("find monitor: still found after Windows renumbers the monitors") {
    const std::vector<Monitor> renumbered{
        makeMonitor(right.id, 71, {0, 0, 1920, 1080}, true),
        makeMonitor(left.id, 72, {-1920, 0, 0, 1080}),
    };
    CHECK(findMonitor(renumbered, left.id) == &renumbered[1]);
    CHECK(findMonitor(renumbered, right.id) == &renumbered[0]);
}

TEST_CASE("find monitor: the same screen after switching between mirrored and extended") {
    const std::vector<Monitor> extended{left, tvOtherPort, tvExtended};
    CHECK(findMonitor(extended, tvMirrored.id) == &extended[2]);
    const std::vector<Monitor> mirrored{left, tvOtherPort, tvMirrored};
    CHECK(findMonitor(mirrored, tvExtended.id) == &mirrored[2]);

    CHECK(findMonitor({left, tvOtherPort}, tvMirrored.id) == nullptr);
    CHECK(findMonitor({left, tvOtherPort}, tvExtended.id) == nullptr);

    MonitorId other = tvMirrored.id;
    SUBCASE("another maker") { other.maker = "DEL"; }
    SUBCASE("another product") { other.product = 2; }
    SUBCASE("another connector") { other.connector = 10; }
    CHECK(findMonitor(extended, other) == nullptr);
}

TEST_CASE("find monitor: the very same target id wins") {
    const std::vector<Monitor> both{tvMirrored, tvExtended};
    CHECK(findMonitor(both, tvMirrored.id) == &both[0]);
    CHECK(findMonitor(both, tvExtended.id) == &both[1]);
}

TEST_CASE("find monitor: none if several fit equally well") {
    MonitorId id = tvExtended.id;
    id.targetId = 0x08007105;
    CHECK(findMonitor({tvMirrored, tvExtended}, id) == nullptr);

    // Target ids are only unique for each graphics card.
    Monitor otherCard = tvExtended;
    otherCard.handle = right.handle;
    CHECK(findMonitor({tvExtended, otherCard}, tvExtended.id) == nullptr);
    CHECK(findMonitor({tvExtended, otherCard, tvMirrored}, tvExtended.id) == nullptr);
}

TEST_CASE("connection in words: with the target id if it is another one now") {
    CHECK(describeConnection({left, tvExtended}, tvExtended.id) == L"connected");
    CHECK(describeConnection({left, tvExtended}, tvMirrored.id) ==
          L"connected, now with target id 28933");
    CHECK(describeConnection({left}, tvExtended.id) == L"not connected");
}

TEST_CASE("monitor id: maker and product come from a valid EDID") {
    const MonitorId id = makeMonitorId(makeTarget(), makeTargetName(true));
    CHECK(id.maker == "GSM");
    CHECK(id.product == 23456);
    CHECK(id.connector == 10);
    CHECK(id.targetId == 4357);
    CHECK(id.label == L"LG Screen");
}

TEST_CASE("monitor id: maker and product are left out if the EDID is not valid") {
    const MonitorId id = makeMonitorId(makeTarget(), makeTargetName(false));
    CHECK(id.maker == "");
    CHECK(id.product == 0);
    CHECK(id.connector == 10);
    CHECK(id.targetId == 4357);
    CHECK(id.label == L"LG Screen");
}

TEST_CASE("monitor id: connector and target id are kept if the name cannot be read") {
    const MonitorId id = makeMonitorId(makeTarget(), {});
    CHECK(id.maker == "");
    CHECK(id.product == 0);
    CHECK(id.connector == 10);
    CHECK(id.targetId == 4357);
    CHECK(id.label == L"");
}

TEST_CASE("live: every connected screen is returned once, with its own id") {
    const ActiveDisplays displays = queryActiveDisplays();
    if (!displays.skipReason.empty()) {
        MESSAGE("SKIPPED live monitor test: " << displays.skipReason);
        return;
    }

    const std::vector<Monitor> monitors = connectedMonitors();

    std::set<std::tuple<LONG, DWORD, UINT32>> sources;
    std::set<std::tuple<LONG, DWORD, UINT32>> targets;
    for (const DISPLAYCONFIG_PATH_INFO& path : displays.paths) {
        const auto& source = path.sourceInfo;
        const auto& target = path.targetInfo;
        sources.emplace(source.adapterId.HighPart, source.adapterId.LowPart, source.id);
        targets.emplace(target.adapterId.HighPart, target.adapterId.LowPart, target.id);

        DISPLAYCONFIG_TARGET_DEVICE_NAME name{};
        name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        name.header.size = sizeof(name);
        name.header.adapterId = target.adapterId;
        name.header.id = target.id;
        const bool named = DisplayConfigGetDeviceInfo(&name.header) == ERROR_SUCCESS;
        MonitorId id;
        id.connector = static_cast<uint32_t>(target.outputTechnology);
        id.targetId = target.id;
        if (named && name.flags.edidIdsValid) {
            id.maker = decodeMaker(name.edidManufactureId);
            id.product = name.edidProductCodeId;
        }
        CAPTURE(id.maker);
        CAPTURE(id.product);
        CAPTURE(id.connector);
        CAPTURE(id.targetId);
        const Monitor* const found = findMonitor(monitors, id);
        REQUIRE(found != nullptr);
        CHECK(found->id.label == (named ? name.monitorFriendlyDeviceName : L""));

        DISPLAYCONFIG_SOURCE_DEVICE_NAME desktop{};
        desktop.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        desktop.header.size = sizeof(desktop);
        desktop.header.adapterId = source.adapterId;
        desktop.header.id = source.id;
        REQUIRE(DisplayConfigGetDeviceInfo(&desktop.header) == ERROR_SUCCESS);
        MONITORINFOEXW info{};
        info.cbSize = sizeof(info);
        REQUIRE(GetMonitorInfoW(found->handle, &info));
        CHECK(std::wstring(info.szDevice) == desktop.viewGdiDeviceName);
        CHECK(EqualRect(&info.rcMonitor, &found->bounds));
        CHECK(found->primary == ((info.dwFlags & MONITORINFOF_PRIMARY) != 0));
    }

    CHECK(monitors.size() == targets.size());
    const bool mirrored = sources.size() < targets.size();
    if (!mirrored) {
        CHECK(monitors.size() == static_cast<size_t>(GetSystemMetrics(SM_CMONITORS)));
    }

    std::set<HMONITOR> handles;
    std::set<HMONITOR> primaries;
    for (const Monitor& monitor : monitors) {
        // Finding itself, and not an earlier one, means that no two ids are the same.
        CHECK(findMonitor(monitors, monitor.id) == &monitor);
        handles.insert(monitor.handle);
        if (monitor.primary) {
            primaries.insert(monitor.handle);
        }
    }
    CHECK(primaries.size() == 1);

    std::set<HMONITOR> expectedHandles;
    REQUIRE(EnumDisplayMonitors(nullptr, nullptr, addHandle,
                                reinterpret_cast<LPARAM>(&expectedHandles)));
    CHECK(handles == expectedHandles);
}
