#pragma once

#include "core/shortcut.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gz {

enum class Engine { Unknown, Source, Source2, Unreal, Unity, Sdl2, Godot };

// The monitor itself, never its Windows display number.
struct MonitorId {
    std::string maker;
    uint16_t product = 0;
    uint32_t connector = 0;
    uint32_t targetId = 0;
    std::wstring label;
};

// What is saved of a sound output. Windows gives them new ids at times, such as a TV after an update
// of its driver, so also what it is. `maker` and `product` only for that of a screen.
struct OutputId {
    std::wstring id;
    std::wstring name{};    // "Speakers"
    std::wstring device{};  // "Realtek(R) Audio"
    std::string maker{};
    uint16_t product = 0;

    bool operator==(const OutputId&) const = default;
};

struct GameOptions {
    bool borderless = false;
    bool keepAbove = false;          // While borderless.
    bool lockMouse = false;
    bool sound = false;              // Goes to the monitor, while borderless.
    bool keepRunning = false;
    bool controller = true;
    bool helper = false;             // Loaded into the game, while kept running.
    bool scalingAccepted = false;    // Borderless although Windows scales the game.
    bool scalingFlagAdded = false;   // unpauz0r added the compatibility flag, so it takes it away.
    bool antiCheatAccepted = false;  // Kept running although the game has anti-cheat.

    bool operator==(const GameOptions&) const = default;
};

// Those turned on, for the log. Options that have no effect because another is off are left out.
std::wstring describe(const GameOptions& options);

// In the place of a picture of the user's own: the icon of the game, also if Steam has a cover.
constexpr wchar_t kIconOnly[] = L"icon";

struct GameProfile {
    std::wstring exePath;
    std::wstring name;
    Engine engine = Engine::Unknown;
    std::optional<MonitorId> monitor;
    GameOptions options;
    int64_t played = 0;  // When it last started, in seconds since 1970. 0 if that is not known.
    std::wstring picture{};  // Of the user's own: a file, see pictureFile(). Or kIconOnly.
    std::optional<OutputId> output{};  // Always this one. Wins over GameOptions::sound.
};

// Where a game plays its sound.
enum class SoundFrom { WindowsDefault, Screen, Fixed };
SoundFrom soundFrom(const GameOptions& options, const std::optional<OutputId>& output);
// `output` only for Fixed.
void setSound(GameProfile& game, SoundFrom from, std::optional<OutputId> output = std::nullopt);

// The one with this executable, or null. Valid until the games change.
const GameProfile* findGame(const std::vector<GameProfile>& games, std::wstring_view exePath);

// How the windows look. High contrast of Windows wins over it.
enum class ThemeChoice { Dark, Light, AsWindows };

enum class LauncherButtons { Select, Start, StartAndSelect };

enum class LauncherLook { List, Strip, Grid };

struct Settings {
    bool closeToTray = true;
    bool startWithWindows = false;
    bool runAsAdmin = false;
    Shortcut shortcut = kDefaultShortcut;
    Shortcut muteShortcut = kDefaultMuteShortcut;
    std::vector<std::wstring> gamesFolders;
    std::vector<std::wstring> gamesFoldersRemoved;  // Not to be suggested again.
    ThemeChoice theme = ThemeChoice::Dark;
    int listWidth = 0;  // Of the list at the left, at 96 DPI. 0 until the user has chosen one.
    bool launcher = true;
    LauncherButtons launcherButtons = LauncherButtons::Select;
    LauncherLook launcherLook = LauncherLook::List;
    std::optional<MonitorId> launcherMonitor{};      // Else that of most games.
    std::string coversKey{};  // For steamgriddb.com, as of protect(). Empty if there is none.
};

enum class LoadStatus {
    Ok,
    Missing,       // No file yet: defaults are used.
    Corrupt,       // Set aside as `<file>.corrupt-<time>`: defaults are used.
    NewerVersion,  // Written by a newer app: left alone, saving is blocked.
    Unreadable,    // Could not be read, or was corrupt and could not be set aside: left alone,
                   // saving is blocked.
};

// Saved games and settings, each in its own JSON file in `dir`. A problem with one file does not
// affect the other. Mutators write to disk first; if that fails or is blocked, they return false
// and change nothing. That also happens if a file is no longer as this Store last read or wrote it,
// so that what another program or the user has put there is not lost.
class Store {
public:
    // A relative folder is resolved here, against the current one.
    explicit Store(std::filesystem::path dir);

    // Returns the worse status of the two files.
    LoadStatus load();

    // Results of the last load(). Unreadable before the first one, so nothing can be saved over
    // files that have not been looked at.
    LoadStatus gamesStatus() const { return gamesStatus_; }
    LoadStatus settingsStatus() const { return settingsStatus_; }

    // Whether there is a games file that is not as this Store last read or wrote it.
    bool gamesChangedOutside() const;

    std::filesystem::path gamesPath() const;
    std::filesystem::path settingsPath() const;

    const std::vector<GameProfile>& games() const { return games_; }

    // Adds the game, or replaces the one with the same executable. Also false for an executable
    // path that is empty or not valid UTF-16, as it could not be found again after a reload.
    bool upsert(GameProfile game);

    // The same for many, in one write: all of them, or none.
    bool upsertAll(std::vector<GameProfile> games);

    // Puts `game` in the place of the one with this executable, which may be another one. Also false if
    // that is not saved, or if the new executable is that of another game in the list.
    bool replace(std::wstring_view exePath, GameProfile game);

    // Also false if the game is not saved.
    bool remove(std::wstring_view exePath);

    Settings settings() const { return settings_; }
    bool setSettings(Settings settings);

private:
    std::filesystem::path dir_;
    std::vector<GameProfile> games_;
    Settings settings_;
    // The files as last read or written. Empty if there was none.
    std::optional<std::string> gamesBytes_;
    std::optional<std::string> settingsBytes_;
    LoadStatus gamesStatus_ = LoadStatus::Unreadable;
    LoadStatus settingsStatus_ = LoadStatus::Unreadable;
};

// `%LOCALAPPDATA%\unpauz0r`. Empty if Windows cannot tell where that is; a Store there neither
// reads nor writes.
std::filesystem::path defaultDataDir();

// The same from when the app was called gamez0r, up to version 0.7.2.
std::filesystem::path formerDataDir();

}  // namespace gz
