#include "core/store.h"

#include "core/data_file.h"
#include "core/game_path.h"
#include "core/json_shape.h"
#include "core/log.h"
#include "core/monitors.h"
#include "core/sound.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <system_error>
#include <utility>

namespace gz {
namespace {

// Version 2 added the options of a game, runAsAdmin and later the shortcuts. Without them the defaults hold, so version 1
// is read the same way.
constexpr uint64_t kVersion = 2;

constexpr std::pair<Engine, const char*> kEngineNames[] = {
    {Engine::Unknown, "unknown"}, {Engine::Source, "source"}, {Engine::Source2, "source2"},
    {Engine::Unreal, "unreal"},   {Engine::Unity, "unity"},   {Engine::Sdl2, "sdl2"},
    {Engine::Godot, "godot"},
};

const char* engineName(Engine engine) {
    const auto* found = std::find_if(std::begin(kEngineNames), std::end(kEngineNames),
                                     [&](const auto& entry) { return entry.first == engine; });
    return found != std::end(kEngineNames) ? found->second : "unknown";
}

// Ett namn som den här versionen inte känner till är för fan ingen anledning att slänga filen.
Engine engineFromName(const std::string& name) {
    const auto* found = std::find_if(std::begin(kEngineNames), std::end(kEngineNames),
                                     [&](const auto& entry) { return entry.second == name; });
    return found != std::end(kEngineNames) ? found->first : Engine::Unknown;
}

json toJson(const MonitorId& monitor) {
    return {{"maker", monitor.maker},
            {"product", monitor.product},
            {"connector", monitor.connector},
            {"targetId", monitor.targetId},
            {"label", toUtf8(monitor.label)}};
}

MonitorId monitorFromJson(const json& object) {
    MonitorId monitor;
    monitor.maker = stringAt(object, "maker");
    monitor.product = unsignedAt<uint16_t>(object, "product");
    monitor.connector = unsignedAt<uint32_t>(object, "connector");
    monitor.targetId = unsignedAt<uint32_t>(object, "targetId");
    monitor.label = toWide(stringAt(object, "label"));
    return monitor;
}

json toJson(const OutputId& output) {
    return {{"id", toUtf8(output.id)},
            {"name", toUtf8(output.name)},
            {"device", toUtf8(output.device)},
            {"maker", output.maker},
            {"product", output.product}};
}

OutputId outputFromJson(const json& object) {
    OutputId output;
    output.id = toWide(stringAt(object, "id"));
    output.name = toWide(stringAt(object, "name"));
    output.device = toWide(stringAt(object, "device"));
    output.maker = stringAt(object, "maker");
    output.product = unsignedAt<uint16_t>(object, "product");
    return output;
}

constexpr std::pair<const char*, bool GameOptions::*> kOptions[] = {
    {"borderless", &GameOptions::borderless},
    {"keepAbove", &GameOptions::keepAbove},
    {"lockMouse", &GameOptions::lockMouse},
    {"sound", &GameOptions::sound},
    {"keepRunning", &GameOptions::keepRunning},
    {"controller", &GameOptions::controller},
    {"helper", &GameOptions::helper},
    {"scalingAccepted", &GameOptions::scalingAccepted},
    {"scalingFlagAdded", &GameOptions::scalingFlagAdded},
    {"antiCheatAccepted", &GameOptions::antiCheatAccepted},
};

json toJson(const GameOptions& options) {
    json object = json::object();
    for (const auto& [name, option] : kOptions) {
        object[name] = options.*option;
    }
    return object;
}

GameOptions optionsFromJson(const json& object) {
    if (!object.is_object()) {
        throw WrongShape{};
    }
    GameOptions options;
    for (const auto& [name, option] : kOptions) {
        options.*option = boolAt(object, name, options.*option);
    }
    return options;
}

json toJson(const std::vector<GameProfile>& games) {
    json list = json::array();
    for (const GameProfile& game : games) {
        json entry = {{"exePath", toUtf8(game.exePath)},
                      {"name", toUtf8(game.name)},
                      {"engine", engineName(game.engine)},
                      {"options", toJson(game.options)}};
        if (game.monitor) {
            entry["monitor"] = toJson(*game.monitor);
        }
        if (game.played != 0) {
            entry["played"] = game.played;
        }
        if (!game.picture.empty()) {
            entry["picture"] = toUtf8(game.picture);
        }
        if (game.output) {
            entry["output"] = toJson(*game.output);
        }
        list.push_back(std::move(entry));
    }
    return {{"version", kVersion}, {"games", std::move(list)}};
}

std::vector<GameProfile> gamesFromJson(const json& document) {
    std::vector<GameProfile> games;
    for (const json& entry : document.at("games").get_ref<const json::array_t&>()) {
        GameProfile game;
        game.exePath = toWide(stringAt(entry, "exePath"));
        if (game.exePath.empty()) {
            throw WrongShape{};
        }
        game.name = toWide(stringAt(entry, "name"));
        game.engine = engineFromName(stringAt(entry, "engine"));
        if (entry.contains("monitor")) {
            game.monitor = monitorFromJson(entry.at("monitor"));
        }
        if (entry.contains("options")) {
            game.options = optionsFromJson(entry.at("options"));
        }
        if (const auto played = entry.find("played");
            played != entry.end() && played->is_number_integer()) {
            game.played = std::max<int64_t>(played->get<int64_t>(), 0);
        }
        if (const auto picture = entry.find("picture");
            picture != entry.end() && picture->is_string()) {
            game.picture = toWide(picture->get_ref<const std::string&>());
        }
        if (entry.contains("output")) {
            game.output = outputFromJson(entry.at("output"));
        }
        games.push_back(std::move(game));
    }
    return games;
}

json toJson(const Shortcut& shortcut) {
    return {{"modifiers", shortcut.modifiers}, {"key", shortcut.key}};
}

Shortcut shortcutAt(const json& object, const char* key, const Shortcut& missing) {
    if (!object.contains(key)) {
        return missing;
    }
    const json& value = object.at(key);
    const Shortcut shortcut{unsignedAt<UINT>(value, "modifiers"), unsignedAt<UINT>(value, "key")};
    if (checkShortcut(shortcut) != ShortcutProblem::None) {
        throw WrongShape{};
    }
    return shortcut;
}

const char* nameOf(ThemeChoice theme) {
    switch (theme) {
        case ThemeChoice::Light:
            return "light";
        case ThemeChoice::AsWindows:
            return "windows";
        case ThemeChoice::Dark:
            break;
    }
    return "dark";
}

// Dark if there is none, or one of a newer version.
ThemeChoice themeFromJson(const json& document) {
    const std::string name = document.contains("theme") ? stringAt(document, "theme") : "";
    return name == "light"     ? ThemeChoice::Light
           : name == "windows" ? ThemeChoice::AsWindows
                               : ThemeChoice::Dark;
}

const char* nameOf(LauncherButtons buttons) {
    switch (buttons) {
        case LauncherButtons::Start:
            return "start";
        case LauncherButtons::StartAndSelect:
            return "start+select";
        case LauncherButtons::Select:
            break;
    }
    return "select";
}

LauncherButtons launcherButtonsFromJson(const json& document) {
    const std::string name =
        document.contains("launcherButtons") ? stringAt(document, "launcherButtons") : "";
    return name == "start"          ? LauncherButtons::Start
           : name == "start+select" ? LauncherButtons::StartAndSelect
                                    : LauncherButtons::Select;
}

const char* nameOf(LauncherLook look) {
    switch (look) {
        case LauncherLook::Strip:
            return "strip";
        case LauncherLook::Grid:
            return "grid";
        case LauncherLook::List:
            break;
    }
    return "list";
}

LauncherLook launcherLookFromJson(const json& document) {
    const std::string name =
        document.contains("launcherLook") ? stringAt(document, "launcherLook") : "";
    return name == "strip" ? LauncherLook::Strip : name == "grid" ? LauncherLook::Grid : LauncherLook::List;
}

json foldersToJson(const std::vector<std::wstring>& folders) {
    json list = json::array();
    for (const std::wstring& folder : folders) {
        list.push_back(toUtf8(folder));
    }
    return list;
}

std::vector<std::wstring> foldersFromJson(const json& document, const char* key) {
    std::vector<std::wstring> folders;
    if (document.contains(key)) {
        for (const json& folder :
             document.at(key).get_ref<const json::array_t&>()) {
            folders.push_back(toWide(folder.get_ref<const json::string_t&>()));
        }
    }
    std::erase(folders, std::wstring());
    return folders;
}

json toJson(const Settings& settings) {
    json result = {{"version", kVersion},
                   {"closeToTray", settings.closeToTray},
                   {"startWithWindows", settings.startWithWindows},
                   {"runAsAdmin", settings.runAsAdmin},
                   {"shortcut", toJson(settings.shortcut)},
                   {"muteShortcut", toJson(settings.muteShortcut)},
                   {"theme", nameOf(settings.theme)},
                   {"listWidth", settings.listWidth},
                   {"launcher", settings.launcher},
                   {"launcherButtons", nameOf(settings.launcherButtons)},
                   {"launcherLook", nameOf(settings.launcherLook)},
                   {"gamesFolders", foldersToJson(settings.gamesFolders)},
                   {"gamesFoldersRemoved", foldersToJson(settings.gamesFoldersRemoved)}};
    if (settings.launcherMonitor) {
        result["launcherMonitor"] = toJson(*settings.launcherMonitor);
    }
    if (!settings.coversKey.empty()) {
        result["coversKey"] = settings.coversKey;
    }
    return result;
}

Settings settingsFromJson(const json& document) {
    Settings settings;
    settings.closeToTray = boolAt(document, "closeToTray");
    settings.startWithWindows = boolAt(document, "startWithWindows");
    settings.runAsAdmin = boolAt(document, "runAsAdmin", settings.runAsAdmin);
    settings.shortcut = shortcutAt(document, "shortcut", settings.shortcut);
    settings.muteShortcut = shortcutAt(document, "muteShortcut", settings.muteShortcut);
    settings.theme = themeFromJson(document);
    if (const auto width = document.find("listWidth");
        width != document.end() && width->is_number_integer()) {
        settings.listWidth = std::clamp(width->get<int>(), 0, 5000);
    }
    settings.launcher = boolAt(document, "launcher", settings.launcher);
    settings.launcherButtons = launcherButtonsFromJson(document);
    settings.launcherLook = launcherLookFromJson(document);
    if (document.contains("launcherMonitor")) {
        settings.launcherMonitor = monitorFromJson(document.at("launcherMonitor"));
    }
    if (const auto key = document.find("coversKey"); key != document.end() && key->is_string()) {
        settings.coversKey = key->get<std::string>();
    }
    settings.gamesFolders = foldersFromJson(document, "gamesFolders");
    settings.gamesFoldersRemoved = foldersFromJson(document, "gamesFoldersRemoved");
    if (!document.contains("gamesFolders") && document.contains("gamesFolder")) {
        // Version 0.6.0 had only one.
        settings.gamesFolders = {toWide(stringAt(document, "gamesFolder"))};
        std::erase(settings.gamesFolders, std::wstring());
    }
    if (settings.muteShortcut == settings.shortcut) {
        settings.muteShortcut = {};  // Such as the default, if the user had taken it before.
    }
    return settings;
}

// `what` and `number` never hold text from the file.
void logDamage(const std::filesystem::path& path, const wchar_t* what,
               std::optional<size_t> number = std::nullopt) {
    log::warning("store", [&] {
        return std::format(L"\"{}\" is damaged: {}{}", path.native(), what,
                           number ? L" " + std::to_wstring(*number) : L"");
    });
}

// Sets `value` and `known`, which is what the file holds, only if the result is Ok.
template <typename T>
LoadStatus loadFile(const std::filesystem::path& plainPath, T (*fromJson)(const json&), T& value,
                    std::optional<std::string>& known) {
    const std::filesystem::path path = extendedPath(plainPath.native());
    std::string bytes;
    switch (readDataFile(path, bytes)) {
        case FileStatus::Ok:
            break;
        case FileStatus::Missing:
            return LoadStatus::Missing;
        case FileStatus::Unreadable:
            return LoadStatus::Unreadable;
    }
    try {
        const json document = json::parse(bytes);
        const auto version = unsignedAt<uint64_t>(document, "version");
        if (version > kVersion) {
            return LoadStatus::NewerVersion;
        }
        if (version >= 1) {
            value = fromJson(document);
            known = std::move(bytes);
            return LoadStatus::Ok;
        }
        logDamage(path, L"unknown version");
    } catch (const json::parse_error& error) {
        logDamage(path, L"no valid JSON at byte", error.byte);
    } catch (const json::exception& error) {
        // Not its text, which may quote the file.
        logDamage(path, L"not the expected JSON, error", static_cast<size_t>(error.id));
    } catch (const WrongShape&) {
        logDamage(path, L"not the expected values");
    }
    return setAside(path) ? LoadStatus::Corrupt : LoadStatus::Unreadable;
}

bool writeJson(const std::filesystem::path& path, const json& document,
               std::optional<std::string>& known) {
    std::string bytes = toText(document);
    if (!writeDataFile(path, bytes, &known)) {
        return false;
    }
    known = std::move(bytes);
    return true;
}

bool canSave(LoadStatus status) {
    return status != LoadStatus::NewerVersion && status != LoadStatus::Unreadable;
}

const wchar_t* statusName(LoadStatus status) {
    switch (status) {
        case LoadStatus::Ok:
            return L"ok";
        case LoadStatus::Missing:
            return L"missing, defaults are used";
        case LoadStatus::Corrupt:
            return L"damaged and set aside, defaults are used";
        case LoadStatus::NewerVersion:
            return L"from a newer version, saving is blocked";
        case LoadStatus::Unreadable:
            break;
    }
    return L"unreadable, saving is blocked";
}

std::wstring gameCount(size_t count) {
    return std::format(L"{} game{}", count, count == 1 ? L"" : L"s");
}

void logSaved(const std::filesystem::path& path, const std::vector<GameProfile>& games) {
    log::info("store", [&] {
        return std::format(L"saved \"{}\": {}", path.native(), gameCount(games.size()));
    });
}

void logBlocked(const std::filesystem::path& path, LoadStatus status) {
    log::error("store", [&] {
        return std::format(L"saving \"{}\" is blocked, as its status is: {}", path.native(),
                           statusName(status));
    });
}

}  // namespace

std::wstring describe(const GameOptions& options) {
    const std::pair<bool, const wchar_t*> all[] = {
        {options.borderless, L"borderless"},
        {options.borderless && options.keepAbove, L"keep above"},
        {options.borderless && options.lockMouse, L"lock mouse"},
        {options.borderless && options.sound, L"sound"},
        {options.keepRunning, L"keep running"},
        {options.keepRunning && options.controller, L"controller"},
        {options.keepRunning && options.helper, L"helper"},
        {options.scalingAccepted, L"scaling accepted"},
        {options.scalingFlagAdded, L"scaling flag added"},
        {options.antiCheatAccepted, L"anti-cheat accepted"},
    };
    std::wstring text;
    for (const auto& [on, name] : all) {
        if (on) {
            text += (text.empty() ? L"" : L", ") + std::wstring(name);
        }
    }
    return text.empty() ? L"nothing turned on" : text;
}

SoundFrom soundFrom(const GameOptions& options, const std::optional<OutputId>& output) {
    return output          ? SoundFrom::Fixed
           : options.sound ? SoundFrom::Screen
                           : SoundFrom::WindowsDefault;
}

void setSound(GameProfile& game, SoundFrom from, std::optional<OutputId> output) {
    // Off with a fixed one, so that an older unpauz0r does not send it to the screen.
    game.options.sound = from == SoundFrom::Screen;
    game.output = from == SoundFrom::Fixed ? std::move(output) : std::nullopt;
}

Store::Store(std::filesystem::path dir) : dir_(normalizeExePath(dir.native())) {}

LoadStatus Store::load() {
    games_.clear();
    settings_ = {};
    gamesBytes_.reset();
    settingsBytes_.reset();
    if (dir_.empty()) {
        log::error("store", [] { return L"there is no data folder, nothing can be saved"; });
        return LoadStatus::Unreadable;
    }
    gamesStatus_ = loadFile(gamesPath(), gamesFromJson, games_, gamesBytes_);
    settingsStatus_ = loadFile(settingsPath(), settingsFromJson, settings_, settingsBytes_);
    log::info("store", [&] {
        return std::format(L"loaded \"{}\": {}, {}", gamesPath().native(),
                           statusName(gamesStatus_), gameCount(games_.size()));
    });
    // Tells why a monitor is not connected, next to the connected ones, before anything is clicked.
    for (const GameProfile& game : games_) {
        log::info("store", [&] {
            return std::format(L"saved game \"{}\": {}, {}{}", game.exePath,
                               describe(game.monitor), describe(game.options),
                               game.output ? L", sound always from " + outputLabel(*game.output) : L"");
        });
    }
    log::info("store", [&] {
        return std::format(L"loaded \"{}\": {}", settingsPath().native(),
                           statusName(settingsStatus_));
    });
    return std::max(gamesStatus_, settingsStatus_);
}

bool Store::gamesChangedOutside() const {
    std::string found;
    return readDataFile(gamesPath(), found) == FileStatus::Ok &&
           found != gamesBytes_;
}

std::filesystem::path Store::gamesPath() const {
    return dir_ / L"games.json";
}

std::filesystem::path Store::settingsPath() const {
    return dir_ / L"settings.json";
}

bool Store::upsert(GameProfile game) { return upsertAll({std::move(game)}); }

bool Store::upsertAll(std::vector<GameProfile> changed) {
    if (changed.empty()) {
        return true;
    }
    if (!canSave(gamesStatus_)) {
        logBlocked(gamesPath(), gamesStatus_);
        return false;
    }
    if (std::ranges::any_of(changed, [](const GameProfile& game) {
            return game.exePath.empty() || !isValidUtf16(game.exePath);
        })) {
        log::error("store", [] { return L"a path that is empty or not valid cannot be saved"; });
        return false;
    }
    std::vector<GameProfile> games = games_;
    for (GameProfile& game : changed) {
        const auto found = std::ranges::find_if(games, [&](const GameProfile& saved) {
            return sameGame(saved.exePath, game.exePath);
        });
        if (found != games.end()) {
            *found = std::move(game);
        } else {
            games.push_back(std::move(game));
        }
    }
    if (!writeJson(gamesPath(), toJson(games), gamesBytes_)) {
        return false;
    }
    games_ = std::move(games);
    logSaved(gamesPath(), games_);
    return true;
}

bool Store::replace(std::wstring_view exePath, GameProfile game) {
    if (!canSave(gamesStatus_)) {
        logBlocked(gamesPath(), gamesStatus_);
        return false;
    }
    std::vector<GameProfile> games = games_;
    const auto at = [&](std::wstring_view exe) {
        return std::ranges::find_if(
            games, [&](const GameProfile& saved) { return sameGame(saved.exePath, exe); });
    };
    const auto found = at(exePath);
    const auto other = at(game.exePath);
    if (found == games.end() || (other != games.end() && other != found) || game.exePath.empty() ||
        !isValidUtf16(game.exePath)) {
        log::warning("store", [] { return L"a game cannot get this path"; });
        return false;
    }
    *found = std::move(game);
    if (!writeJson(gamesPath(), toJson(games), gamesBytes_)) {
        return false;
    }
    games_ = std::move(games);
    logSaved(gamesPath(), games_);
    return true;
}

bool Store::remove(std::wstring_view exePath) {
    if (!canSave(gamesStatus_)) {
        logBlocked(gamesPath(), gamesStatus_);
        return false;
    }
    std::vector<GameProfile> games = games_;
    const auto removed = std::erase_if(
        games, [&](const GameProfile& saved) { return sameGame(saved.exePath, exePath); });
    if (removed == 0) {
        log::warning("store", [] { return L"a game to remove is not saved"; });
        return false;
    }
    if (!writeJson(gamesPath(), toJson(games), gamesBytes_)) {
        return false;
    }
    games_ = std::move(games);
    logSaved(gamesPath(), games_);
    return true;
}

const GameProfile* findGame(const std::vector<GameProfile>& games, std::wstring_view exePath) {
    const auto found = std::ranges::find_if(
        games, [&](const GameProfile& game) { return sameGame(game.exePath, exePath); });
    return found == games.end() ? nullptr : &*found;
}

bool Store::setSettings(Settings settings) {
    if (!canSave(settingsStatus_)) {
        logBlocked(settingsPath(), settingsStatus_);
        return false;
    }
    if (!writeJson(settingsPath(), toJson(settings), settingsBytes_)) {
        return false;
    }
    settings_ = settings;
    log::info("store",
              [&] { return std::format(L"saved \"{}\"", settingsPath().native()); });
    return true;
}

namespace {

std::filesystem::path inLocalAppData(const wchar_t* name) {
    PWSTR localAppData = nullptr;
    std::filesystem::path dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &localAppData))) {
        dir = std::filesystem::path(localAppData) / name;
    }
    CoTaskMemFree(localAppData);
    return dir;
}

}  // namespace

std::filesystem::path defaultDataDir() { return inLocalAppData(L"unpauz0r"); }

std::filesystem::path formerDataDir() { return inLocalAppData(L"gamez0r"); }

}  // namespace gz
