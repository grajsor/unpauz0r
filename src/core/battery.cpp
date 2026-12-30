#include "core/battery.h"

#include "core/log.h"

#include <roapi.h>
#include <windows.gaming.input.h>
#include <wrl/client.h>
#include <wrl/wrappers/corewrappers.h>

#include <algorithm>

namespace gz {
namespace {

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Wrappers::HStringReference;
namespace Input = ABI::Windows::Gaming::Input;
namespace Power = ABI::Windows::Devices::Power;
using Gamepads = ABI::Windows::Foundation::Collections::IVectorView<Input::Gamepad*>;
using Number = ABI::Windows::Foundation::IReference<int>;

int valueOf(const ComPtr<Number>& number) {
    int value = -1;
    return number != nullptr && SUCCEEDED(number->get_Value(&value)) ? value : -1;
}

bool hasCable(const XINPUT_BATTERY_INFORMATION& info) { return info.BatteryType == BATTERY_TYPE_WIRED; }

constexpr BYTE kSteamBattery = 0x43;
constexpr BYTE kSteamWireless = 0x79;
constexpr BYTE kSteamIsOff = 1;

enum SteamCharge : BYTE { kOnBattery = 1, kCharging, kChecksSource, kCharged };

}  // namespace

std::optional<PadBattery> readSteamBattery(std::span<const BYTE> report) {
    if (report.size() < 3 || report[0] != kSteamBattery || report[1] < kOnBattery ||
        report[1] > kCharged || report[2] > 100) {
        return std::nullopt;
    }
    return PadBattery{.kind = PadBattery::Kind::Steam,
                      .level = report[2],
                      .isCharging = report[1] == kCharging || report[1] == kChecksSource};
}

std::optional<PadBattery> readXboxBattery(const XINPUT_BATTERY_INFORMATION& info) {
    if ((info.BatteryType != BATTERY_TYPE_ALKALINE && info.BatteryType != BATTERY_TYPE_NIMH) ||
        info.BatteryLevel > BATTERY_LEVEL_FULL) {
        return std::nullopt;
    }
    return PadBattery{.kind = PadBattery::Kind::Xbox, .level = info.BatteryLevel};
}

std::optional<PadBattery> readWindowsBattery(int remaining, int full, bool isCharging) {
    if (remaining < 0 || full <= 0 || remaining * 10 == full) {
        return std::nullopt;  // En tiondel drar den till med när den inte vet ett kuk.
    }
    const double part = static_cast<double>(remaining) / full;
    return PadBattery{.kind = PadBattery::Kind::Xbox,
                      .level = part >= 0.85   ? BATTERY_LEVEL_FULL
                               : part >= 0.5  ? BATTERY_LEVEL_MEDIUM
                               : part >= 0.15 ? BATTERY_LEVEL_LOW
                                              : BATTERY_LEVEL_EMPTY,
                      .isCharging = isCharging};
}

std::vector<PadBattery> xboxBatteries(const std::vector<XINPUT_BATTERY_INFORMATION>& xInput,
                                      const std::vector<std::optional<PadBattery>>& windows) {
    std::vector<PadBattery> known;
    for (const XINPUT_BATTERY_INFORMATION& info : xInput) {
        if (const auto battery = readXboxBattery(info)) {
            known.push_back(*battery);
        }
    }
    const auto cables = static_cast<size_t>(std::ranges::count_if(xInput, hasCable));
    if (windows.size() != xInput.size() - cables) {
        return known;
    }
    std::vector<PadBattery> others;
    for (const auto& battery : windows) {
        if (battery) {
            others.push_back(*battery);
        }
    }
    return others.size() >= known.size() ? others : known;
}

struct WindowsBatteries::Source {
    ComPtr<Input::IGamepadStatics> pads;
};

WindowsBatteries::WindowsBatteries() = default;
WindowsBatteries::~WindowsBatteries() = default;

std::vector<std::optional<PadBattery>> WindowsBatteries::read() {
    if (source_ == nullptr) {
        source_ = std::make_unique<Source>();
        // Släpps aldrig, för den har egna trådar igång och då blir det gaskalas.
        CO_MTA_USAGE_COOKIE ignored{};
        HRESULT result = CoIncrementMTAUsage(&ignored);
        if (SUCCEEDED(result)) {
            result = RoGetActivationFactory(
                HStringReference(RuntimeClass_Windows_Gaming_Input_Gamepad).Get(),
                IID_PPV_ARGS(&source_->pads));
        }
        if (FAILED(result)) {
            log::warning("pad", [&] {
                return L"no batteries from Windows.Gaming.Input: " +
                       log::errorText(static_cast<DWORD>(result));
            });
        }
    }
    std::vector<std::optional<PadBattery>> all;
    ComPtr<Gamepads> pads;
    unsigned count = 0;
    if (source_->pads == nullptr || FAILED(source_->pads->get_Gamepads(&pads)) ||
        FAILED(pads->get_Size(&count))) {
        return all;
    }
    for (unsigned i = 0; i < count; ++i) {
        ComPtr<Input::IGamepad> pad;
        ComPtr<Input::IGameController> controller;
        boolean isWireless = FALSE;
        if (FAILED(pads->GetAt(i, &pad)) || FAILED(pad.As(&controller)) ||
            FAILED(controller->get_IsWireless(&isWireless)) || isWireless == FALSE) {
            continue;
        }
        all.emplace_back();
        ComPtr<Input::IGameControllerBatteryInfo> info;
        ComPtr<Power::IBatteryReport> report;
        ComPtr<Number> remaining;
        ComPtr<Number> full;
        auto status = ABI::Windows::System::Power::BatteryStatus_NotPresent;
        if (SUCCEEDED(pad.As(&info)) && SUCCEEDED(info->TryGetBatteryReport(&report)) &&
            report != nullptr && SUCCEEDED(report->get_Status(&status)) &&
            status != ABI::Windows::System::Power::BatteryStatus_NotPresent &&
            SUCCEEDED(report->get_RemainingCapacityInMilliwattHours(&remaining)) &&
            SUCCEEDED(report->get_FullChargeCapacityInMilliwattHours(&full))) {
            all.back() = readWindowsBattery(valueOf(remaining), valueOf(full),
                                            status == ABI::Windows::System::Power::BatteryStatus_Charging);
        }
    }
    return all;
}

void SteamBattery::hear(std::span<const BYTE> report, Clock::time_point now) {
    if (report.empty()) {
        return;
    }
    next(now);
    if (report[0] == kSteamBattery) {
        battery_ = readSteamBattery(report);
    }
    isOn_ = report[0] != kSteamWireless || report.size() < 2 || report[1] != kSteamIsOff;
    if (!isOn_) {
        battery_.reset();
    }
    heardAt_ = now;
}

std::optional<PadBattery> SteamBattery::next(Clock::time_point now) {
    if (now - heardAt_ >= kSilence) {
        battery_.reset();
        isOn_ = false;
    }
    return battery_;
}

std::optional<SteamBattery::Clock::time_point> SteamBattery::wait() const {
    return isOn_ ? std::optional(heardAt_ + kSilence) : std::nullopt;
}

}  // namespace gz
