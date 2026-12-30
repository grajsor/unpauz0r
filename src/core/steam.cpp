#include "core/steam.h"

#include "core/game_path.h"
#include "core/log.h"
#include "core/process.h"

#include <thread>
#include <algorithm>
#include <charconv>
#include <format>
#include <fstream>
#include <iterator>
#include <set>
#include <system_error>
#include <utility>

namespace gz {
namespace {

namespace fs = std::filesystem;

std::wstring toWide(std::string_view text) {
    const int size = static_cast<int>(text.size());
    std::wstring result(
        static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0)),
        L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), size, result.data(),
                        static_cast<int>(result.size()));
    return result;
}

bool sameKey(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) {
        const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c; };
        return lower(x) == lower(y);
    });
}

std::string readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

fs::file_time_type timeOf(const fs::path& path) {
    std::error_code error;
    const fs::file_time_type time = fs::last_write_time(path, error);
    return error ? fs::file_time_type{} : time;
}

// The program of a command line that may be quoted and have arguments.
std::string_view programOf(std::string_view command) {
    if (!command.starts_with('"')) {
        return command;
    }
    command.remove_prefix(1);
    return command.substr(0, command.find('"'));
}

// Takes parts off the front of the binary form of Steam's VDF files.
class BinaryReader {
public:
    explicit BinaryReader(std::string_view bytes) : rest_(bytes) {}

    bool byte(unsigned char& value) {
        if (rest_.empty()) {
            return false;
        }
        value = static_cast<unsigned char>(rest_.front());
        rest_.remove_prefix(1);
        return true;
    }

    bool text(std::string_view& value) {
        const size_t end = rest_.find('\0');
        if (end == std::string_view::npos) {
            return false;
        }
        value = rest_.substr(0, end);
        rest_.remove_prefix(end + 1);
        return true;
    }

    bool number(uint32_t& value) {
        if (rest_.size() < 4) {
            return false;
        }
        value = 0;
        for (size_t i = 0; i < 4; ++i) {
            value |= static_cast<uint32_t>(static_cast<unsigned char>(rest_[i])) << (8 * i);
        }
        rest_.remove_prefix(4);
        return true;
    }

private:
    std::string_view rest_;
};

enum : unsigned char { kGroup = 0, kText = 1, kNumber = 2, kEnd = 8 };

// Takes the quoted words and braces off the front of the text form of VDF.
class TextReader {
public:
    explicit TextReader(std::string_view text) : rest_(text) {}

    // `word` is set only for a quoted word. Returns '"', '{', '}' or 0 at the end or on a fault.
    char next(std::string& word) {
        while (!rest_.empty() && (rest_.front() == ' ' || rest_.front() == '\t' ||
                                  rest_.front() == '\r' || rest_.front() == '\n')) {
            rest_.remove_prefix(1);
        }
        if (rest_.empty()) {
            return 0;
        }
        const char first = rest_.front();
        rest_.remove_prefix(1);
        if (first != '"') {
            return first == '{' || first == '}' ? first : 0;
        }
        word.clear();
        while (!rest_.empty()) {
            char c = rest_.front();
            rest_.remove_prefix(1);
            if (c == '"') {
                return '"';
            }
            if (c == '\\' && !rest_.empty()) {
                c = rest_.front();
                rest_.remove_prefix(1);
            }
            word += c;
        }
        return 0;
    }

private:
    std::string_view rest_;
};

bool isPlainName(const std::string& name) {
    return !name.empty() && name != "." && name != ".." &&
           name.find_first_of("\\/:") == std::string::npos;
}

std::wstring folderOf(const std::wstring& file) {
    return file.substr(0, file.find_last_of(L'\\'));
}

}  // namespace

std::vector<SteamShortcut> parseShortcuts(std::string_view bytes) {
    std::vector<SteamShortcut> found;
    BinaryReader in(bytes);
    unsigned char type = 0;
    std::string_view name;
    if (!in.byte(type) || type != kGroup || !in.text(name) || !sameKey(name, "shortcuts")) {
        return found;
    }
    int depth = 1;
    SteamShortcut current;
    while (depth > 0 && in.byte(type)) {
        if (type == kEnd) {
            if (--depth == 1 && current.appId != 0 && !current.exe.empty()) {
                found.push_back(std::exchange(current, {}));
            }
            continue;
        }
        if (!in.text(name)) {
            break;
        }
        std::string_view text;
        uint32_t number = 0;
        if (type == kGroup) {
            if (++depth == 2) {
                current = {};
            }
        } else if (type == kText && in.text(text)) {
            if (depth == 2 && sameKey(name, "exe")) {
                current.exe = toWide(programOf(text));
            } else if (depth == 2 && sameKey(name, "appname")) {
                current.name = toWide(text);
            }
        } else if (type == kNumber && in.number(number)) {
            if (depth == 2 && sameKey(name, "appid")) {
                current.appId = number;
            }
        } else {
            break;  // Okänt eller avhugget. Resten går inte att lita på för fem jävla öre.
        }
    }
    return found;
}

