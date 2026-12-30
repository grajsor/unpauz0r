#pragma once

#include "app/keeper.h"
#include "app/scanner.h"
#include "core/discovery.h"
#include "core/game_path.h"
#include "core/monitors.h"
#include "core/sound.h"
#include "core/store.h"
#include "ui/card.h"
#include "ui/tone.h"

#include <windows.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gz {

struct GameRow {
    std::wstring exePath;
    std::wstring name;
    Engine engine = Engine::Unknown;
    bool running = false;
    bool saved = false;
    std::optional<MonitorId> monitor;
    GameOptions options;
    std::wstring picture{};
    std::optional<OutputId> output{};
};

// Running games first, then the saved ones that are not running, each sorted by name. A game is
// listed once.
std::vector<GameRow> mergeGames(const std::vector<RunningGame>& running,
                                const std::vector<GameProfile>& saved);

// `status` is null if the keeper has nothing to say about the game, such as when it does not run.
RowWord rowWord(const GameRow& row, const GameStatus* status, const GameFacts& facts = {});

enum class GameGroup { Running, Saved };

struct ListItem {
    bool isGroup = false;
    GameGroup group = GameGroup::Running;
    size_t row = 0;
    size_t count = 0;
    bool folded = false;

    bool operator==(const ListItem&) const = default;
};

bool fitsFilter(std::wstring_view name, std::wstring_view filter);

// In groups, of which only those with games are there. With a filter only games that have it in
// their name are left, and nothing is folded.
std::vector<ListItem> listItems(const std::vector<GameRow>& rows, std::wstring_view filter,
                                const std::set<GameGroup>& folded);
std::wstring groupName(GameGroup group);

// Whether a result may be shown. Those asked for before `generation` are stale.
bool isCurrent(const ScanResult& result, uint64_t generation);

// Where the selected game is in a new list, also if it has moved to the other group. Empty if it is
// gone: the selection never moves on to another game, which a click meant for this one could then
// change.
std::optional<size_t> findSelected(const std::vector<GameRow>& rows, std::wstring_view selected);

std::wstring engineLabel(Engine engine);

// Such as "LG TV".
std::wstring screenLabel(const MonitorId& id);

struct MonitorOption {
    std::wstring label;  // Differs from all other options.
    std::optional<MonitorId> id;
    // Only of one that is connected.
    std::wstring name;
    std::wstring size;
    std::optional<RECT> bounds;
};

struct MonitorOptions {
    std::vector<MonitorOption> options;  // The first one is for no monitor.
    size_t selected = 0;
};

// The monitors for a game. A chosen monitor that is not connected gets an option of its own, at
// the end. `connected` is null while it is not known yet, and then nothing is called unconnected.
MonitorOptions monitorOptions(const std::vector<Monitor>* connected,
                              const std::optional<MonitorId>& chosen);

MonitorOptions launcherScreens(const std::vector<Monitor>* connected,
                               const std::optional<MonitorId>& chosen);

// The outputs to choose from.
struct OutputOptions {
    struct Option {
        std::wstring label;
        OutputId id;

        bool operator==(const Option&) const = default;
    };
    std::vector<Option> options;
    size_t top = 0;  // So many of the first ones are used by games, or are the default of Windows.
    std::optional<size_t> selected;
    bool known = false;

    bool operator==(const OutputOptions&) const = default;
};

// `connected` is null while it is not known yet. A chosen one that is not there gets an option of its
// own, at the end.
OutputOptions outputOptions(const std::vector<SoundOutput>* connected,
                            const std::vector<GameProfile>& saved,
                            const std::optional<OutputId>& chosen);

// The default of Windows by its name, or empty.
std::wstring defaultOutputLabel(const std::vector<SoundOutput>* connected);

// What there is to know about the sound of a game that goes to its screen. Empty if it is all right.
const wchar_t* soundNote(SoundState state);

// Where to draw monitors with these bounds in a picture of at most `area`, as they stand, with `gap`
// between them. Those that are mirrored divide their place.
std::vector<RECT> monitorPicture(const std::vector<RECT>& bounds, SIZE area, int gap);

struct OptionRow {
    bool checked = false;
    bool enabled = false;
    std::wstring note;

    bool operator==(const OptionRow&) const = default;
};

// The choice where a game plays its sound.
struct SoundRow {
    SoundFrom from = SoundFrom::WindowsDefault;
    bool canUseScreen = false;
    std::wstring screenNote{};
    std::wstring defaultNote{};
    std::wstring note{};  // What there is to know while the game runs.

    bool operator==(const SoundRow&) const = default;
};

struct GamePage {
    OptionRow borderless;
    OptionRow keepAbove;
    OptionRow lockMouse;
    SoundRow sound;
    OptionRow keepRunning;
    OptionRow controller;
    OptionRow helper;
    std::wstring antiCheatNote;
    bool canAccept = false;
    std::wstring onTitle;
    // If Windows enlarges the game and the user has not said yet what to do about it, else empty.
    std::wstring question;
    std::wstring questionText;
    bool canFixLater = false;

    bool operator==(const GamePage&) const = default;
};

// `defaultOutput` is what Windows uses now, see defaultOutputLabel().
GamePage gamePage(const GameRow& row, const GameStatus* status, const GameFacts& facts,
                  const std::wstring& defaultOutput = {});

enum class PageButton { Start, Starting, Mute, Unmute, RunAsAdmin, UseMoved, ChooseFile };

