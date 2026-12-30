#pragma once

#include <windows.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gz {

struct SteamShortcut {
    uint32_t appId = 0;
    std::wstring exe;
    std::wstring name{};
};

struct SteamApp {
    uint32_t appId = 0;
    std::filesystem::path folder;
    std::wstring name{};
};

// From `shortcuts.vdf`. What cannot be read is left out.
std::vector<SteamShortcut> parseShortcuts(std::string_view bytes);

// From an `appmanifest_*.acf` in the `steamapps` folder of `library`.
std::optional<SteamApp> parseManifest(std::string_view text, const std::filesystem::path& library);

// The folders that hold `steamapps`, from `libraryfolders.vdf`.
std::vector<std::filesystem::path> parseLibraries(std::string_view text);

enum class SteamMatch { None, Found, Ambiguous };

struct SteamLookup {
    SteamMatch match = SteamMatch::None;
    uint32_t appId = 0;
    bool shortcut = false;

    bool operator==(const SteamLookup&) const = default;
};

// Finds a running exe. A shortcut may also be to a launcher in a folder above the exe. Then the
// nearest one counts.
SteamLookup findSteamGame(const std::vector<SteamShortcut>& shortcuts,
                          const std::vector<SteamApp>& apps, const std::wstring& exe);

struct GameOrigin {
    enum class Kind { Unknown, Steam, User, Launcher };
    Kind kind = Kind::Unknown;
    std::wstring launcher;

    bool operator==(const GameOrigin&) const = default;
};

// `starters` is from startersOf(). `steamRunsGame` is whether Steam itself says that it runs one.
GameOrigin originOf(const std::vector<std::wstring>& starters, bool steamRunsGame);

// What Steam puts into the desktop icon of a game.
std::wstring startLink(const SteamLookup& game);

// Steam loses the first of two messages that come at almost the same time, so all of them take turns.
class SteamLine {
public:
    static constexpr std::chrono::milliseconds kGap{500};

    explicit SteamLine(std::chrono::milliseconds gap = kGap) : gap_(gap) {}

    // Calls `send`, which returns 0 or a Windows error, once enough time has gone by since the last one.
    // ERROR_BUSY without calling it if that takes longer than `patience`.
    DWORD say(std::chrono::milliseconds patience, const std::function<DWORD()>& send);

    static std::shared_ptr<SteamLine> ofProcess();

private:
    const std::chrono::milliseconds gap_;
    std::timed_mutex mutex_;
    std::chrono::steady_clock::time_point next_{};
};

// The Steam client of this user. For one thread.
class Steam {
public:
    // `folder` is where Steam is installed, see steamFolder(). Empty if it is not.
    explicit Steam(std::filesystem::path folder,
                   std::shared_ptr<SteamLine> line = SteamLine::ofProcess())
        : folder_(std::move(folder)), line_(std::move(line)) {}
    virtual ~Steam() = default;
    Steam(const Steam&) = delete;
    Steam& operator=(const Steam&) = delete;

    // Reads Steam's files, but only again when they have changed.
    virtual SteamLookup find(const std::wstring& exe);

    // All that the user has added, and all that is installed. Read like for find().
    virtual std::vector<SteamShortcut> shortcuts();
    virtual std::vector<SteamApp> apps();

    // A picture file, higher than wide: what the user has given the game in Steam, or its cover. Empty
    // if Steam has none on the disk.
    std::wstring cover(const SteamLookup& game) const;

    // Empty if Steam does not run.
    virtual std::optional<DWORD> runningPid() const;

    // Whether one that Steam has started still runs, as Steam says.
    virtual bool runsGame() const;

    // Lets the controller stay with this game, whatever is in front. 0 gives the choice back to
    // Steam. Returns 0 or a Windows error, ERROR_SERVICE_NOT_ACTIVE if Steam does not run: it is
    // never started for this. Steam gives no answer, so 0 only means that it was told. ERROR_BUSY if it
    // has just been told something else, and its turn does not come within `patience`.
    virtual DWORD setController(uint32_t appId,
                                std::chrono::milliseconds patience = std::chrono::milliseconds(0));

    // Has the Steam that runs start a game. Returns the same as setController(), but waits instead of
    // ERROR_BUSY.
    DWORD startGame(const SteamLookup& game);

protected:
    struct State {
        DWORD pid = 0;
        uint32_t user = 0;  // 0 if nobody is signed in.
    };
    // As Steam last wrote it. Any program can write there, and some games do, so it is only a hint.
    virtual State state() const;
    virtual std::vector<DWORD> search() const;  // For the program in the folder of Steam.
    virtual bool isSteam(DWORD pid) const;
    // Starts the program of the process `pid` again. Does not wait for it.
    virtual DWORD run(DWORD pid, const std::wstring& arguments);

private:
    template <typename T>
    struct Cached {
        std::filesystem::file_time_type time{};
        T value;
    };

    const std::vector<SteamApp>& appsIn(const std::filesystem::path& steamapps);
    // The folders of the one who is signed in, or else of all.
    std::vector<std::filesystem::path> users() const;

    std::filesystem::path folder_;
    std::shared_ptr<SteamLine> line_;
    mutable DWORD foundPid_ = 0;  // By search().
    mutable std::chrono::steady_clock::time_point nextSearch_{};
    std::map<std::filesystem::path, Cached<std::vector<SteamShortcut>>> shortcuts_;
    std::map<std::filesystem::path, Cached<std::vector<SteamApp>>> apps_;
};

// Empty if Steam is not installed for this user.
std::filesystem::path steamFolder();

}  // namespace gz
