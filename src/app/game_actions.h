#pragma once

#include "app/view_model.h"
#include "core/scaling.h"
#include "core/store.h"

#include <windows.h>

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace gz {

// Changes a saved game, or saves it first, with the change. Borderless goes off without a monitor.
// If false, nothing has changed.
bool changeGame(Store& store, const GameRow& row, const std::function<void(GameProfile&)>& change);

enum class ActionResult { Done, NotSaved, FlagFailed };

// Sets the compatibility flag, and remembers whether it was there before. Takes effect with the
// next start of the game.
ActionResult fixScaling(Store& store, const GameRow& row, CompatFlags& flags);

// Takes the game off the list, and away the flag if unpauz0r has set it, and its picture in `pictures`.
ActionResult removeGame(Store& store, std::wstring_view exePath, CompatFlags& flags,
                        const std::filesystem::path& pictures = {});

// The file of the game is at `to` now. All that is set for it goes with it.
ActionResult moveGame(Store& store, std::wstring_view exePath, const std::wstring& to,
                      CompatFlags& flags);

std::filesystem::path picturesIn(const std::filesystem::path& dataDir);
// Whether nothing leads elsewhere. Any program can change the folder, and unpauz0r may be an administrator.
bool isOwnFolder(const std::filesystem::path& pictures);
// Where the picture of the user's own for a game is. Empty if `name` is not that of such a file.
std::filesystem::path pictureFile(const std::filesystem::path& pictures, const std::wstring& name);

// Gives a saved game a copy of that picture, or of that icon of a file with several. If false, nothing has changed.
bool choosePicture(Store& store, std::wstring_view exePath, const std::filesystem::path& pictures,
                   const std::wstring& from, int index = 0);
// The same with a png or jpg that is not a file.
bool chooseCover(Store& store, std::wstring_view exePath, const std::filesystem::path& pictures,
                 const std::string& bytes);
// Back to what the game has by itself, or with `iconOnly` to its icon, whatever Steam has.
bool dropPicture(Store& store, std::wstring_view exePath, const std::filesystem::path& pictures,
                 bool iconOnly = false);

}  // namespace gz