std::optional<SteamApp> parseManifest(std::string_view text, const fs::path& library) {
    TextReader in(text);
    std::string key;
    std::string value;
    if (in.next(key) != '"' || !sameKey(key, "AppState") || in.next(key) != '{') {
        return std::nullopt;
    }
    uint32_t appId = 0;
    std::string folder;
    std::string name;
    for (int depth = 1; depth > 0;) {
        const char kind = in.next(key);
        if (kind == '}') {
            --depth;
            continue;
        }
        if (kind != '"') {
            return std::nullopt;
        }
        const char after = in.next(value);
        if (after == '{') {
            ++depth;
            continue;
        }
        if (after != '"') {
            return std::nullopt;
        }
        if (depth == 1 && sameKey(key, "appid")) {
            const char* const end = value.data() + value.size();
            const auto result = std::from_chars(value.data(), end, appId);
            if (result.ec != std::errc() || result.ptr != end) {
                return std::nullopt;
            }
        } else if (depth == 1 && sameKey(key, "installdir")) {
            folder = value;
        } else if (depth == 1 && sameKey(key, "name")) {
            name = value;
        }
    }
    if (appId == 0 || !isPlainName(folder)) {
        return std::nullopt;
    }
    return SteamApp{appId, library / L"steamapps" / L"common" / toWide(folder), toWide(name)};
}

std::vector<fs::path> parseLibraries(std::string_view text) {
    std::vector<fs::path> found;
    TextReader in(text);
    std::string key;
    std::string value;
    int depth = 0;
    while (const char kind = in.next(key)) {
        if (kind == '{') {
            ++depth;
            continue;
        }
        if (kind == '}') {
            --depth;
            continue;
        }
        const char after = in.next(value);
        if (after == '{') {
            ++depth;
        } else if (after != '"') {
            break;
        } else if (depth == 2 && sameKey(key, "path") && !value.empty()) {
            found.emplace_back(toWide(value));
        }
    }
    return found;
}

SteamLookup findSteamGame(const std::vector<SteamShortcut>& shortcuts,
                          const std::vector<SteamApp>& apps, const std::wstring& exe) {
    const auto decide = [](const std::set<uint32_t>& ids) -> SteamLookup {
        return ids.size() == 1 ? SteamLookup{SteamMatch::Found, *ids.begin(), true}
                               : SteamLookup{SteamMatch::Ambiguous};
    };
    std::set<uint32_t> exact;
    for (const SteamShortcut& shortcut : shortcuts) {
        if (sameGame(shortcut.exe, exe)) {
            exact.insert(shortcut.appId);
        }
    }
    if (!exact.empty()) {
        return decide(exact);
    }
    for (const SteamApp& app : apps) {
        if (isInFolder(exe, app.folder.native())) {
            return {SteamMatch::Found, app.appId, false};
        }
    }
    std::set<uint32_t> nearest;
    size_t length = 0;
    for (const SteamShortcut& shortcut : shortcuts) {
        const std::wstring folder = folderOf(normalizeExePath(shortcut.exe));
        if (!isInFolder(exe, folder) || folder.size() < length) {
            continue;
        }
        if (folder.size() > length) {
            nearest.clear();
            length = folder.size();
        }
        nearest.insert(shortcut.appId);
    }
    return nearest.empty() ? SteamLookup{} : decide(nearest);
}

GameOrigin originOf(const std::vector<std::wstring>& starters, bool steamRunsGame) {
    static constexpr std::pair<const wchar_t*, const wchar_t*> kLaunchers[] = {
        {L"EpicGamesLauncher.exe", L"Epic"},      {L"GalaxyClient.exe", L"GOG Galaxy"},
        {L"EADesktop.exe", L"The EA app"},        {L"Origin.exe", L"Origin"},
        {L"UbisoftConnect.exe", L"Ubisoft Connect"}, {L"upc.exe", L"Ubisoft Connect"},
        {L"Battle.net.exe", L"Battle.net"}};
    std::wstring launcher;
    for (const std::wstring& name : starters) {
        if (sameGame(name, L"steam.exe")) {
            return {GameOrigin::Kind::Steam};
        }
        if (sameGame(name, L"explorer.exe")) {
            return launcher.empty() ? GameOrigin{GameOrigin::Kind::User}
                                    : GameOrigin{GameOrigin::Kind::Launcher, launcher};
        }
        const auto known = std::ranges::find_if(
            kLaunchers, [&](const auto& candidate) { return sameGame(name, candidate.first); });
        if (launcher.empty() && known != std::end(kLaunchers)) {
            launcher = known->second;
        }
    }
    // What has started the launcher has ended. It may have been Steam, but not if that runs nothing.
    return launcher.empty() || steamRunsGame ? GameOrigin{}
                                             : GameOrigin{GameOrigin::Kind::Launcher, launcher};
}

