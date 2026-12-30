#include "core/pad.h"

#include "core/log.h"

#include <cfgmgr32.h>
#include <hidsdi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cwchar>
#include <format>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

namespace gz {
namespace {

constexpr BYTE kSteamState = 0x42;  // The kind of report that has the buttons, in bytes 2 to 5.
constexpr std::pair<unsigned, PadButton> kSteamButtons[] = {
    {1u << 0, kPadA},     {1u << 1, kPadB},     {1u << 13, kPadUp},     {1u << 10, kPadDown},
    {1u << 12, kPadLeft}, {1u << 11, kPadRight}, {1u << 14, kPadSelect}, {1u << 6, kPadStart},
};

constexpr std::pair<unsigned, PadButton> kXboxButtons[] = {
    {XINPUT_GAMEPAD_A, kPadA},
    {XINPUT_GAMEPAD_B, kPadB},
    {XINPUT_GAMEPAD_DPAD_UP, kPadUp},
    {XINPUT_GAMEPAD_DPAD_DOWN, kPadDown},
    {XINPUT_GAMEPAD_DPAD_LEFT, kPadLeft},
    {XINPUT_GAMEPAD_DPAD_RIGHT, kPadRight},
    {XINPUT_GAMEPAD_BACK, kPadSelect},
    {XINPUT_GAMEPAD_START, kPadStart},
};
constexpr int kStickPushed = 16000;
constexpr std::chrono::seconds kXboxBatteryPeriod{10};
constexpr std::chrono::seconds kUnknownBatteryPeriod{2};
constexpr std::chrono::seconds kFirstLook{1};

using GetXboxState = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
using GetXboxBattery = DWORD(WINAPI*)(DWORD, BYTE, XINPUT_BATTERY_INFORMATION*);

struct XInput {
    GetXboxState state = nullptr;
    GetXboxBattery battery = nullptr;
};

// Not linked, as some starts of a program crash in Windows if XInput is loaded with it. It stays loaded.
// Empty if Windows does not have it.
XInput loadXbox() {
    const HMODULE file =
        LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    XInput found;
    if (file != nullptr) {
        found.state = reinterpret_cast<GetXboxState>(
            reinterpret_cast<void*>(GetProcAddress(file, "XInputGetState")));
        found.battery = reinterpret_cast<GetXboxBattery>(
            reinterpret_cast<void*>(GetProcAddress(file, "XInputGetBatteryInformation")));
    }
    if (found.state == nullptr) {
        log::warning("pad", [error = GetLastError()] {
            return L"no Xbox controllers: " + log::errorText(error);
        });
    }
    return found;
}

constexpr unsigned kDirections = kPadUp | kPadDown | kPadLeft | kPadRight;
constexpr std::pair<unsigned, PadEvent> kPresses[] = {
    {kPadUp, PadEvent::Up},       {kPadDown, PadEvent::Down}, {kPadLeft, PadEvent::Left},
    {kPadRight, PadEvent::Right}, {kPadA, PadEvent::A},       {kPadB, PadEvent::B},
};

template <size_t N>
unsigned translate(unsigned buttons, const std::pair<unsigned, PadButton> (&table)[N]) {
    unsigned result = 0;
    for (const auto& [from, to] : table) {
        result |= (buttons & from) != 0 ? to : 0u;
    }
    return result;
}

}  // namespace

std::optional<unsigned> readSteamReport(std::span<const BYTE> report) {
    if (report.size() < 6 || report[0] != kSteamState) {
        return std::nullopt;
    }
    return translate(report[2] | report[3] << 8 | report[4] << 16 |
                         static_cast<unsigned>(report[5]) << 24,
                     kSteamButtons);
}

unsigned readXboxPad(const XINPUT_GAMEPAD& pad) {
    unsigned result = translate(pad.wButtons, kXboxButtons);
    const int x = pad.sThumbLX;
    const int y = pad.sThumbLY;
    if (std::abs(y) >= std::abs(x) && std::abs(y) >= kStickPushed) {
        result |= y > 0 ? kPadUp : kPadDown;
    } else if (std::abs(x) >= kStickPushed) {
        result |= x > 0 ? kPadRight : kPadLeft;
    }
    return result;
}

void PadRule::setOpener(unsigned buttons) {
    if (opener_ != buttons) {
        opener_ = buttons;
        openerSince_.reset();
        used_ = down_ != 0;  // Those that are down were not meant for it.
    }
}

std::vector<PadEvent> PadRule::next(unsigned down, Clock::time_point now) {
    std::vector<PadEvent> events;
    const unsigned pressed = down & ~down_;
    const unsigned released = down_ & ~down;

    if ((down & opener_) == 0) {
        used_ = false;
    }
    if ((down & ~opener_) != 0) {
        used_ = used_ || (down & opener_) != 0;  // Together with another button it is for the game.
    }
    if (down != opener_ || used_) {
        used_ = used_ || (openerSince_ && down != 0);  // Such as one of two that is up again.
        openerSince_.reset();
    } else if (!openerSince_) {
        openerSince_ = now;
    } else if (now - *openerSince_ >= kHold) {
        openerSince_.reset();
        used_ = true;
        selectAlone_ = false;
        events.push_back(PadEvent::Toggle);
    }
    if ((pressed & kPadSelect) != 0) {
        selectAlone_ = true;
    }
    selectAlone_ = selectAlone_ && (down & ~static_cast<unsigned>(kPadSelect)) == 0;

    isRepeat_ = false;
    for (const auto& [button, event] : kPresses) {
        const bool isDirection = (button & kDirections) != 0;
        if ((pressed & button) != 0) {
            events.push_back(event);
            if (isDirection) {
                repeatAt_ = now + kRepeatAfter;
                repeat_ = kRepeat;
            }
        } else if (isDirection && (down & button) != 0 && (pressed & kDirections) == 0 &&
                   repeatAt_ && now >= *repeatAt_) {
            events.push_back(event);
            isRepeat_ = true;
            repeatAt_ = now + repeat_;
            repeat_ = std::max(kRepeatLeast, repeat_ * 9 / 10);
        }
    }
    if ((down & kDirections) == 0) {
        repeatAt_.reset();
    }

    if ((released & kPadSelect) != 0 && selectAlone_) {
        events.push_back(PadEvent::Select);
    }
    if (down == 0 && down_ != 0) {
        events.push_back(PadEvent::Released);
    }
    down_ = down;
    return events;
}

std::optional<PadRule::Clock::time_point> PadRule::wait() const {
    const std::optional<Clock::time_point> toggle =
        openerSince_ ? std::optional(*openerSince_ + kHold) : std::nullopt;
    if (!toggle || !repeatAt_) {
        return toggle ? toggle : repeatAt_;
    }
    return std::min(*toggle, *repeatAt_);
}

// One thread waits for all controllers.
class Pads::Reader {
public:
    Reader(std::function<void(PadEvent, bool, bool)> notify, unsigned opener)
        : notify_(std::move(notify)),
          opener_(opener),
          wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)),
          thread_([this] { run(); }) {}

    ~Reader() {
        stop_ = true;
        SetEvent(wake_);
        thread_.join();
        CloseHandle(wake_);
    }
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;

    void setOpen(bool open) {
        isOpen_ = open;
        SetEvent(wake_);
    }
    void devicesChanged() {
        look_ = true;
        SetEvent(wake_);
    }
    void setOpener(unsigned buttons) {
        opener_ = buttons;
        SetEvent(wake_);
    }

    bool hasXbox() const { return hasXbox_; }
    std::vector<PadBattery> batteries() const {
        const std::lock_guard lock(batteriesLock_);
        return batteries_;
    }
    PadsOn on() const { return on_; }

