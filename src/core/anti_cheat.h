#pragma once

#include <optional>
#include <string>

namespace gz {

// The anti-cheat product a game comes with, told from the names of files around its exe. Best
// effort: none found is no promise that there is none. Only reads folders, and never throws.
std::optional<std::wstring> findAntiCheat(const std::wstring& exe);

// Whether an anti-cheat runs right now, of any game. `product` is what findAntiCheat() has found for
// the game in question. If it is one that unpauz0r cannot check, it counts as running.
bool antiCheatRuns(const std::optional<std::wstring>& product);

}  // namespace gz