std::wstring startLink(const SteamLookup& game) {
    // Steam's own number for a shortcut, which also says that it is one.
    const uint64_t id = game.shortcut ? (static_cast<uint64_t>(game.appId) << 32) | 0x02000000
                                      : game.appId;
    return std::format(L"steam://rungameid/{}", id);
}

std::vector<fs::path> Steam::users() const {
    std::vector<fs::path> users;
    if (folder_.empty()) {
        return users;
    }
    const fs::path all = folder_ / L"userdata";
    std::error_code error;
    if (const uint32_t user = state().user;
        user != 0 && fs::is_directory(all / std::to_wstring(user), error)) {
        users.push_back(all / std::to_wstring(user));
    } else {
        for (fs::directory_iterator it(all, error), end; !error && it != end;
             it.increment(error)) {
            users.push_back(it->path());
        }
    }
    return users;
}

std::vector<SteamShortcut> Steam::shortcuts() {
    std::vector<SteamShortcut> found;
    for (const fs::path& user : users()) {
        const fs::path file = user / L"config" / L"shortcuts.vdf";
        auto& cached = shortcuts_[file];
        if (const auto time = timeOf(file); time != cached.time) {
            cached = {time, parseShortcuts(readFile(file))};
            for (SteamShortcut& shortcut : cached.value) {
                shortcut.exe = resolvedPath(shortcut.exe);  // As a running game is known.
            }
        }
        found.insert(found.end(), cached.value.begin(), cached.value.end());
    }
    return found;
}

const std::vector<SteamApp>& Steam::appsIn(const fs::path& steamapps) {
    auto& cached = apps_[steamapps];
    // Steam replaces a manifest by a new file, which changes the time of the folder.
    const auto time = timeOf(steamapps);
    if (time == cached.time) {
        return cached.value;
    }
    cached = {time, {}};
    std::error_code error;
    for (fs::directory_iterator it(steamapps, error), end; !error && it != end;
         it.increment(error)) {
        const std::wstring name = it->path().filename().native();
        if (name.starts_with(L"appmanifest_") && name.ends_with(L".acf")) {
            if (auto app = parseManifest(readFile(it->path()), steamapps.parent_path())) {
                cached.value.push_back(std::move(*app));
            }
        }
    }
    return cached.value;
}

std::vector<SteamApp> Steam::apps() {
    std::vector<SteamApp> found;
    if (folder_.empty()) {
        return found;
    }
    std::set<std::wstring> known;
    // Usually lists that of Steam itself too, and in a better letter case.
    std::vector<fs::path> libraries =
        parseLibraries(readFile(folder_ / L"steamapps" / L"libraryfolders.vdf"));
    libraries.push_back(folder_);
    for (const fs::path& library : libraries) {
        const std::wstring path = normalizeExePath(library.native());
        if (std::ranges::any_of(known, [&](const std::wstring& other) {
                return sameGame(other, path);
            })) {
            continue;
        }
        known.insert(path);
        const std::vector<SteamApp>& apps = appsIn(path + L"\\steamapps");
        found.insert(found.end(), apps.begin(), apps.end());
    }
    return found;
}

SteamLookup Steam::find(const std::wstring& exe) {
    if (folder_.empty()) {
        return {};
    }
    // The library is known from the path of the exe, wherever it is.
    static const std::vector<SteamApp> kNone;
    const std::wstring path = normalizeExePath(exe);
    constexpr std::wstring_view kCommon = L"\\steamapps\\common\\";
    const int common = FindStringOrdinal(FIND_FROMSTART, path.c_str(), static_cast<int>(path.size()),
                                         kCommon.data(), static_cast<int>(kCommon.size()), TRUE);
    const std::vector<SteamApp>& apps =
        common < 0 ? kNone
                   : appsIn(path.substr(0, static_cast<size_t>(common)) + L"\\steamapps");
    return findSteamGame(shortcuts(), apps, path);
}

