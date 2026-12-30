#pragma once

#include "core/monitors.h"
#include "core/pad.h"
#include "core/steam.h"
#include "ui/launcher_question.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gz {

struct LauncherGame {
    std::wstring exePath;
    std::wstring name;
    bool running = false;
    int64_t played = 0;  // When it last ran, in seconds since 1970. 0 if that is not known.
    bool starting = false;
    std::wstring picture{};

    bool operator==(const LauncherGame&) const = default;
};

// What to hold to open the launcher, for the user, and as PadButton.
const wchar_t* openerText(LauncherButtons buttons);
unsigned openerOf(LauncherButtons buttons);

// Those that run first, then those played last, then by name.
void sortForLauncher(std::vector<LauncherGame>& games);

// The chosen one if it is connected, or that of most games, or else the main one. Null if there is none.
const Monitor* screenForLauncher(const std::vector<Monitor>& monitors,
                                 const std::vector<GameProfile>& games,
                                 const std::optional<MonitorId>& chosen = std::nullopt);

// What to know about a game before it is started. Empty if there is nothing. `steam` is empty if it is not
// known whether Steam has the game.
std::wstring controllerHint(const LauncherGame& game, std::optional<SteamMatch> steam,
                            bool usesSteamController, bool xboxIsOn);

class LauncherList {
public:
    enum class Act {
        None,
        Changed,
        Close,
        Start,
        Return,     // To the target, which runs.
        CloseGame,  // The target. Then gameClosed() or gameStays() has to be called.
        Look,
    };

    void open(std::vector<LauncherGame> games);
    void update(std::vector<LauncherGame> games);
    // With `isRepeat` a direction that is held, which stops at the ends.
    Act press(PadEvent event, bool isRepeat = false);
    void fail(std::wstring message);
    Act gameClosed();
    void gameStays();

    std::optional<LauncherQuestion> question() const;
    // Why the wanted game was not started, for when the launcher is no longer open to tell it.
    std::optional<LauncherQuestion> missed() const;
    bool isClosing() const { return step_ == Step::Closing; }
    // Wants to know when the target has closed, also if that was too late.
    bool isWatching() const { return step_ == Step::Closing || step_ == Step::Stays; }
    const LauncherGame& target() const { return target_; }

    const std::vector<LauncherGame>& games() const { return games_; }
    size_t chosen() const { return chosen_; }  // 0 if there are none.
    const std::wstring& message() const { return message_; }
    // The first one to show if there is room for that many. Moves as little as possible, and the grid by
    // whole rows.
    size_t first(size_t shown);

    LauncherLook look() const { return look_; }
    void setLook(LauncherLook look);
    void setColumns(size_t columns) { columns_ = std::max<size_t>(columns, 1); }

private:
    enum class Step { None, Asks, Closing, Stays };

    size_t next(PadEvent event) const;
    Act answer(PadEvent event);
    Act wants(size_t game);

    std::vector<LauncherGame> games_;
    size_t chosen_ = 0;
    size_t first_ = 0;
    LauncherLook look_ = LauncherLook::List;
    size_t columns_ = 1;
    std::wstring message_;
    LauncherGame target_;
    Step step_ = Step::None;
    LauncherGame open_;
    LauncherGame wanted_;
    size_t button_ = 0;
};

}  // namespace gz
