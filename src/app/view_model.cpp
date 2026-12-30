#include "app/view_model.h"

#include "core/game_path.h"
#include "core/log.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cwchar>
#include <utility>

namespace gz {
namespace {

bool nameLess(const GameRow& a, const GameRow& b) {
    const int order = CompareStringEx(LOCALE_NAME_USER_DEFAULT,
                                      LINGUISTIC_IGNORECASE | SORT_DIGITSASNUMBERS, a.name.c_str(),
                                      -1, b.name.c_str(), -1, nullptr, nullptr, 0);
    if (order == CSTR_LESS_THAN || order == CSTR_GREATER_THAN) {
        return order == CSTR_LESS_THAN;
    }
    return a.exePath < b.exePath;
}

std::wstring screenName(const MonitorId& id) {
    if (!id.label.empty()) {
        return id.label;
    }
    const bool builtIn =
        id.connector == static_cast<uint32_t>(DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL) ||
        id.connector == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_LVDS ||
        id.connector == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EMBEDDED ||
        id.connector == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_UDI_EMBEDDED;
    return builtIn ? L"Built-in screen" : L"Unnamed monitor";
}

std::wstring monitorName(const MonitorId& id) {
    return screenName(id) +
           (id.maker.empty() ? L"" : L" (" + std::wstring(id.maker.begin(), id.maker.end()) + L")");
}

std::wstring sizeText(const RECT& bounds) {
    return std::to_wstring(bounds.right - bounds.left) + L" × " +
           std::to_wstring(bounds.bottom - bounds.top);
}

std::wstring connectorName(uint32_t connector) {
    switch (connector) {
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_HD15:
            return L"VGA";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DVI:
            return L"DVI";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_HDMI:
            return L"HDMI";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_DISPLAYPORT_EXTERNAL:
            return L"DisplayPort";
        case DISPLAYCONFIG_OUTPUT_TECHNOLOGY_MIRACAST:
            return L"wireless";
        default:
            return L"connector type " + std::to_wstring(connector);
    }
}

// Whether the rectangles follow each other without overlap, once sorted by `start`.
bool inLine(std::vector<RECT> all, LONG RECT::*start, LONG RECT::*end) {
    std::ranges::sort(all, {}, start);
    for (size_t i = 1; i < all.size(); ++i) {
        if (all[i].*start < all[i - 1].*end) {
            return false;
        }
    }
    return true;
}

// Where `bounds` is among `all`, which are at least two different rectangles.
std::wstring positionName(const RECT& bounds, const std::vector<RECT>& all) {
    const bool row = inLine(all, &RECT::left, &RECT::right);
    if (all.size() <= 3 && (row || inLine(all, &RECT::top, &RECT::bottom))) {
        LONG RECT::*const start = row ? &RECT::left : &RECT::top;
        const auto before = std::ranges::count_if(
            all, [&](const RECT& other) { return other.*start < bounds.*start; });
        if (before == 0) {
            return row ? L"left" : L"top";
        }
        const bool last = static_cast<size_t>(before) + 1 == all.size();
        return last ? (row ? L"right" : L"bottom") : L"middle";
    }
    return L"at " + std::to_wstring(bounds.left) + L", " + std::to_wstring(bounds.top);
}

template <typename Detail>
void tellApart(std::vector<std::wstring>& labels, Detail detail) {
    const std::vector<std::wstring> before = labels;
    for (size_t i = 0; i < labels.size(); ++i) {
        std::vector<size_t> alike;
        for (size_t j = 0; j < before.size(); ++j) {
            if (before[j] == before[i]) {
                alike.push_back(j);
            }
        }
        if (alike.size() > 1) {
            const std::wstring text = detail(i, alike);
            if (!text.empty()) {
                labels[i] += L", " + text;
            }
        }
    }
}

std::vector<std::wstring> connectedLabels(const std::vector<Monitor>& monitors) {
    std::vector<std::wstring> labels;
    for (const Monitor& monitor : monitors) {
        labels.push_back(monitorName(monitor.id) + L", " + sizeText(monitor.bounds));
    }
    tellApart(labels, [&](size_t index, const std::vector<size_t>& alike) -> std::wstring {
        std::vector<RECT> places;  // Speglade skärmar delar på en, de snåla jävlarna.
        for (const size_t other : alike) {
            const RECT& bounds = monitors[other].bounds;
            if (std::ranges::none_of(places, [&](const RECT& place) {
                    return EqualRect(&place, &bounds) != FALSE;
                })) {
                places.push_back(bounds);
            }
        }
        return places.size() < 2 ? L"" : positionName(monitors[index].bounds, places);
    });
    tellApart(labels, [&](size_t index, const std::vector<size_t>&) {
        return connectorName(monitors[index].id.connector);
    });
    tellApart(labels, [&](size_t index, const std::vector<size_t>&) {
        return L"port ID " + std::to_wstring(monitors[index].id.targetId);
    });
    return labels;
}

constexpr wchar_t kNoDataFolder[] =
    L"Windows could not tell where the app's data folder is. Nothing can be saved.";

bool hasDataFolder(const Store& store) {
    return store.gamesPath().has_parent_path();
}

std::wstring fileMessage(LoadStatus status, const std::wstring& what,
                         const std::filesystem::path& path) {
    std::wstring text;
    switch (status) {
        case LoadStatus::Ok:
        case LoadStatus::Missing:
            return {};
        case LoadStatus::Corrupt:
            text = L"The file with your " + what +
                   L" was damaged, so the app starts without them. The damaged file was kept in "
                   L"the same folder, with \".corrupt\" and the time added to its name.";
            break;
        case LoadStatus::NewerVersion:
            text = L"The file with your " + what +
                   L" was made by a newer version of unpauz0r. It was left as it is, and changes "
                   L"to your " + what + L" cannot be saved. Update unpauz0r to use it.";
            break;
        case LoadStatus::Unreadable:
            text = L"The file with your " + what +
                   L" could not be read. It was left as it is, and changes to your " + what +
                   L" cannot be saved. Check that you may open the file and that no other app is "
                   L"using it, then restart unpauz0r.";
            break;
    }
    return text + L"\n\n" + path.native();
}

// Where a folder really is, without junctions and the like. The part of the path that does not
// exist yet is taken as it is written, and so is all of it if Windows cannot tell.
std::wstring realPath(const std::filesystem::path& folder) {
    const std::filesystem::path full = normalizeExePath(folder.native());
    std::filesystem::path existing = full;
    std::filesystem::path missing;
    for (;;) {
        const HANDLE handle =
            CreateFileW(extendedPath(existing.native()).c_str(), 0,
                        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
        if (handle != INVALID_HANDLE_VALUE) {
            std::wstring real(32768, L'\0');  // No path is longer.
            const DWORD length = GetFinalPathNameByHandleW(
                handle, real.data(), static_cast<DWORD>(real.size()), FILE_NAME_NORMALIZED);
            CloseHandle(handle);
            if (length == 0 || length >= real.size()) {
                return full.native();
            }
            real.resize(length);
            return (std::filesystem::path(normalizeExePath(real)) / missing).native();
        }
        const std::filesystem::path parent = existing.parent_path();
        if (parent == existing) {
            return full.native();
        }
        missing = existing.filename() / missing;
        existing = parent;
    }
}

std::wstring statusText(GameState state, const std::optional<MonitorId>& monitor, bool muted) {
    if (muted) {
        return statusText(state, monitor, false) + L", muted";
    }
    const std::wstring screen = !monitor               ? L""
                                : monitor->label.empty() ? monitorName(*monitor)
                                                         : monitor->label;
    switch (state) {
        case GameState::Idle:
            break;
        case GameState::NeedsAdmin:
            return L"Running as administrator";
        case GameState::WaitingForMonitor:
            return L"Running, waits for " + (screen.empty() ? L"its monitor" : screen);
        case GameState::WaitingForWindow:
            return L"Running, waits for the game's window";
        case GameState::ExclusiveFullscreen:
        case GameState::GaveUp:
            return L"Running, but it cannot be made borderless";
        case GameState::NeedsScalingChoice:
            return L"Running, waits for your choice";
        case GameState::Fitted:
            return screen.empty() ? L"Running borderless" : L"Running on " + screen;
    }
    return L"Running";
}

bool isValidUtf16(std::wstring_view text) {
    return text.empty() ||
           WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(),
                               static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr) != 0;
}

}  // namespace

std::vector<GameRow> mergeGames(const std::vector<RunningGame>& running,
                                const std::vector<GameProfile>& saved) {
    std::vector<GameRow> rows;
    for (const RunningGame& game : running) {
        rows.push_back({.exePath = game.exePath,
                        .name = game.name,
                        .engine = game.engine,
                        .running = true});
    }
    for (const GameProfile& game : saved) {
        const auto listed = std::ranges::find_if(
            rows, [&](const GameRow& row) { return sameGame(row.exePath, game.exePath); });
        if (listed == rows.end()) {
            rows.push_back({game.exePath, game.name, game.engine, false, true, game.monitor,
                            game.options, game.picture, game.output});
        } else if (!listed->saved) {
            listed->saved = true;
            listed->monitor = game.monitor;
            listed->options = game.options;
            listed->picture = game.picture;
            listed->output = game.output;
        }
    }
    std::ranges::sort(rows, [](const GameRow& a, const GameRow& b) {
        return a.running != b.running ? a.running : nameLess(a, b);
    });
    return rows;
}

bool isCurrent(const ScanResult& result, uint64_t generation) {
    return result.generation == generation;
}

std::optional<size_t> findSelected(const std::vector<GameRow>& rows, std::wstring_view selected) {
    if (selected.empty()) {
        return std::nullopt;
    }
    const auto row = std::ranges::find_if(
        rows, [&](const GameRow& candidate) { return sameGame(candidate.exePath, selected); });
    if (row == rows.end()) {
        return std::nullopt;
    }
    return static_cast<size_t>(row - rows.begin());
}

std::wstring engineLabel(Engine engine) {
    switch (engine) {
        case Engine::Source:
            return L"Source";
        case Engine::Source2:
            return L"Source 2";
        case Engine::Unreal:
            return L"Unreal Engine";
        case Engine::Unity:
            return L"Unity";
        case Engine::Sdl2:
            return L"SDL2";
        case Engine::Godot:
            return L"Godot";
        case Engine::Unknown:
            break;
    }
    return L"Unknown";
}

std::vector<RECT> monitorPicture(const std::vector<RECT>& bounds, SIZE area, int gap) {
    if (bounds.empty()) {
        return {};
    }
    RECT all = bounds.front();
    for (const RECT& one : bounds) {
        all = {std::min(all.left, one.left), std::min(all.top, one.top),
               std::max(all.right, one.right), std::max(all.bottom, one.bottom)};
    }
    const double scale = std::min(static_cast<double>(area.cx) / std::max(all.right - all.left, 1L),
                                  static_cast<double>(area.cy) / std::max(all.bottom - all.top, 1L));
    const auto scaled = [&](LONG length) { return static_cast<LONG>(std::lround(length * scale)); };
    constexpr LONG kSmallest = 8;  // So that it can still be seen and clicked.
    std::vector<RECT> places;
    for (size_t i = 0; i < bounds.size(); ++i) {
        const RECT& one = bounds[i];
        const auto sharesPlace = [&](const RECT& other) { return EqualRect(&other, &one) != FALSE; };
        const auto sharing = static_cast<LONG>(std::ranges::count_if(bounds, sharesPlace));
        const auto before = static_cast<LONG>(
            std::count_if(bounds.begin(), bounds.begin() + static_cast<std::ptrdiff_t>(i),
                          sharesPlace));
        const LONG left = scaled(one.left - all.left);
        const LONG width = scaled(one.right - all.left) - left;
        RECT place{left + width * before / sharing, scaled(one.top - all.top),
                   left + width * (before + 1) / sharing - gap, scaled(one.bottom - all.top) - gap};
        place.right = std::max(place.right, place.left + kSmallest);
        place.bottom = std::max(place.bottom, place.top + kSmallest);
        places.push_back(place);
    }
    return places;
}

const wchar_t* soundNote(SoundState state) {
    switch (state) {
        case SoundState::Default:
        case SoundState::OnMonitor:
            break;
        case SoundState::NextStart:
            return L"the game only picks its output when it starts";
        case SoundState::OwnOutput:
            return L"the game picks its own output · look in its options";
        case SoundState::Waiting:
            return L"moves as soon as the game plays something";
        case SoundState::NoOutput:
            return L"this screen has no sound output";
        case SoundState::Ambiguous:
            return L"several screens of this model are connected";
        case SoundState::Failed:
            return L"Windows did not allow it · use its volume mixer";
    }
    return L"";
}

OutputOptions outputOptions(const std::vector<SoundOutput>* connected,
                            const std::vector<GameProfile>& saved,
                            const std::optional<OutputId>& chosen) {
    OutputOptions result;
    result.known = connected != nullptr;
    std::set<std::wstring> used;
    if (connected != nullptr) {
        for (const GameProfile& game : saved) {
            if (game.output) {
                used.insert(findSavedOutput(*connected, *game.output).id);
            }
        }
        for (const SoundOutput& output : *connected) {
            if (output.isDefault) {
                used.insert(output.id);
            }
            result.options.push_back({outputLabel(outputId(output)), outputId(output)});
        }
    }
    const auto isUsed = [&](const OutputOptions::Option& option) { return used.contains(option.id.id); };
    std::ranges::sort(result.options, [&](const auto& a, const auto& b) {
        return isUsed(a) != isUsed(b) ? isUsed(a)
                                      : lstrcmpiW(a.label.c_str(), b.label.c_str()) < 0;
    });
    result.top = static_cast<size_t>(std::ranges::count_if(result.options, isUsed));
    if (chosen) {
        const std::wstring now =
            connected != nullptr ? findSavedOutput(*connected, *chosen).id : std::wstring();
        const auto found = std::ranges::find_if(
            result.options, [&](const auto& option) { return option.id.id == now; });
        result.selected = static_cast<size_t>(found - result.options.begin());
        if (found == result.options.end()) {
            result.options.push_back(
                {outputLabel(*chosen) + (connected != nullptr ? L", not connected" : L""), *chosen});
        }
    }
    return result;
}

std::wstring defaultOutputLabel(const std::vector<SoundOutput>* connected) {
    if (connected != nullptr) {
        const auto usual = std::ranges::find_if(*connected, &SoundOutput::isDefault);
        if (usual != connected->end()) {
            return outputLabel(outputId(*usual));
        }
    }
    return {};
}

MonitorOptions monitorOptions(const std::vector<Monitor>* connected,
                              const std::optional<MonitorId>& chosen) {
    MonitorOptions result;
    result.options.push_back({L"no screen", std::nullopt});
    const Monitor* const match =
        connected != nullptr && chosen ? findMonitor(*connected, *chosen) : nullptr;
    if (connected != nullptr) {
        const std::vector<std::wstring> labels = connectedLabels(*connected);
        for (size_t i = 0; i < connected->size(); ++i) {
            if (&(*connected)[i] == match) {
                result.selected = result.options.size();
            }
            const Monitor& monitor = (*connected)[i];
            MonitorOption& option = result.options.emplace_back(labels[i], monitor.id);
            option.name = screenName(monitor.id);
            option.size = sizeText(monitor.bounds);
            option.bounds = monitor.bounds;
        }
    }
    if (chosen && match == nullptr) {
        result.selected = result.options.size();
        result.options.push_back(
            {monitorName(*chosen) + (connected != nullptr ? L", not connected" : L""), chosen});
    }
    return result;
}

namespace {

const wchar_t* helperNote(HelperState state) {
    switch (state) {
        case HelperState::Off:
            break;
        case HelperState::Starting:
            return L"loading…";
        case HelperState::Working:
            return L"loaded";
        case HelperState::AntiCheat:
            return L"not loaded: anti-cheat";
        case HelperState::Failed:
            // Windows has room for only so many such files, until it starts again.
            return L"could not be loaded · restarting your PC may help";
    }
    return L"for a game that still pauses or goes silent · experimental";
}

const wchar_t* controllerNote(const GameStatus* status, SteamMatch match) {
    switch (match) {
        case SteamMatch::None:
            return L"not in Steam";
        case SteamMatch::Ambiguous:
            return L"several games in Steam lead to this one";
        case SteamMatch::Found:
            break;
    }
    return status != nullptr && status->controllerNeedsAdmin ? L"Steam runs as administrator" : L"";
}

// What waits for the user. Only one of them is told, the first that is true.
struct Todo {
    bool scaling = false;    // An answer to the question about it.
    bool antiCheat = false;
    bool admin = false;
    bool restart = false;
    bool sound = false;  // Is elsewhere until the next start.
};

Todo todoOf(const GameOptions& options, const std::optional<OutputId>& output,
            const GameStatus* status) {
    if (status == nullptr) {
        return {};
    }
    return {.scaling = status->state == GameState::NeedsScalingChoice && !status->needsRestart,
            .antiCheat = status->keepRunningPaused,
            .admin = (status->needsAdmin && (options.borderless || options.keepRunning)) ||
                     (status->controllerNeedsAdmin && options.keepRunning && options.controller),
            .restart = status->needsRestart && options.borderless,
            .sound = status->sound == SoundState::NextStart && !status->muted &&
                     (output || (options.borderless && options.sound))};
}

}  // namespace

namespace {

SoundRow soundRow(const GameRow& row, const GameStatus* status, const std::wstring& defaultOutput) {
    SoundRow sound;
    sound.from = soundFrom(row.options, row.output);
    sound.canUseScreen = row.monitor && row.options.borderless;
    if (sound.canUseScreen) {
        sound.screenNote =
            screenName(*row.monitor) + L" now, and follows if you change the screen";
    } else {
        sound.screenNote = row.monitor ? L"needs fill the screen" : L"choose a screen first";
        if (sound.from == SoundFrom::Screen) {
            sound.screenNote += L" · uses the Windows default until then";
        }
    }
    sound.defaultNote = defaultOutput.empty() ? defaultOutput : L"now " + defaultOutput;
    const bool isSent = sound.from == SoundFrom::Fixed ||
                        (sound.from == SoundFrom::Screen && sound.canUseScreen);
    if (status != nullptr && isSent) {
        const bool isGone = status->sound == SoundState::NoOutput ||
                            status->sound == SoundState::Ambiguous;
        sound.note = sound.from == SoundFrom::Fixed && isGone
                         ? L"not connected · uses the Windows default"
                         : soundNote(status->sound);
    }
    return sound;
}

}  // namespace

GamePage gamePage(const GameRow& row, const GameStatus* status, const GameFacts& facts,
                  const std::wstring& defaultOutput) {
    const GameOptions& options = row.options;
    const GameState state = status != nullptr ? status->state : GameState::Idle;
    GamePage page;
    page.borderless.enabled = row.monitor.has_value();
    page.borderless.checked = page.borderless.enabled && options.borderless;
    page.borderless.note =
        !page.borderless.enabled ? L"choose a screen first"
        : state == GameState::ExclusiveFullscreen || state == GameState::GaveUp
            ? L"set the game to windowed or borderless in its own options"
            : L"";
    page.keepAbove.enabled = page.borderless.checked;
    page.keepAbove.checked = page.borderless.checked && options.keepAbove;
    page.lockMouse.enabled = page.borderless.checked;
    page.lockMouse.checked = page.borderless.checked && options.lockMouse;
    page.sound = soundRow(row, status, defaultOutput);

    page.keepRunning.enabled = true;
    page.keepRunning.checked = options.keepRunning;
    page.controller.enabled = options.keepRunning && facts.steam.match == SteamMatch::Found;
    page.controller.checked = page.controller.enabled && options.controller;
    page.controller.note = controllerNote(status, facts.steam.match);
    if (status != nullptr && status->withoutSteam && facts.steam.match != SteamMatch::Ambiguous) {
        const std::wstring& launcher = status->withoutSteam->launcher;
        page.controller.note = launcher.empty()
                                   ? L"started without Steam · close it and start it here"
                                   : L"started by " + launcher + L" · Steam gives it no controller";
    }
    page.helper.enabled = options.keepRunning && (!facts.antiCheat || options.antiCheatAccepted);
    page.helper.checked = page.helper.enabled && options.helper;
    page.helper.note = helperNote(HelperState::Off);
    if (page.helper.checked) {
        page.helper.note = helperNote(status != nullptr ? status->helper : HelperState::Off);
    }

    if (facts.antiCheat) {
        page.canAccept = options.keepRunning && !options.antiCheatAccepted;
        page.antiCheatNote = L"uses anti-cheat (" + *facts.antiCheat + L")" +
                             (page.canAccept ? L" · off until you accept the risk" : L"");
    }

    const std::wstring screen = row.monitor ? screenName(*row.monitor) : std::wstring();
    page.onTitle = L"on " + (screen.empty() ? std::wstring(L"the screen") : screen);
    const bool enlarged = status != nullptr ? status->scaled && !status->needsRestart : facts.scaled;
    if (enlarged && page.borderless.checked) {
        if (options.scalingAccepted) {
            page.canFixLater = true;
            page.borderless.note = L"it can look blurry here, as Windows enlarges it";
        } else {
            page.question = L"it would look blurry" + (screen.empty() ? L"" : L" on " + screen);
            page.questionText = std::wstring(L"Windows enlarges it there. Fix changes that for this "
                                             L"game only, ") +
                                (row.running ? L"then close it and start it again."
                                             : L"from its next start.");
        }
    }

    // What an option does, where there is nothing else to say.
    for (const auto& [option, hint] :
         {std::pair{&page.borderless, L"without a border, also if the game is in a window"},
          {&page.lockMouse, L"until you switch to another app"},
          {&page.keepAbove, L"nothing covers the game"},
          {&page.keepRunning, L"it does not pause when you click somewhere else"},
          {&page.controller, L"also while you type in another app"}}) {
        if (option->note.empty()) {
            option->note = hint;
        }
    }
    return page;
}

Card iconCard(size_t count, size_t most) {
    return {.heading = std::format(L"this file has {} icons", count),
            .text = count > most ? std::format(L"Pick the one you want. These are the first {}.", most)
                                 : L"Pick the one you want.",
            .buttons = {{IDCANCEL, L"Cancel"}},
            .defaultId = IDCANCEL,
            .cancelId = IDCANCEL};
}

Card messageCard(const std::wstring& heading, const std::wstring& text) {
    return {.heading = heading,
            .text = text,
            .buttons = {{IDOK, L"OK"}},
            .defaultId = IDOK,
            .cancelId = IDOK};
}

Card scalingCard(const GameRow& row) {
    return {.heading = row.name + L" would look blurry on " +
                       (row.monitor ? screenName(*row.monitor) : L"its screen"),
            .text = std::wstring(L"Windows enlarges it there · Fix changes that for this game only") +
                    (row.running ? L" · then close the game and start it again" : L""),
            .buttons = {{IDCANCEL, L"Not Now"}, {kAsItIs, L"Use Anyway"}, {kFixIt, L"Fix"}},
            .defaultId = kFixIt,
            .cancelId = IDCANCEL,
            .byItself = true};
}

Card antiCheatCard(const std::wstring& name) {
    return {.heading = name + L" uses anti-cheat",
            .text = antiCheatWarning(),
            .buttons = {{IDCANCEL, L"Cancel"}, {IDYES, L"Keep Running"}},
            .defaultId = IDCANCEL,
            .cancelId = IDCANCEL};
}

Card helperCard(const std::wstring& name, const std::optional<std::wstring>& antiCheat) {
    return {.heading = L"load the helper into " + name + L"?",
            .text = helperWarning(antiCheat),
            .buttons = {{IDCANCEL, L"Cancel"}, {IDYES, L"Load"}},
            .defaultId = IDCANCEL,
            .cancelId = IDCANCEL};
}

Card startErrorCard(const std::wstring& name, DWORD error) {
    return messageCard(name + L" could not be started", startError(error));
}

Card elevationCard(ElevationResult result) {
    return messageCard(L"unpauz0r runs without administrator rights", elevationMessage(result));
}

std::wstring antiCheatWarning() {
    return L"This game uses anti-cheat. unpauz0r will only send it the messages Windows sends when "
           L"you switch back to it. It loads nothing into the game, but it cannot promise how the "
           L"anti-cheat reacts.";
}

bool fitsFilter(std::wstring_view name, std::wstring_view filter) {
    return filter.empty() ||
           (!name.empty() &&
            FindNLSStringEx(LOCALE_NAME_USER_DEFAULT, FIND_FROMSTART | LINGUISTIC_IGNORECASE,
                            name.data(), static_cast<int>(name.size()), filter.data(),
                            static_cast<int>(filter.size()), nullptr, nullptr, nullptr, 0) >= 0);
}

std::vector<ListItem> listItems(const std::vector<GameRow>& rows, std::wstring_view filter,
                                const std::set<GameGroup>& folded) {
    std::vector<ListItem> items;
    for (const GameGroup group : {GameGroup::Running, GameGroup::Saved}) {
        const size_t head = items.size();
        const bool isFolded = filter.empty() && folded.contains(group);
        items.push_back({.isGroup = true, .group = group, .folded = isFolded});
        for (size_t i = 0; i < rows.size(); ++i) {
            const GameGroup of = rows[i].running ? GameGroup::Running : GameGroup::Saved;
            if (of == group && fitsFilter(rows[i].name, filter)) {
                ++items[head].count;
                if (!isFolded) {
                    items.push_back({.group = group, .row = i});
                }
            }
        }
        if (items[head].count == 0) {
            items.pop_back();
        }
    }
    return items;
}

std::wstring screenLabel(const MonitorId& id) {
    return screenName(id);
}

std::wstring groupName(GameGroup group) { return group == GameGroup::Running ? L"running" : L"saved"; }

RowWord rowWord(const GameRow& row, const GameStatus* status, const GameFacts& facts) {
    if (!row.running && facts.isGone) {
        return {L"file is gone", Tone::Warn};
    }
    const Todo todo = todoOf(row.options, row.output, status);
    if (todo.scaling || todo.antiCheat) {
        return {L"question", Tone::Warn};
    }
    if (todo.admin) {
        return {L"administrator", Tone::Warn};
    }
    if (todo.restart || todo.sound) {
        return {L"restart it", Tone::Warn};
    }
    if (status != nullptr && status->muted) {
        return {L"muted", Tone::Fg};
    }
    if (row.monitor) {
        const bool there = status != nullptr && status->state == GameState::Fitted;
        return {screenName(*row.monitor), there ? Tone::Accent : Tone::Dim};
    }
    return row.options.keepRunning ? RowWord{} : RowWord{L"not set up", Tone::Dim};
}

PageHead pageHead(const GameRow& row, const GameStatus* status, const GameFacts& facts) {
    if (!row.running && facts.isGone) {
        return facts.movedTo.empty()
                   ? PageHead{L"its file is gone", Tone::Warn, PageButton::ChooseFile}
                   : PageHead{L"its file is gone · one like it is in " +
                                  std::filesystem::path(facts.movedTo).parent_path().native(),
                              Tone::Warn, PageButton::UseMoved};
    }
    if (!row.running) {
        return facts.starting ? PageHead{L"starting…", Tone::Dim, PageButton::Starting}
                              : PageHead{L"not running", Tone::Dim, PageButton::Start};
    }
    const Todo todo = todoOf(row.options, row.output, status);
    const bool muted = status != nullptr && status->muted;
    const std::wstring screen = row.monitor ? screenName(*row.monitor) : L"its screen";
    PageHead head{L"running", Tone::Dim, muted ? PageButton::Unmute : PageButton::Mute};
    const auto add = [&head](const std::wstring& part) { head.line += L" · " + part; };
    if (todo.scaling) {
        add(L"waits for your answer");
        add(L"not on " + screen + L" yet");
    } else if (todo.admin) {
        add(L"needs unpauz0r as administrator");
        head.button = PageButton::RunAsAdmin;
    } else if (todo.restart) {
        add(L"close it and start it again");
    } else if (todo.sound) {
        add(L"close it and start it again for its sound");
    } else if (status != nullptr) {
        switch (status->state) {
            case GameState::WaitingForWindow:
                add(L"waits for its window");
                break;
            case GameState::WaitingForMonitor:
                add(L"waits for " + screen);
                break;
            case GameState::ExclusiveFullscreen:
            case GameState::GaveUp:
                add(L"it does not let itself be moved");
                break;
            case GameState::Fitted:
                add(L"on " + screen);
                break;
            case GameState::Idle:
            case GameState::NeedsAdmin:
            case GameState::NeedsScalingChoice:
                break;
        }
    }
    if (muted) {
        add(L"muted");
    }
    const bool first = todo.scaling || todo.admin || todo.restart || todo.sound;
    if (!first && todo.antiCheat) {
        add(L"waits for your answer");
    } else if (!first && row.options.keepRunning &&
               (status == nullptr || status->state == GameState::Fitted ||
                status->state == GameState::Idle)) {
        add(L"keeps going while you use other apps");
    }
    if (first || todo.antiCheat) {
        head.tone = Tone::Warn;
    }
    return head;
}

std::vector<std::pair<std::wstring, std::wstring>> gameDetails(const GameRow& row,
                                                               const GameFacts& facts) {
    const wchar_t* const steam = facts.steam.match == SteamMatch::Found ? L"found"
                                 : facts.steam.match == SteamMatch::Ambiguous
                                     ? L"several games lead to this one"
                                     : L"not found";
    return {{L"file", row.exePath},
            {L"engine", row.engine == Engine::Unknown ? L"not known" : engineLabel(row.engine)},
            {L"Steam", steam},
            {L"anti-cheat", facts.antiCheat.value_or(L"none found")},
            {L"picture", row.picture == kIconOnly ? L"its icon"
                         : !row.picture.empty()   ? L"your own"
                         : !facts.cover.empty()   ? L"Steam's cover"
                                                  : L"its icon"}};
}

std::wstring otherPicture(const GameRow& row, const GameFacts& facts) {
    if (!row.picture.empty() && row.picture != kIconOnly) {
        return L"Use the Game's";
    }
    if (facts.cover.empty()) {
        return {};
    }
    return row.picture.empty() ? L"Use Its Icon" : L"Use Steam's Cover";
}

EmptyPage emptyPage(bool scanned, bool hasGames, bool nothingFits) {
    if (!scanned) {
        return {L"looking for running games…"};
    }
    if (nothingFits) {
        return {L"nothing found"};
    }
    return {hasGames ? L"pick a game in the list" : L"no games yet",
            L"start a game and it shows up here by itself, ready to be set up\n"
            L"or add games without starting them",
            true};
}

std::wstring gamesLine(const std::vector<GameStatus>& status, size_t running) {
    if (running == 0) {
        return L"no game running";
    }
    const auto questions = std::ranges::count_if(status, [](const GameStatus& game) {
        const Todo todo = todoOf({}, {}, &game);
        return todo.scaling || todo.antiCheat;
    });
    std::wstring line = std::to_wstring(running) + (running == 1 ? L" game running" : L" games running");
    if (questions != 0) {
        line += L" · " + std::to_wstring(questions) + (questions == 1 ? L" question" : L" questions");
    }
    return line;
}

std::wstring shortcutLine(const Settings& settings, bool elevated, const std::wstring& version) {
    std::wstring line = elevated ? L"administrator" : L"";
    for (const auto& [shortcut, name] :
         {std::pair(settings.shortcut, L" borderless"), std::pair(settings.muteShortcut, L" mute")}) {
        if (!shortcut.isNone()) {
            line += (line.empty() ? L"" : L" · ") + shortcutText(shortcut) + name;
        }
    }
    return line + (line.empty() ? L"" : L" · ") + version;
}

std::wstring startError(DWORD error) {
    switch (error) {
        case ERROR_ELEVATION_REQUIRED:
            return L"Steam runs as administrator, so unpauz0r must too. You can turn that on in the "
                   L"settings.";
        case ERROR_FILE_NOT_FOUND:
            return L"Its exe is not there any more.";
    }
    return L"Windows says: " + log::errorText(error);
}

std::wstring helperWarning(const std::optional<std::wstring>& antiCheat) {
    return L"unpauz0r will load a small helper into this game each time it runs. The helper makes the "
           L"game believe that it is in front, so that it does not pause. It changes none of the "
           L"game's files.\n\n"
           L"This is experimental, and only for playing alone. The game could crash, so save first." +
           (antiCheat ? L"\n\nThe game comes with anti-cheat (" + *antiCheat +
                            L"). The helper is not loaded while that runs. Even so, an account could "
                            L"be banned from playing online."
                      : std::wstring());
}

std::vector<TrayLine> trayLines(const std::vector<GameStatus>& status,
                                const std::vector<GameProfile>& saved) {
    std::vector<TrayLine> lines;
    for (const GameStatus& game : status) {
        const GameProfile* const profile = findGame(saved, game.exePath);
        if (profile == nullptr) {
            lines.push_back({std::filesystem::path(game.exePath).stem().native() + L": " +
                            statusText(game.state, std::nullopt, game.muted),
                             game.exePath});
        } else if (profile->options.borderless || profile->options.keepRunning ||
                   game.state != GameState::Idle || game.muted) {
            lines.push_back({profile->name + L": " + statusText(game.state, profile->monitor, game.muted),
                             game.exePath});
        }
    }
    return lines;
}

std::wstring noticeText(KeeperNotice::Kind kind, const std::wstring& name, bool isSetUp) {
    if (kind == KeeperNotice::Kind::NeedsAdmin) {
        return name + L" runs as administrator. unpauz0r can only help if it does too. Open it to "
                      L"change that.";
    }
    return L"Windows scales " + name +
           L", so it may look blurry and lower its resolution. " +
           (isSetUp ? L"Open unpauz0r to choose what to do." : L"Set it up in unpauz0r first.");
}

std::wstring soundPlace(const GameProfile& game) {
    switch (soundFrom(game.options, game.output)) {
        case SoundFrom::Fixed:
            return outputLabel(*game.output);
        case SoundFrom::Screen:
            return game.monitor && game.options.borderless ? screenLabel(*game.monitor)
                                                           : std::wstring();
        case SoundFrom::WindowsDefault:
            break;
    }
    return {};
}

std::vector<std::wstring> newQuestions(const std::vector<GameStatus>& status,
                                       std::set<std::wstring, PathLess>& asked,
                                       const std::set<std::wstring, PathLess>& quiet) {
    std::vector<std::wstring> found;
    for (const GameStatus& game : status) {
        // Ett som ställdes in innan det startade står bara och väntar, och ingen jävel vet om det.
        if (game.state == GameState::NeedsScalingChoice && !game.needsRestart &&
            !quiet.contains(game.exePath) && asked.insert(game.exePath).second) {
            found.push_back(game.exePath);
        }
    }
    // Inte förrän spelet är slut, för dess fönster kan ändra sig när fan som helst.
    std::erase_if(asked, [&](const std::wstring& exe) {
        return std::ranges::none_of(
            status, [&](const GameStatus& game) { return sameGame(game.exePath, exe); });
    });
    return found;
}

NoteText soundNoteText(const std::wstring& name, const std::wstring& screen) {
    return {name + L"'s sound is not on " + screen,
            L"It only picks its output when it starts. Close it and start it again."};
}

std::wstring startupMessage(const Store& store) {
    if (!hasDataFolder(store)) {
        return kNoDataFolder;
    }
    std::wstring message = fileMessage(store.gamesStatus(), L"saved games", store.gamesPath());
    const std::wstring settings =
        fileMessage(store.settingsStatus(), L"settings", store.settingsPath());
    if (!message.empty() && !settings.empty()) {
        message += L"\n\n\n";
    }
    return message + settings;
}

std::wstring saveError(const Store& store, std::wstring_view exePath) {
    if (!hasDataFolder(store)) {
        return kNoDataFolder;
    }
    const LoadStatus status = store.gamesStatus();
    if (status == LoadStatus::NewerVersion || status == LoadStatus::Unreadable) {
        return fileMessage(status, L"saved games", store.gamesPath());
    }
    if (!isValidUtf16(exePath)) {
        return L"The path of this game holds a character that cannot be saved.";
    }
    if (store.gamesChangedOutside()) {
        return L"The file with your saved games has changed since unpauz0r read it. It was left as "
               L"it is, so that nothing in it is lost. Restart unpauz0r to use it.\n\n" +
               store.gamesPath().native();
    }
    return L"The file with your saved games could not be written. Check that the disk is not full "
           L"and that you may change files in this folder.\n\n" +
           store.gamesPath().native();
}

std::wstring blockedMessage(DWORD error) {
    switch (error) {
        case 0:
            return L"unpauz0r is already running, but does not respond.";
        case ERROR_ACCESS_DENIED:
            return L"unpauz0r seems to be running already, but Windows does not let this copy reach "
                   L"it. It may have been started as administrator. Switch to its window, or close "
                   L"it and start unpauz0r again.";
        default:
            return L"unpauz0r could not start, because it could not check whether another copy is "
                   L"open.\n\nWindows error " +
                   std::to_wstring(error);
    }
}

std::wstring elevationMessage(ElevationResult result) {
    switch (result) {
        case ElevationResult::TakenOver:
            return {};
        case ElevationResult::OtherAccount:
            return L"Windows would run unpauz0r with another account, which has other saved games "
                   L"and settings. So it runs without administrator rights. To change that, the "
                   L"account you are signed in with has to be an administrator.";
        case ElevationResult::Refused:
        case ElevationResult::Failed:
            break;
    }
    return L"Windows did not let unpauz0r run as administrator, so it runs without. Games that run "
           L"as administrator cannot be helped.";
}

std::wstring windowTitle(const std::wstring& version, bool elevated) {
    return L"unpauz0r " + version + (elevated ? L" · administrator" : L"");
}

std::wstring shortcutMessage(ShortcutProblem problem, const Shortcut& shortcut) {
    const std::wstring text = shortcutText(shortcut);
    switch (problem) {
        case ShortcutProblem::None:
            break;
        case ShortcutProblem::TooFewModifiers:
            return text + L" would not work in other apps any more · use two of Ctrl, Alt and Shift "
                          L"with another key, or an F key";
        case ShortcutProblem::Reserved:
            return L"Windows needs " + text + L" itself · choose another one";
        case ShortcutProblem::TypesCharacter:
            return text + L" is saved · while a game runs, it no longer types its character with AltGr";
        case ShortcutProblem::Taken:
            return L"another program already uses " + text + L" · choose another one";
        case ShortcutProblem::UsedHere:
            return L"unpauz0r already uses " + text + L" for the other one · choose another one";
    }
    return {};
}

MonitorOptions launcherScreens(const std::vector<Monitor>* connected,
                               const std::optional<MonitorId>& chosen) {
    MonitorOptions result = monitorOptions(connected, chosen);
    result.options.front().label = L"the screen most games are set to";
    return result;
}

SettingsPage settingsPage(const Settings& settings, const SettingsFacts& facts) {
    SettingsPage page;
    page.startWithWindows = settings.startWithWindows;
    page.closeToTray = settings.closeToTray;
    page.runAsAdmin = settings.runAsAdmin;
    page.theme = settings.theme;
    page.launcher = settings.launcher;
    page.hasCoversKey = !settings.coversKey.empty();
    page.launcherButtons = settings.launcherButtons;
    page.launcherNote =
        settings.launcherButtons == LauncherButtons::Select
            ? L"on a Steam Controller or an Xbox controller · holding it again closes it"
            : L"Steam also switches the Steam Controller between mouse and gamepad when Start is held";
    page.adminNote = L"needed for games and a Steam that run as administrator";
    if (settings.runAsAdmin && !facts.elevated) {
        page.adminNote = L"Windows did not allow it · tries again at the next start";
        page.adminTone = Tone::Warn;
    } else if (settings.runAsAdmin && facts.exeCanBeChanged) {
        page.adminNote =
            L"other programs can change unpauz0r.exe where it is · move it to Program Files";
        page.adminTone = Tone::Warn;
    } else if (!settings.runAsAdmin && facts.elevated) {
        page.adminNote = L"runs as administrator now, but not at the next start";
    }
    const auto text = [](const Shortcut& shortcut) {
        return shortcut.isNone() ? std::wstring(L"none") : shortcutText(shortcut);
    };
    page.shortcut = text(settings.shortcut);
    page.muteShortcut = text(settings.muteShortcut);
    if (facts.shortcutTaken && facts.muteShortcutTaken) {
        page.shortcutNote = page.shortcut + L" and " + page.muteShortcut +
                            L" do not work · other programs use them";
    } else if (facts.shortcutTaken || facts.muteShortcutTaken) {
        page.shortcutNote = (facts.shortcutTaken ? page.shortcut : page.muteShortcut) +
                            L" does not work · another program uses it";
    } else {
        page.shortcutNote = std::wstring(L"click a field and press the new keys") +
                            (facts.hasAltGr ? L" · AltGr counts as Ctrl+Alt" : L"");
        return page;
    }
    page.shortcutTone = Tone::Warn;
    return page;
}

CommandLine parseCommandLine(const std::vector<std::wstring>& arguments) {
    CommandLine result;
    for (size_t i = 0; i < arguments.size(); ++i) {
        const std::wstring& option = arguments[i];
        if (option == L"--tray") {
            result.tray = true;
            continue;
        }
        if (option == L"--quit" || option == L"--uninstall" || option == L"--is-running") {
            if (result.job != Job::Run) {
                return {.error = L"Only one of --quit, --uninstall and --is-running is possible."};
            }
            result.job = option == L"--quit"        ? Job::Quit
                         : option == L"--uninstall" ? Job::Uninstall
                                                    : Job::IsRunning;
            continue;
        }
        if (option == L"--forget") {
            result.forget = true;
            continue;
        }
        if (option != L"--data-dir" && option != L"--elevated-for") {
            return {.error = L"Unknown option: " + option +
                             L"\n\nThe options are --tray and --data-dir <folder>."};
        }
        ++i;
        if (i == arguments.size() || arguments[i].empty() || arguments[i].starts_with(L"--")) {
            return {.error = option + (option == L"--data-dir" ? L" needs a folder."
                                                               : L" needs a user.")};
        }
        if (option == L"--data-dir") {
            result.dataDir = arguments[i];
        } else {
            result.elevatedForUser = arguments[i];
        }
    }
    if (result.forget && result.job != Job::Uninstall) {
        return {.error = L"--forget is only possible with --uninstall."};
    }
    return result;
}

std::wstring instanceName(const std::filesystem::path& dataDir) {
    std::wstring path = realPath(dataDir);
    while (!path.empty() && path.back() == L'\\') {
        path.pop_back();
    }
    CharUpperBuffW(path.data(), static_cast<DWORD>(path.size()));
    uint64_t hash = 14695981039346656037u;  // FNV-1a, för en sökväg kan vara åt helvete för lång för ett namn.
    for (const wchar_t c : path) {
        hash = (hash ^ c) * 1099511628211u;
    }
    wchar_t name[40];
    // The name of the app up to version 0.7.2, so that this one also finds an old one that runs.
    swprintf_s(name, L"gamez0r-%016llx", hash);
    return name;
}

}  // namespace gz