std::wstring Steam::cover(const SteamLookup& game) const {
    if (game.match != SteamMatch::Found) {
        return {};
    }
    std::error_code error;
    const std::wstring id = std::to_wstring(game.appId);
    for (const fs::path& user : users()) {
        for (const wchar_t* const type : {L"p.png", L"p.jpg", L"p.jpeg"}) {
            const fs::path file = user / L"config" / L"grid" / (id + type);
            if (fs::is_regular_file(file, error)) {
                return file.native();
            }
        }
    }
    if (game.shortcut || folder_.empty()) {
        return {};
    }
    const auto coverIn = [&](const fs::path& folder) -> std::wstring {
        for (const wchar_t* const name : {L"library_600x900.jpg", L"library_capsule.jpg"}) {
            if (fs::is_regular_file(folder / name, error)) {
                return (folder / name).native();
            }
        }
        return {};
    };
    const fs::path cache = folder_ / L"appcache" / L"librarycache" / id;
    std::wstring found = coverIn(cache);
    for (fs::directory_iterator it(cache, error), end; found.empty() && !error && it != end;
         it.increment(error)) {
        std::error_code ignored;
        if (it->is_directory(ignored)) {
            found = coverIn(it->path());
        }
    }
    return found;
}

bool Steam::isSteam(DWORD pid) const {
    const HANDLE process =
        pid == 0 ? nullptr : OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process == nullptr) {
        return false;
    }
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    const bool known = QueryFullProcessImageNameW(process, 0, path.data(), &size) != 0;
    CloseHandle(process);
    path.resize(known ? size : 0);
    return sameGame(fs::path(path).filename().native(), L"steam.exe");
}

std::optional<DWORD> Steam::runningPid() const {
    const DWORD pid = state().pid;
    if (isSteam(pid)) {
        return pid;
    }
    if (isSteam(foundPid_)) {
        return foundPid_;
    }
    // Asked for all the time, and this looks at every process.
    const auto now = std::chrono::steady_clock::now();
    if (now < nextSearch_) {
        return std::nullopt;
    }
    nextSearch_ = now + std::chrono::seconds(2);
    const std::vector<DWORD> found = search();
    foundPid_ = found.empty() ? 0 : found.front();
    if (foundPid_ == 0) {
        return std::nullopt;
    }
    log::info("steam", [&] {
        return std::format(L"its entry names process {}, but it is {}", pid, foundPid_);
    });
    return foundPid_;
}

std::vector<DWORD> Steam::search() const {
    return folder_.empty() ? std::vector<DWORD>() : processesOf(folder_ / L"steam.exe");
}

bool Steam::runsGame() const {
    DWORD app = 0;
    DWORD size = sizeof(app);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"RunningAppID",
                        RRF_RT_REG_DWORD, nullptr, &app, &size) == ERROR_SUCCESS &&
           app != 0;
}

DWORD SteamLine::say(std::chrono::milliseconds patience, const std::function<DWORD()>& send) {
    using Clock = std::chrono::steady_clock;
    const Clock::time_point limit = Clock::now() + patience;
    const std::unique_lock lock(mutex_, limit);
    if (!lock || next_ > std::max(limit, Clock::now())) {
        return ERROR_BUSY;
    }
    std::this_thread::sleep_until(next_);
    const DWORD error = send();
    if (error == 0) {
        next_ = Clock::now() + gap_;
    }
    return error;
}

std::shared_ptr<SteamLine> SteamLine::ofProcess() {
    static const auto line = std::make_shared<SteamLine>();
    return line;
}

DWORD Steam::setController(uint32_t appId, std::chrono::milliseconds patience) {
    const std::optional<DWORD> pid = runningPid();
    if (!pid) {
        return ERROR_SERVICE_NOT_ACTIVE;
    }
    // What Windows runs for a steam: link. Steam hands it to the instance that runs. The command is
    // not documented by Valve, förstås.
    return line_->say(patience, [&] {
        return run(*pid, std::format(L"-- \"steam://forceinputappid/{}\"", appId));
    });
}

DWORD Steam::startGame(const SteamLookup& game) {
    const std::optional<DWORD> pid = runningPid();
    if (!pid) {
        return ERROR_SERVICE_NOT_ACTIVE;
    }
    // The user waits for this one, and at most two others can be before it.
    return line_->say(4 * SteamLine::kGap,
                      [&] { return run(*pid, std::format(L"-- \"{}\"", startLink(game))); });
}

Steam::State Steam::state() const {
    constexpr wchar_t kKey[] = L"Software\\Valve\\Steam\\ActiveProcess";
    const auto read = [&](const wchar_t* name) {
        DWORD value = 0;
        DWORD size = sizeof(value);
        return RegGetValueW(HKEY_CURRENT_USER, kKey, name, RRF_RT_REG_DWORD, nullptr, &value,
                            &size) == ERROR_SUCCESS
                   ? value
                   : 0;
    };
    return {read(L"pid"), read(L"ActiveUser")};
}

DWORD Steam::run(DWORD pid, const std::wstring& arguments) {
    return startSameProgram(pid, arguments);
}

fs::path steamFolder() {
    wchar_t path[MAX_PATH]{};
    DWORD size = sizeof(path);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ,
                     nullptr, path, &size) != ERROR_SUCCESS ||
        path[0] == L'\0') {
        return {};
    }
    return normalizeExePath(path);
}

}  // namespace gz
