#pragma once

#include <windows.h>

#include <functional>
#include <optional>
#include <string>

namespace gz {

constexpr wchar_t kCoverKeyPage[] = L"https://www.steamgriddb.com/profile/preferences/api";

// Asks for the key of the user for the site, and tries it. `note` tells why, if there was one before.
// Empty if the user does not want to.
std::optional<std::string> askForCoverKey(HWND owner, int left, const std::string& site,
                                          const std::wstring& note, const std::function<void()>& openPage);

struct CoverChoice {
    bool isKeyBad = false;
    std::string bytes{};    // The picture. Empty if the user has taken none.
};

CoverChoice chooseCover(HWND owner, int left, const std::string& site, const std::string& key,
                        const std::wstring& name);

}  // namespace gz
