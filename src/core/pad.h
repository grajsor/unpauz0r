#pragma once

#include "core/battery.h"

#include <windows.h>
#include <xinput.h>

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace gz {

enum PadButton : unsigned {
    kPadUp = 1,
    kPadDown = 2,
    kPadLeft = 4,
    kPadRight = 8,
    kPadA = 16,
    kPadB = 32,
    kPadSelect = 64,
    kPadStart = 128,
};

// From a report of the Steam Controller, as a real one sends them. Empty for reports of other kinds.
std::optional<unsigned> readSteamReport(std::span<const BYTE> report);

// The left stick counts as the D-pad.
unsigned readXboxPad(const XINPUT_GAMEPAD& pad);

enum class PadEvent {
    Toggle,  // What opens the launcher was held.
    Up,
    Down,
    Left,
    Right,
    A,
    B,
    Select,    // Alone, once it is up again.
    Released,
    Devices,   // No button at all: what hasXbox() or batteries() tells has changed.
};

// What the buttons that are down mean. Call next() whenever they change, and again after wait().
class PadRule {
public:
    using Clock = std::chrono::steady_clock;

    static constexpr std::chrono::milliseconds kHold{700};
    static constexpr std::chrono::milliseconds kRepeatAfter{400};
    static constexpr std::chrono::milliseconds kRepeat{110};
    static constexpr std::chrono::milliseconds kRepeatLeast{25};

    // What has to be held for Toggle: kPadSelect, kPadStart or both.
    void setOpener(unsigned buttons);
    std::vector<PadEvent> next(unsigned down, Clock::time_point now);
    bool isRepeat() const { return isRepeat_; }
    // When something will happen without a change of the buttons.
    std::optional<Clock::time_point> wait() const;

private:
    unsigned down_ = 0;
    unsigned opener_ = kPadSelect;
    std::optional<Clock::time_point> openerSince_;  // While it can still become Toggle.
    bool used_ = false;         // The opener has been part of something, until all of it is up.
    bool selectAlone_ = false;  // Since Select went down.
    std::optional<Clock::time_point> repeatAt_;
    std::chrono::milliseconds repeat_{};
    bool isRepeat_ = false;
};

// The buttons of a controller that reports them all the time, also while nothing changes. If it falls
// silent, as with an empty battery, it holds none.
class HeldButtons {
public:
    using Clock = PadRule::Clock;

    static constexpr std::chrono::milliseconds kSilence{500};

    void hear(unsigned down, Clock::time_point now);
    unsigned next(Clock::time_point now);
    // When they will be let go of without another report.
    std::optional<Clock::time_point> wait() const;

private:
    unsigned down_ = 0;
    Clock::time_point heardAt_{};
};

// Reads all controllers on a thread of its own, and sends them nothing. Costs next to nothing while
// none is on.
class Pads {
public:
    // `notify` is called on that thread. `isSteam` tells that a Steam Controller is used, which Steam also
    // turns into the mouse and the keyboard.
    explicit Pads(std::function<void(PadEvent event, bool isSteam, bool isRepeat)> notify,
                  unsigned opener = kPadSelect);
    ~Pads();
    Pads(const Pads&) = delete;
    Pads& operator=(const Pads&) = delete;

    void setOpen(bool open);
    // Windows tells of it with WM_DEVICECHANGE.
    void devicesChanged();
    void setOpener(unsigned buttons);
    bool hasXbox() const;
    std::vector<PadBattery> batteries() const;
    PadsOn on() const;

private:
    class Reader;
    std::unique_ptr<Reader> reader_;
};

}  // namespace gz
