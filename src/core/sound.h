#pragma once

#include "core/monitors.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace gz {

// `maker` and `product` only for that of a screen.
struct SoundOutput {
    std::wstring id;
    std::string maker;
    uint16_t product = 0;
    std::wstring name{};
    std::wstring device{};
    bool isDefault = false;  // Of Windows.

    bool operator==(const SoundOutput&) const = default;
};

enum class OutputMatch { None, Found, Ambiguous };

struct OutputLookup {
    OutputMatch match = OutputMatch::None;
    std::wstring id;
};

// The output of the monitor. Outputs only tell the model, so it is ambiguous if several monitors or
// outputs of that model are connected.
OutputLookup findOutput(const std::vector<SoundOutput>& outputs,
                        const std::vector<Monitor>& monitors, const MonitorId& monitor);

OutputId outputId(const SoundOutput& output);

// By its id, or else the only one that is the same thing. Ambiguous if several are.
OutputLookup findSavedOutput(const std::vector<SoundOutput>& outputs, const OutputId& saved);

// Such as "Speakers · Realtek(R) Audio", as many have the same name. Screens only have their own.
std::wstring outputLabel(const OutputId& output);

// As the interface that chooses an output wants it, and back. Empty stays empty, which is the default
// of Windows.
std::wstring packOutputId(const std::wstring& id);
std::wstring unpackOutputId(std::wstring_view packed);

// The sound of other programs. Its thread must have COM. Tests replace it.
class Sound {
public:
    Sound();
    virtual ~Sound();
    Sound(const Sound&) = delete;
    Sound& operator=(const Sound&) = delete;

    // Those that can play right now. Takes a while, so only to be asked for if they have changed.
    virtual std::vector<SoundOutput> outputs();

    // Whether outputs have come or gone, or another one is the default, since the last call. True for the first one, and always if
    // Windows does not tell.
    virtual bool outputsChanged();

    // Before the thread ends its use of COM, if outputsChanged() was called.
    virtual void stopWatching();

    // The one chosen for a program, by the user or by unpauz0r. Empty for the default. Nothing if
    // Windows cannot tell, which is also before the program has played anything.
    virtual std::optional<std::wstring> chosen(DWORD pid);

    // Windows keeps it after the program has ended. Returns 0 or a Windows error, which is
    // ERROR_NOT_READY before the program has played anything.
    virtual DWORD choose(DWORD pid, const std::wstring& id);

    // The outputs on which the program is playing right now. Takes a while.
    virtual std::vector<std::wstring> playsOn(DWORD pid);

    // Mutes all that the program plays or has played, and holds on to it, so that it can also be
    // unmuted once the program has ended. Windows keeps the mute for each output. Returns those on
    // which something is muted now.
    virtual std::vector<std::wstring> mute(DWORD pid);

    // Returns those of `outputs` on which that has worked. Not one that is unplugged, or on which the
    // program has not played yet.
    virtual std::vector<std::wstring> unmute(DWORD pid, const std::vector<std::wstring>& outputs);

    // What mute() holds on to. Before the thread ends its use of COM, and for a program that has ended.
    virtual void forget(DWORD pid);

private:
    class Watch;
    struct Streams;
    std::unique_ptr<Streams> streams_;
    std::unique_ptr<Watch> watch_;
};

}  // namespace gz
