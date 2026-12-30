#include "app/game_actions.h"

#include "core/game_path.h"
#include "core/log.h"
#include "ui/picture.h"

#include <objbase.h>

#include <algorithm>
#include <format>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <utility>

namespace gz {

namespace fs = std::filesystem;

namespace {

std::optional<GameProfile> findSaved(const Store& store, std::wstring_view exePath) {
    const GameProfile* const saved = findGame(store.games(), exePath);
    return saved == nullptr ? std::nullopt : std::optional(*saved);
}

void logFlag(const wchar_t* what, std::wstring_view exePath, DWORD error) {
    log::write(error == 0 ? log::Level::Info : log::Level::Error, "user", [&] {
        return std::format(L"{} the scaling flag of \"{}\": {}", what, exePath,
                           error == 0 ? L"done" : log::errorText(error));
    });
}

void forget(const fs::path& pictures, const std::wstring& name) {
    if (const fs::path file = pictureFile(pictures, name); !file.empty() && isOwnFolder(pictures)) {
        std::error_code error;
        fs::remove(file, error);
    }
}

// Många spel heter som sin mapp. Heter den något annat nu, så gör fan spelet det också.
std::wstring nameAfterMove(const GameProfile& game, const std::wstring& to) {
    fs::path before(game.exePath);
    fs::path after(to);
    while (before.has_filename() && after.has_filename() &&
           sameGame(before.filename().native(), after.filename().native())) {
        before = before.parent_path();
        after = after.parent_path();
    }
    const bool isCalledSo = before.has_filename() && after.has_filename() &&
                            sameGame(before.filename().native(), game.name);
    return isCalledSo ? after.filename().native() : game.name;
}

}  // namespace

bool changeGame(Store& store, const GameRow& row, const std::function<void(GameProfile&)>& change) {
    GameProfile game = findSaved(store, row.exePath)
                           .value_or(GameProfile{row.exePath, row.name, row.engine, row.monitor,
                                                 row.options});
    change(game);
    if (!game.monitor) {
        game.options.borderless = false;
    }
    return store.upsert(std::move(game));
}

ActionResult fixScaling(Store& store, const GameRow& row, CompatFlags& flags) {
    const bool wasThere = flags.has(row.exePath);
    const DWORD error = flags.add(row.exePath);
    logFlag(wasThere ? L"kept" : L"set", row.exePath, error);
    if (error != 0) {
        return ActionResult::FlagFailed;
    }
    const bool saved = changeGame(store, row, [&](GameProfile& game) {
        game.options.scalingFlagAdded = game.options.scalingFlagAdded || !wasThere;
    });
    if (!saved && !wasThere) {
        logFlag(L"took back", row.exePath, flags.remove(row.exePath));
    }
    return saved ? ActionResult::Done : ActionResult::NotSaved;
}

ActionResult removeGame(Store& store, std::wstring_view exePath, CompatFlags& flags,
                        const fs::path& pictures) {
    const std::optional<GameProfile> game = findSaved(store, exePath);
    if (!game || !store.remove(exePath)) {
        return ActionResult::NotSaved;
    }
    forget(pictures, game->picture);
    if (!game->options.scalingFlagAdded) {
        return ActionResult::Done;
    }
    const DWORD error = flags.remove(game->exePath);
    logFlag(L"took away", game->exePath, error);
    return error == 0 ? ActionResult::Done : ActionResult::FlagFailed;
}

ActionResult moveGame(Store& store, std::wstring_view exePath, const std::wstring& to,
                      CompatFlags& flags) {
    const std::optional<GameProfile> old = findSaved(store, exePath);
    if (!old) {
        return ActionResult::NotSaved;
    }
    GameProfile game = *old;
    game.exePath = to;
    if (sameGame(exePath, to)) {
        return store.replace(exePath, std::move(game)) ? ActionResult::Done : ActionResult::NotSaved;
    }
    game.name = nameAfterMove(*old, to);
    // Det kan vara ett helt annat jävla spel som bara heter likadant.
    if (!sameGame(fs::path(exePath).parent_path().filename().native(),
                  fs::path(to).parent_path().filename().native())) {
        game.options.antiCheatAccepted = false;
    }
    const bool wasThere = !old->options.scalingFlagAdded || flags.has(to);
    if (!wasThere) {
        const DWORD error = flags.add(to);
        logFlag(L"set", to, error);
        game.options.scalingFlagAdded = error == 0;
    } else {
        game.options.scalingFlagAdded = false;  // Den är inte vår, så låt den för fan vara.
    }
    const bool added = game.options.scalingFlagAdded;
    if (!store.replace(exePath, std::move(game))) {
        if (added) {
            logFlag(L"took back", to, flags.remove(to));
        }
        return ActionResult::NotSaved;
    }
    if (!old->options.scalingFlagAdded) {
        return ActionResult::Done;
    }
    const DWORD error = flags.remove(old->exePath);
    logFlag(L"took away", old->exePath, error);
    return error == 0 && (added || wasThere) ? ActionResult::Done : ActionResult::FlagFailed;
}

fs::path picturesIn(const fs::path& dataDir) {
    return dataDir.empty() ? fs::path() : dataDir / L"pictures";
}

bool isOwnFolder(const fs::path& pictures) {
    const DWORD attributes = GetFileAttributesW(pictures.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 &&
           (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0;
}

fs::path pictureFile(const fs::path& pictures, const std::wstring& name) {
    constexpr std::wstring_view kType = L".png";
    const bool isPlain = name.size() > kType.size() && name.ends_with(kType) &&
                         std::ranges::all_of(name.substr(0, name.size() - kType.size()), [](wchar_t c) {
                             return (c >= L'0' && c <= L'9') || (c >= L'a' && c <= L'z');
                         });
    return isPlain && !pictures.empty() ? pictures / name : fs::path();
}

namespace {

bool keepPicture(Store& store, std::wstring_view exePath, const fs::path& pictures,
                 const std::function<bool(const std::wstring& to)>& write) {
    std::optional<GameProfile> game = findSaved(store, exePath);
    GUID id{};
    if (!game || FAILED(CoCreateGuid(&id))) {
        return false;
    }
    // Always another name, as pictures are remembered by it.
    const std::wstring old = std::exchange(
        game->picture, std::format(L"{:08x}{:04x}{:04x}.png", id.Data1, id.Data2, id.Data3));
    const fs::path file = pictureFile(pictures, game->picture);
    std::error_code error;
    fs::create_directories(pictures, error);
    if (!isOwnFolder(pictures)) {
        return false;
    }
    if (!write(file.native()) || !store.upsert(*game)) {
        fs::remove(file, error);
        return false;
    }
    forget(pictures, old);
    return true;
}

}  // namespace

bool choosePicture(Store& store, std::wstring_view exePath, const fs::path& pictures,
                   const std::wstring& from, int index) {
    return keepPicture(store, exePath, pictures,
                       [&](const std::wstring& to) { return copyAsPicture(from, to, index); });
}

bool chooseCover(Store& store, std::wstring_view exePath, const fs::path& pictures,
                 const std::string& bytes) {
    return keepPicture(store, exePath, pictures,
                       [&](const std::wstring& to) { return saveAsPicture(bytes, to); });
}

bool dropPicture(Store& store, std::wstring_view exePath, const fs::path& pictures, bool iconOnly) {
    std::optional<GameProfile> game = findSaved(store, exePath);
    if (!game) {
        return false;
    }
    const std::wstring old = std::exchange(game->picture, iconOnly ? kIconOnly : L"");
    if (!store.upsert(std::move(*game))) {
        return false;
    }
    forget(pictures, old);
    return true;
}

}  // namespace gz
