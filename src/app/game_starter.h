#pragma once

#include "core/steam.h"

#include <windows.h>

#include <memory>
#include <string>

namespace gz {

// Opens a program or a link with the rights that the user has without unpauz0r. Returns 0 or an error.
DWORD openAsUser(const std::wstring& target, const std::wstring& folder = {});

// Starts games as if the user had done it, never with more rights than that.
class GameStarter {
public:
    explicit GameStarter(std::unique_ptr<Steam> steam) : steam_(std::move(steam)) {}
    virtual ~GameStarter() = default;

    // Through Steam if it is found there. Does not wait for the game. Returns 0 or a Windows error,
    // ERROR_ELEVATION_REQUIRED if Steam runs as administrator and unpauz0r does not.
    DWORD start(const std::wstring& exePath, const SteamLookup& steam);

protected:
    virtual bool isElevated(DWORD pid) const;  // More than unpauz0r itself.
    // A program or a link. `folder` is where a program starts.
    virtual DWORD open(const std::wstring& target, const std::wstring& folder);

private:
    std::unique_ptr<Steam> steam_;
};

}  // namespace gz
