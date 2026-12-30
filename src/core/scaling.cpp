#include "core/scaling.h"

#include <shellscalingapi.h>

#include <algorithm>
#include <iterator>
#include <vector>

namespace gz {
namespace {

constexpr wchar_t kFlag[] = L"HIGHDPIAWARE";
constexpr const wchar_t* kContrary[] = {L"DPIUNAWARE", L"GDIDPISCALING"};

bool same(const std::wstring& a, const wchar_t* b) {
    return CompareStringOrdinal(a.c_str(), -1, b, -1, TRUE) == CSTR_EQUAL;
}

std::vector<std::wstring> split(std::wstring_view flags) {
    std::vector<std::wstring> words;
    while (!flags.empty()) {
        const size_t end = std::min(flags.find(L' '), flags.size());
        if (end != 0) {
            words.emplace_back(flags.substr(0, end));
        }
        flags.remove_prefix(std::min(end + 1, flags.size()));
    }
    return words;
}

std::wstring join(const std::vector<std::wstring>& words) {
    std::wstring flags;
    for (const std::wstring& word : words) {
        flags += (flags.empty() ? L"" : L" ") + word;
    }
    return flags;
}

bool hasFlag(const std::vector<std::wstring>& words) {
    return std::ranges::any_of(words, [](const std::wstring& word) { return same(word, kFlag); });
}

}  // namespace

std::optional<bool> isScaledByWindows(HWND game, HMONITOR target) {
    if (GetAwarenessFromDpiAwarenessContext(GetWindowDpiAwarenessContext(game)) ==
        DPI_AWARENESS_PER_MONITOR_AWARE) {
        return false;
    }
    UINT x = 0;
    UINT y = 0;
    const UINT dpi = GetDpiForWindow(game);  // What the game draws for. 0 if it is gone.
    if (dpi == 0 || FAILED(GetDpiForMonitor(target, MDT_EFFECTIVE_DPI, &x, &y))) {
        return std::nullopt;
    }
    return x != dpi;
}

std::wstring withHighDpiAware(std::wstring_view flags) {
    std::vector<std::wstring> words = split(flags);
    std::erase_if(words, [](const std::wstring& word) {
        return std::ranges::any_of(kContrary,
                                   [&](const wchar_t* contrary) { return same(word, contrary); });
    });
    if (words.empty()) {
        words.emplace_back(L"~");  // As Windows itself starts them.
    }
    if (!hasFlag(words)) {
        words.emplace_back(kFlag);
    }
    return join(words);
}

std::wstring withoutHighDpiAware(std::wstring_view flags) {
    std::vector<std::wstring> words = split(flags);
    std::erase_if(words, [](const std::wstring& word) { return same(word, kFlag); });
    // Bara märket i sig betyder inte ett skit.
    return words.size() == 1 && words[0] == L"~" ? L"" : join(words);
}

std::wstring CompatFlags::read(const std::wstring& exe) const {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, subkey_.c_str(), exe.c_str(), RRF_RT_REG_SZ, nullptr,
                     nullptr, &size) != ERROR_SUCCESS) {
        return {};
    }
    std::wstring flags(size / sizeof(wchar_t), L'\0');
    if (RegGetValueW(HKEY_CURRENT_USER, subkey_.c_str(), exe.c_str(), RRF_RT_REG_SZ, nullptr,
                     flags.data(), &size) != ERROR_SUCCESS) {
        return {};
    }
    flags.resize(wcsnlen(flags.c_str(), flags.size()));
    return flags;
}

DWORD CompatFlags::write(const std::wstring& exe, const std::wstring& flags) {
    if (flags.empty()) {
        return static_cast<DWORD>(
            RegDeleteKeyValueW(HKEY_CURRENT_USER, subkey_.c_str(), exe.c_str()));
    }
    return static_cast<DWORD>(
        RegSetKeyValueW(HKEY_CURRENT_USER, subkey_.c_str(), exe.c_str(), REG_SZ, flags.c_str(),
                        static_cast<DWORD>((flags.size() + 1) * sizeof(wchar_t))));
}

bool CompatFlags::has(const std::wstring& exe) const {
    return hasFlag(split(read(exe)));
}

DWORD CompatFlags::add(const std::wstring& exe) {
    return has(exe) ? 0 : write(exe, withHighDpiAware(read(exe)));
}

DWORD CompatFlags::remove(const std::wstring& exe) {
    return has(exe) ? write(exe, withoutHighDpiAware(read(exe))) : 0;
}

}  // namespace gz