struct PageHead {
    std::wstring line;
    Tone tone = Tone::Dim;
    PageButton button = PageButton::Start;

    bool operator==(const PageHead&) const = default;
};
PageHead pageHead(const GameRow& row, const GameStatus* status, const GameFacts& facts);

std::vector<std::pair<std::wstring, std::wstring>> gameDetails(const GameRow& row,
                                                               const GameFacts& facts);

// The button that gives the game another picture without a file. Empty if there is no other one.
std::wstring otherPicture(const GameRow& row, const GameFacts& facts);

struct EmptyPage {
    std::wstring sentence;
    std::wstring hint;
    bool offerFind = false;

    bool operator==(const EmptyPage&) const = default;
};
// `nothingFits` is for the filter of the list.
EmptyPage emptyPage(bool scanned, bool hasGames, bool nothingFits);

// The two ends of the status line. `running` is the number of games, without other apps.
std::wstring gamesLine(const std::vector<GameStatus>& status, size_t running);
std::wstring shortcutLine(const Settings& settings, bool elevated, const std::wstring& version);

std::wstring startError(DWORD error);

std::wstring antiCheatWarning();

// The question before the helper is turned on. `antiCheat` is what the game comes with.
std::wstring helperWarning(const std::optional<std::wstring>& antiCheat);

// Which icon of a file is wanted. Without the icons, of which at most `most` are shown.
Card iconCard(size_t count, size_t most);

Card messageCard(const std::wstring& heading, const std::wstring& text);

enum : int { kFixIt = 101, kAsItIs = 102 };
Card scalingCard(const GameRow& row);

// Those about a risk are answered with IDYES, or IDCANCEL.
Card antiCheatCard(const std::wstring& name);
Card helperCard(const std::wstring& name, const std::optional<std::wstring>& antiCheat);
Card startErrorCard(const std::wstring& name, DWORD error);

struct TrayLine {
    std::wstring text;
    std::wstring exePath;

    bool operator==(const TrayLine&) const = default;
};
std::vector<TrayLine> trayLines(const std::vector<GameStatus>& status,
                                    const std::vector<GameProfile>& saved);

// For a notification from the tray. `name` is that of the game. Its page has the choices about
// scaling only if it is set up to be borderless.
std::wstring noticeText(KeeperNotice::Kind kind, const std::wstring& name, bool isSetUp);

struct NoteText {
    std::wstring heading;
    std::wstring text;

    bool operator==(const NoteText&) const = default;
};
// Where unpauz0r sends the sound of the game. Empty if it leaves that to Windows.
std::wstring soundPlace(const GameProfile& game);
// The games that wait for an answer about scaling and have not been asked about in this run. Adds them
// to `asked`, but leaves out those of `quiet`.
std::vector<std::wstring> newQuestions(const std::vector<GameStatus>& status,
                                       std::set<std::wstring, PathLess>& asked,
                                       const std::set<std::wstring, PathLess>& quiet);
NoteText soundNoteText(const std::wstring& name, const std::wstring& screen);

std::wstring startupMessage(const Store& store);

// Why the change to this game could not be saved. Call it right after the Store said no.
std::wstring saveError(const Store& store, std::wstring_view exePath);

// Why the app does not start although no window of it could be brought forward. `error` is from
// SingleInstance.
std::wstring blockedMessage(DWORD error);

enum class ElevationResult { TakenOver, Refused, OtherAccount, Failed };

std::wstring elevationMessage(ElevationResult result);
Card elevationCard(ElevationResult result);

// Of the main window. Tells the version, and whether this process runs as administrator, whatever
// the setting says.
std::wstring windowTitle(const std::wstring& version, bool elevated);

struct SettingsPage {
    bool startWithWindows = false;
    bool closeToTray = false;
    bool runAsAdmin = false;
    std::wstring adminNote;
    Tone adminTone = Tone::Dim;
    std::wstring shortcut;
    std::wstring muteShortcut;
    std::wstring shortcutNote;
    Tone shortcutTone = Tone::Dim;
    ThemeChoice theme = ThemeChoice::Dark;
    LauncherButtons launcherButtons = LauncherButtons::Select;
    std::wstring launcherNote;
    bool launcher = false;
    bool hasCoversKey = false;
};

struct SettingsFacts {
    bool elevated = false;
    bool exeCanBeChanged = false;  // By programs with fewer rights.
    bool shortcutTaken = false;
    bool muteShortcutTaken = false;
    bool hasAltGr = false;
};
SettingsPage settingsPage(const Settings& settings, const SettingsFacts& facts);

std::wstring shortcutMessage(ShortcutProblem problem, const Shortcut& shortcut);

enum class Job {
    Run,
    Quit,
    Uninstall,  // The same, and take away what is in Windows because of this exe.
    IsRunning,  // Only tell whether there is one, with the exit code. For the setup.
};

struct CommandLine {
    Job job = Job::Run;
    bool forget = false;  // With Uninstall: also the games and settings.
    std::optional<std::filesystem::path> dataDir;
    bool tray = false;
    std::wstring elevatedForUser;  // Started as administrator by this user (a SID). If this
                                   // process has another one, it would use the wrong data.
    std::wstring error;  // If not empty, the app must not start: it might use the wrong data.
};

CommandLine parseCommandLine(const std::vector<std::wstring>& arguments);

// Names the one instance that may use a data folder. Holds no backslash. The same for all paths
// that lead to the folder, also through a junction, and also before the folder exists.
std::wstring instanceName(const std::filesystem::path& dataDir);

}  // namespace gz
