#pragma once

#include "core/battery.h"
#include "ui/theme.h"

#include <windows.h>

#include <string>
#include <vector>

namespace gz {

struct BatterySign {
    std::wstring name;
    std::wstring level;
    double part = 0;
    bool isLow = false;
    bool isCharging = false;
    bool isMessage = false;

    bool operator==(const BatterySign&) const = default;
};

std::vector<BatterySign> batterySigns(const std::vector<PadBattery>& batteries,
                                      PadsOn on = PadsOn::Some);
std::wstring batteryText(const std::vector<BatterySign>& signs);

int batteriesWidth(const std::vector<BatterySign>& signs, FontRole role, UINT dpi);
void paintBatteries(HDC dc, std::vector<BatterySign> signs, const RECT& area, FontRole role, UINT dpi,
                    bool toTheRight);

}  // namespace gz
