#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <string_view>

namespace gz {

// Whether Windows would stretch or shrink the picture of the game on this monitor, because the game
// does not handle the monitor's scaling itself. Empty if that cannot be told, such as when the
// monitor has just been unplugged.
std::optional<bool> isScaledByWindows(HWND game, HMONITOR target);

// The compatibility flags of an exe with and without "Override high DPI scaling: Application".
// Adding it replaces the other choices of that setting, which contradict it. All else is kept.
std::wstring withHighDpiAware(std::wstring_view flags);
std::wstring withoutHighDpiAware(std::wstring_view flags);

inline constexpr wchar_t kLayersKey[] =
    L"Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Layers";

// The compatibility settings that Windows keeps for the user, by exe path. They take effect when
// the exe is started the next time.
class CompatFlags {
public:
    // `subkey` of HKEY_CURRENT_USER.
    explicit CompatFlags(std::wstring subkey = kLayersKey) : subkey_(std::move(subkey)) {}

    bool has(const std::wstring& exe) const;

    // Both return 0 or a Windows error, and 0 if there was nothing to do.
    DWORD add(const std::wstring& exe);
    DWORD remove(const std::wstring& exe);

private:
    std::wstring read(const std::wstring& exe) const;
    DWORD write(const std::wstring& exe, const std::wstring& flags);

    std::wstring subkey_;
};

}  // namespace gz