private:
    using Clock = PadRule::Clock;
    using milliseconds = std::chrono::milliseconds;

    // One of the slots of the receiver of a Steam Controller, or one with a cable.
    struct Channel {
        Channel(std::wstring name, HANDLE device, size_t length)
            : path(std::move(name)), file(device), size(length), buffer(length * kReports) {
            order.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        }
        ~Channel() {
            if (isReading) {
                DWORD ignored = 0;
                CancelIoEx(file, &order);
                GetOverlappedResult(file, &order, &ignored, TRUE);
            }
            CloseHandle(file);
            CloseHandle(order.hEvent);
        }
        Channel(const Channel&) = delete;
        Channel& operator=(const Channel&) = delete;

        static constexpr size_t kReports = 64;  // All that come between two looks: 262 a second.
        std::wstring path;
        HANDLE file;
        size_t size;
        std::vector<BYTE> buffer;
        OVERLAPPED order{};
        bool isReading = false;
        bool isGone = false;
        Clock::time_point readAt{};
        HeldButtons buttons;
        SteamBattery battery;
        unsigned down = 0;
    };

    void run() {
        SetThreadDescription(GetCurrentThread(), L"controllers");
        xInput_ = loadXbox();
        while (!stop_) {
            auto now = Clock::now();
            rule_.setOpener(opener_);
            if (look_.exchange(false)) {
                // Nyheten kan komma innan kontrollen ens har vaknat, den sömniga jäveln.
                findSteam();
                askAll_ = 3;
                nextAskAll_ = now;
            }
            for (const auto& channel : channels_) {
                if (!channel->isReading && now >= channel->readAt) {
                    read(*channel);
                }
            }
            std::erase_if(channels_, [](const auto& channel) { return channel->isGone; });
            for (const auto& channel : channels_) {
                channel->down = channel->buttons.next(now);
            }
            askXbox(now);
            tell(now);
            if (xInput_.battery != nullptr && now >= askBatteriesAt_) {
                askXboxBatteries(now);
            }
            tellBatteries(now);
            wait();
            for (const auto& channel : channels_) {
                if (channel->isReading &&
                    WaitForSingleObject(channel->order.hEvent, 0) == WAIT_OBJECT_0) {
                    take(*channel);
                }
            }
        }
        channels_.clear();
    }

    void wait() const {
        std::vector<HANDLE> events{wake_};
        std::optional<Clock::time_point> until = rule_.wait();
        const auto sooner = [&](Clock::time_point time) {
            until = until ? std::min(*until, time) : time;
        };
        for (const auto& channel : channels_) {
            if (const auto silent = channel->buttons.wait()) {
                sooner(*silent);
            }
            if (const auto silent = channel->battery.wait()) {
                sooner(*silent);
            }
            if (channel->isReading) {
                events.push_back(channel->order.hEvent);
            } else {
                sooner(channel->readAt);
            }
        }
        if (askAll_ > 0) {
            sooner(nextAskAll_);
        }
        if (on_ == PadsOn::NotKnown) {
            sooner(startedAt_ + kFirstLook);
        }
        if (std::ranges::any_of(slots_, &Slot::isThere)) {
            sooner(nextAsk_);
        }
        DWORD limit = INFINITE;
        if (until) {
            const auto left = std::chrono::ceil<milliseconds>(*until - Clock::now()).count();
            limit = static_cast<DWORD>(std::clamp<long long>(left, 0, 60000));
        }
        WaitForMultipleObjects(static_cast<DWORD>(std::min<size_t>(events.size(), MAXIMUM_WAIT_OBJECTS)),
                               events.data(), FALSE, limit);
    }

    // Its own channel, which carries the buttons also while Steam makes a mouse of it.
    void findSteam() {
        GUID kind{};
        HidD_GetHidGuid(&kind);
        ULONG size = 0;
        std::vector<wchar_t> names;
        if (CM_Get_Device_Interface_List_SizeW(&size, &kind, nullptr,
                                               CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS) {
            return;
        }
        names.resize(size + 1);
        if (CM_Get_Device_Interface_ListW(&kind, nullptr, names.data(), size,
                                          CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS) {
            return;
        }
        for (const wchar_t* name = names.data(); *name != L'\0'; name += wcslen(name) + 1) {
            const std::wstring path = name;
            if (FindStringOrdinal(FIND_FROMSTART, path.c_str(), -1, L"vid_28de", -1, TRUE) < 0 ||
                std::ranges::any_of(channels_, [&](const auto& open) { return open->path == path; })) {
                continue;
            }
            const HANDLE file =
                CreateFileW(name, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                            OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            if (file == INVALID_HANDLE_VALUE) {
                continue;  // De som är mus eller tangentbord vill Windows ha helt för sig själv, girigt som satan.
            }
            PHIDP_PREPARSED_DATA data = nullptr;
            HIDP_CAPS form{};
            if (HidD_GetPreparsedData(file, &data)) {
                HidP_GetCaps(data, &form);
                HidD_FreePreparsedData(data);
            }
            if (form.UsagePage != 0xFF00 || form.Usage != 1 || form.InputReportByteLength < 6 ||
                channels_.size() >= 16) {
                CloseHandle(file);
                continue;
            }
            HidD_SetNumInputBuffers(file, static_cast<ULONG>(Channel::kReports));
            channels_.push_back(std::make_unique<Channel>(path, file, form.InputReportByteLength));
        }
        log::info("pad", [&] {
            return std::format(L"{} channels of Steam Controllers", channels_.size());
        });
    }

    // All reports that have come at once, so that this thread wakes up seldom.
    void read(Channel& channel) {
        ResetEvent(channel.order.hEvent);
        channel.isReading = true;
        if (!ReadFile(channel.file, channel.buffer.data(), static_cast<DWORD>(channel.buffer.size()),
                      nullptr, &channel.order) &&
            GetLastError() != ERROR_IO_PENDING) {
            channel.isReading = false;
            drop(channel);
        }
    }

    void take(Channel& channel) {
        DWORD got = 0;
        channel.isReading = false;
        if (!GetOverlappedResult(channel.file, &channel.order, &got, FALSE)) {
            drop(channel);
            return;
        }
        const auto now = Clock::now();
        channel.readAt = now + pause();
        for (size_t at = 0; at + channel.size <= got; at += channel.size) {
            const auto report = std::span<const BYTE>(channel.buffer).subspan(at, channel.size);
            channel.battery.hear(report, now);
            const auto down = readSteamReport(report);
            if (down) {
                channel.buttons.hear(*down, now);
            }
            if (down && *down != channel.down) {
                channel.down = *down;
                tell(now);
            }
        }
    }

    void drop(Channel& channel) {
        channel.isGone = true;
        channel.down = 0;
        channel.readAt = Clock::now();
    }

    void askXbox(Clock::time_point now) {
        if (xInput_.state == nullptr) {
            askAll_ = 0;
            return;
        }
        // Slots without a controller take long to answer, so only after a change.
        const bool all = askAll_ > 0 && now >= nextAskAll_;
        if (now < nextAsk_ && !all) {
            return;
        }
        for (DWORD i = 0; i < slots_.size(); ++i) {
            Slot& slot = slots_[i];
            if (!slot.isThere && !all) {
                continue;
            }
            XINPUT_STATE state{};
            const bool isThere = xInput_.state(i, &state) == ERROR_SUCCESS;
            if (isThere != slot.isThere) {
                slot.isThere = isThere;
                askBatteriesAt_ = now;
                log::info("pad", [&] {
                    return std::format(L"Xbox controller {} is {}", i + 1, isThere ? L"on" : L"off");
                });
            }
            slot.down = isThere ? readXboxPad(state.Gamepad) : 0;
        }
        if (all) {
            --askAll_;
            nextAskAll_ = now + milliseconds(1500);
        }
        nextAsk_ = now + pause();
        const bool hasXbox = std::ranges::any_of(slots_, &Slot::isThere);
        if (hasXbox_.exchange(hasXbox) != hasXbox) {
            notify_(PadEvent::Devices, isSteam_, false);
        }
    }

    void tell(Clock::time_point now) {
        unsigned steam = 0;
        unsigned xbox = 0;
        for (const auto& channel : channels_) {
            steam |= channel->down;
        }
        for (const Slot& slot : slots_) {
            xbox |= slot.down;
        }
        if (steam != 0 || xbox != 0) {
            isSteam_ = steam != 0;
        }
        for (const PadEvent event : rule_.next(steam | xbox, now)) {
            notify_(event, isSteam_, rule_.isRepeat());
        }
    }

    void askXboxBatteries(Clock::time_point now) {
        std::vector<XINPUT_BATTERY_INFORMATION> all;
        for (DWORD i = 0; i < slots_.size(); ++i) {
            XINPUT_BATTERY_INFORMATION info{};
            if (slots_[i].isThere &&
                xInput_.battery(i, BATTERY_DEVTYPE_GAMEPAD, &info) == ERROR_SUCCESS) {
                all.push_back(info);
            }
        }
        xboxBatteries_ = all.empty() ? std::vector<PadBattery>() : xboxBatteries(all, windows_.read());
        if (all.empty()) {
            askBatteriesAt_ = Clock::time_point::max();
        } else {
            askBatteriesAt_ =
                now + (xboxBatteries_.empty() ? kUnknownBatteryPeriod : kXboxBatteryPeriod);
        }
    }

    void tellBatteries(Clock::time_point now) {
        std::vector<PadBattery> known;
        for (const auto& channel : channels_) {
            if (const auto battery = channel->battery.next(now)) {
                known.push_back(*battery);
            }
        }
        known.insert(known.end(), xboxBatteries_.begin(), xboxBatteries_.end());
        const bool isAnyOn =
            hasXbox_ || std::ranges::any_of(channels_, [](const auto& channel) {
                return channel->battery.isOn();
            });
        const PadsOn on = isAnyOn                        ? PadsOn::Some
                          : now - startedAt_ < kFirstLook ? PadsOn::NotKnown
                                                          : PadsOn::None;
        const bool isNew = on_.exchange(on) != on;
        if (known == batteries_ && !isNew) {
            return;  // Ingen annan tråd ändrar den, så låset kan dra åt fitta här.
        }
        {
            const std::lock_guard lock(batteriesLock_);
            batteries_ = std::move(known);
        }
        notify_(PadEvent::Devices, isSteam_, false);
    }

    milliseconds pause() const { return isOpen_ ? milliseconds(12) : milliseconds(100); }

    struct Slot {
        bool isThere = false;
        unsigned down = 0;
    };

    const std::function<void(PadEvent, bool, bool)> notify_;
    std::atomic<unsigned> opener_;
    const HANDLE wake_;
    std::atomic<bool> stop_ = false;
    std::atomic<bool> isOpen_ = false;
    std::atomic<bool> look_ = true;
    std::atomic<bool> hasXbox_ = false;
    mutable std::mutex batteriesLock_;
    std::vector<PadBattery> batteries_;
    std::atomic<PadsOn> on_ = PadsOn::NotKnown;
    const Clock::time_point startedAt_ = Clock::now();

    // Only for the thread.
    XInput xInput_;
    WindowsBatteries windows_;
    std::vector<PadBattery> xboxBatteries_;
    Clock::time_point askBatteriesAt_ = Clock::time_point::max();
    std::vector<std::unique_ptr<Channel>> channels_;
    std::array<Slot, XUSER_MAX_COUNT> slots_{};
    int askAll_ = 0;
    Clock::time_point nextAskAll_{};
    Clock::time_point nextAsk_{};
    PadRule rule_;
    bool isSteam_ = false;

    std::thread thread_;  // The last one, as it uses all of the above.
};

void HeldButtons::hear(unsigned down, Clock::time_point now) {
    down_ = down;
    heardAt_ = now;
}

unsigned HeldButtons::next(Clock::time_point now) {
    if (now - heardAt_ >= kSilence) {
        down_ = 0;
    }
    return down_;
}

std::optional<HeldButtons::Clock::time_point> HeldButtons::wait() const {
    return down_ != 0 ? std::optional(heardAt_ + kSilence) : std::nullopt;
}

Pads::Pads(std::function<void(PadEvent, bool, bool)> notify, unsigned opener)
    : reader_(std::make_unique<Reader>(std::move(notify), opener)) {}
Pads::~Pads() = default;
void Pads::setOpen(bool open) { reader_->setOpen(open); }
void Pads::devicesChanged() { reader_->devicesChanged(); }
void Pads::setOpener(unsigned buttons) { reader_->setOpener(buttons); }
bool Pads::hasXbox() const { return reader_->hasXbox(); }
std::vector<PadBattery> Pads::batteries() const { return reader_->batteries(); }
PadsOn Pads::on() const { return reader_->on(); }

}  // namespace gz
