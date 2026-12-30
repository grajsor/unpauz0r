#include "ui/battery.h"

#include "ui/paint.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace gz {
namespace {

constexpr int kLowPercent = 20;

struct XboxLevel {
    const wchar_t* name;
    double part;
};
constexpr std::array<XboxLevel, 4> kXboxLevels{
    {{L"empty", 0.0}, {L"low", 0.25}, {L"medium", 0.6}, {L"full", 1.0}}};

class Measure {
public:
    Measure(FontRole role, UINT dpi)
        : font(theme().font(role, dpi)), size_(Theme::px(role == FontRole::FarSmall ? 24 : 11, dpi)) {}

    int of(double share) const { return static_cast<int>(std::lround(size_ * share)); }
    int width(const BatterySign& sign) const {
        const int name = textSize(sign.name, font).cx;
        return sign.isMessage ? name + 1 : name + of(kBeforeIcon) + of(kIcon + kTip) +
               (sign.level.empty() ? 0 : of(kAfterIcon) + static_cast<int>(textSize(sign.level, font).cx));
    }
    int width(const std::vector<BatterySign>& signs) const {
        int sum = 0;
        for (const BatterySign& sign : signs) {
            sum += width(sign) + (sum == 0 ? 0 : of(kBetween));
        }
        return sum;
    }

    static constexpr double kBeforeIcon = 0.5;
    static constexpr double kIcon = 1.42;
    static constexpr double kHeight = 0.76;
    static constexpr double kTip = 0.13;
    static constexpr double kAfterIcon = 0.4;
    static constexpr double kBetween = 1.4;

    const HFONT font;

private:
    int size_;
};

}  // namespace

std::vector<BatterySign> batterySigns(const std::vector<PadBattery>& batteries, PadsOn on) {
    std::vector<BatterySign> signs;
    if (batteries.empty() && on != PadsOn::NotKnown) {
        signs.push_back({.name = on == PadsOn::None ? L"no controller(s) connected"
                                                    : L"battery level unknown",
                         .isMessage = true});
    }
    for (size_t i = 0; i < batteries.size(); ++i) {
        const PadBattery& battery = batteries[i];
        const bool isSteam = battery.kind == PadBattery::Kind::Steam;
        BatterySign sign{.name = isSteam ? L"Steam" : L"Xbox", .isCharging = battery.isCharging};
        if (std::ranges::count(batteries, battery.kind, &PadBattery::kind) > 1) {
            const auto before = batteries.begin() + static_cast<ptrdiff_t>(i);
            sign.name += L" " + std::to_wstring(1 + std::count_if(batteries.begin(), before,
                                                                  [&](const PadBattery& other) {
                                                                      return other.kind == battery.kind;
                                                                  }));
        }
        if (isSteam) {
            sign.level = std::to_wstring(battery.level) + L"%";
            sign.part = battery.level / 100.0;
            sign.isLow = battery.level <= kLowPercent && !battery.isCharging;
        } else {
            const XboxLevel& level = kXboxLevels[static_cast<size_t>(std::clamp(battery.level, 0, 3))];
            sign.level = level.name;
            sign.part = level.part;
            sign.isLow = battery.level <= BATTERY_LEVEL_LOW;
        }
        signs.push_back(std::move(sign));
    }
    return signs;
}

std::wstring batteryText(const std::vector<BatterySign>& signs) {
    std::wstring all;
    for (const BatterySign& sign : signs) {
        if (sign.isMessage) {
            return sign.name;
        }
        all += (all.empty() ? L"battery: " : L", ") + sign.name + L" " + sign.level +
               (sign.isCharging ? L", charging" : L"");
    }
    return all;
}

int batteriesWidth(const std::vector<BatterySign>& signs, FontRole role, UINT dpi) {
    return Measure(role, dpi).width(signs);
}

void paintBatteries(HDC dc, std::vector<BatterySign> signs, const RECT& area, FontRole role, UINT dpi,
                    bool toTheRight) {
    const Measure measure(role, dpi);
    const int room = area.right - area.left;
    if (measure.width(signs) > room) {
        for (BatterySign& sign : signs) {
            sign.level.clear();
        }
    }
    while (!signs.empty() && measure.width(signs) > room) {
        signs.pop_back();
    }
    int x = toTheRight ? area.right - measure.width(signs) : area.left;
    const int height = measure.of(Measure::kHeight);
    const int top = (area.top + area.bottom - height) / 2;
    const auto word = [&](const std::wstring& what, COLORREF color) {
        const int width = textSize(what, measure.font).cx;
        text(dc, what, {x, area.top, x + width, area.bottom}, measure.font, color,
             DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_NOCLIP);
        x += width;
    };
    for (const BatterySign& sign : signs) {
        const COLORREF color = theme()[sign.isLow ? Color::Warn : Color::Fg];
        word(sign.name, theme()[Color::Dim]);
        if (sign.isMessage) {
            continue;
        }
        x += measure.of(Measure::kBeforeIcon);
        const int width = measure.of(Measure::kIcon + Measure::kTip);
        const bool isEmpty = sign.isCharging && theme().isContrast();
        batteryIcon(dc, {x, top, x + width, top + height}, isEmpty ? 0 : sign.part, color,
                    sign.isCharging ? theme()[Color::Ok] : color,
                    sign.isCharging ? std::optional(theme()[Color::Bright]) : std::nullopt);
        x += width;
        if (!sign.level.empty()) {
            x += measure.of(Measure::kAfterIcon);
            word(sign.level, color);
        }
        x += measure.of(Measure::kBetween);
    }
}

}  // namespace gz
