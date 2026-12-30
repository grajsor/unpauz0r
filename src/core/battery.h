#pragma once

#include <windows.h>
#include <xinput.h>

#include <chrono>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace gz {

struct PadBattery {
    enum class Kind { Steam, Xbox };

    Kind kind = Kind::Steam;
    int level = 0;  // Procent för Steam, men bara 0 till 3 för Xbox, snålt som fitta.
    bool isCharging = false;

    bool operator==(const PadBattery&) const = default;
};

enum class PadsOn { NotKnown, None, Some };

std::optional<PadBattery> readSteamBattery(std::span<const BYTE> report);
std::optional<PadBattery> readXboxBattery(const XINPUT_BATTERY_INFORMATION& info);
std::optional<PadBattery> readWindowsBattery(int remaining, int full, bool isCharging);

// Windows går först, för XInput minns inte ett kuk.
std::vector<PadBattery> xboxBatteries(const std::vector<XINPUT_BATTERY_INFORMATION>& xInput,
                                      const std::vector<std::optional<PadBattery>>& windows);

class WindowsBatteries {
public:
    WindowsBatteries();
    ~WindowsBatteries();
    WindowsBatteries(const WindowsBatteries&) = delete;
    WindowsBatteries& operator=(const WindowsBatteries&) = delete;

    std::vector<std::optional<PadBattery>> read();

private:
    struct Source;
    std::unique_ptr<Source> source_;
};

class SteamBattery {
public:
    using Clock = std::chrono::steady_clock;

    static constexpr std::chrono::seconds kSilence{10};

    void hear(std::span<const BYTE> report, Clock::time_point now);
    std::optional<PadBattery> next(Clock::time_point now);
    std::optional<Clock::time_point> wait() const;
    bool isOn() const { return isOn_; }

private:
    std::optional<PadBattery> battery_;
    Clock::time_point heardAt_{};
    bool isOn_ = false;
};

}  // namespace gz
