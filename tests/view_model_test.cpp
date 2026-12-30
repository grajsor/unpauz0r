#include "app/view_model.h"

#include "temp_dir.h"

#include <doctest/doctest.h>

#include <cstdlib>
#include <fstream>
#include <set>
#include <string>
#include <utility>
#include <vector>

using namespace gz;

namespace {

RunningGame runningGame(std::wstring path, std::wstring name, Engine engine = Engine::Unity) {
    return {std::move(path), std::move(name), engine, 1, nullptr};
}

const MonitorId lg{"GSM", 100, 10, 1, L"LG ULTRAGEAR"};
const MonitorId lgOtherPort{"GSM", 100, 10, 2, L"LG ULTRAGEAR"};
const MonitorId lgHdmi{"GSM", 100, 5, 3, L"LG ULTRAGEAR"};
const MonitorId dell{"DEL", 200, 5, 4, L"DELL U2720Q"};

constexpr RECT kLeft{0, 0, 2560, 1440};
constexpr RECT kRight{2560, 0, 5120, 1440};
constexpr RECT kBelow{100, 1440, 2660, 2880};

Monitor monitor(const MonitorId& id, const RECT& bounds) {
    return {id, nullptr, bounds, false};
}

std::vector<std::wstring> labels(const MonitorOptions& options) {
    std::vector<std::wstring> result;
    for (const MonitorOption& option : options.options) {
        result.push_back(option.label);
    }
    return result;
}

using Labels = std::vector<std::wstring>;

void writeText(const std::filesystem::path& path, const char* text) {
    std::ofstream(path, std::ios::binary) << text;
}

bool contains(const std::wstring& text, const std::wstring& part) {
    return text.find(part) != std::wstring::npos;
}

}  // namespace

TEST_CASE("rows: a saved game that runs is listed once, as running and saved") {
    const auto rows =
        mergeGames({runningGame(L"C:\\Games\\B\\b.exe", L"Beta", Engine::Unreal),
                    runningGame(L"C:\\Games\\A\\a.exe", L"alpha")},
                   {{L"c:/games/b/B.EXE", L"Old name", Engine::Unknown, lg},
                    {L"C:\\Games\\Z\\z.exe", L"Zeta", Engine::Godot, std::nullopt},
                    {L"C:\\Games\\C\\c.exe", L"gamma", Engine::Source, dell}});
    REQUIRE(rows.size() == 4);
    CHECK(rows[0].name == L"alpha");
    CHECK(rows[0].running);
    CHECK_FALSE(rows[0].saved);
    CHECK_FALSE(rows[0].monitor);

    CHECK(rows[1].exePath == L"C:\\Games\\B\\b.exe");
    CHECK(rows[1].name == L"Beta");
    CHECK(rows[1].engine == Engine::Unreal);
    CHECK(rows[1].running);
    CHECK(rows[1].saved);
    REQUIRE(rows[1].monitor);
    CHECK(rows[1].monitor->targetId == lg.targetId);

    CHECK(rows[2].name == L"gamma");
    CHECK(rows[2].engine == Engine::Source);
    CHECK_FALSE(rows[2].running);
    CHECK(rows[2].saved);
    REQUIRE(rows[2].monitor);
    CHECK(rows[2].monitor->maker == "DEL");
    CHECK(rows[3].name == L"Zeta");
}

TEST_CASE("rows: the order does not depend on the order of the windows") {
    const auto a = runningGame(L"C:\\1\\game.exe", L"Game");
    const auto b = runningGame(L"C:\\2\\game.exe", L"Game");
    CHECK(mergeGames({a, b}, {})[0].exePath == L"C:\\1\\game.exe");
    CHECK(mergeGames({b, a}, {})[0].exePath == L"C:\\1\\game.exe");
}

TEST_CASE("rows: a game that is twice in the file is listed once, as the first") {
    const auto rows = mergeGames({}, {{L"C:\\a.exe", L"First", Engine::Unity, std::nullopt},
                                      {L"C:\\A.exe", L"Second", Engine::Unity, std::nullopt}});
    REQUIRE(rows.size() == 1);
    CHECK(rows[0].name == L"First");
}

TEST_CASE("scan results: only those of the current generation are shown") {
    CHECK(isCurrent({4, {}, {}}, 4));
    CHECK_FALSE(isCurrent({3, {}, {}}, 4));
}

TEST_CASE("selection: follows the game when the list changes") {
    const std::wstring running = L"C:\\Games\\B\\b.exe";
    const std::vector<GameProfile> saved{{L"c:\\games\\b\\B.EXE", L"Beta", Engine::Unity, lg}};
    const auto before =
        mergeGames({runningGame(L"C:\\a.exe", L"Alpha"), runningGame(running, L"Beta")}, saved);
    CHECK(findSelected(before, running) == 1u);

    // Another game starts, then this one ends and is written as in the file.
    const auto started =
        mergeGames({runningGame(L"C:\\a.exe", L"Alpha"), runningGame(running, L"Beta"),
                    runningGame(L"C:\\0.exe", L"Aardvark")},
                   saved);
    CHECK(findSelected(started, running) == 2u);
    const auto ended = mergeGames({runningGame(L"C:\\z.exe", L"Zeta")}, saved);
    CHECK(findSelected(ended, running) == 1u);

    // Gone, or nothing was selected: no other game takes its place.
    CHECK_FALSE(findSelected(mergeGames({runningGame(L"C:\\a.exe", L"Alpha")}, {}), running));
    CHECK_FALSE(findSelected({}, running));
    CHECK_FALSE(findSelected(started, L""));
}

TEST_CASE("engine labels") {
    CHECK(engineLabel(Engine::Unknown) == L"Unknown");
    CHECK(engineLabel(Engine::Source2) == L"Source 2");
    CHECK(engineLabel(Engine::Unreal) == L"Unreal Engine");
}

TEST_CASE("monitor options: name, maker and resolution, with none as the first choice") {
    const std::vector<Monitor> connected{monitor(lg, kLeft), monitor(dell, kRight)};
    const auto none = monitorOptions(&connected, std::nullopt);
    CHECK(labels(none) == Labels{L"no screen", L"LG ULTRAGEAR (GSM), 2560 × 1440",
                                 L"DELL U2720Q (DEL), 2560 × 1440"});
    CHECK(none.selected == 0);
    CHECK_FALSE(none.options[0].id);

    const auto chosen = monitorOptions(&connected, dell);
    CHECK(chosen.options.size() == 3);
    CHECK(chosen.selected == 2);
    REQUIRE(chosen.options[2].id);
    CHECK(chosen.options[2].id->targetId == dell.targetId);
}

TEST_CASE("monitor options: what the picture shows") {
    const std::vector<Monitor> connected{monitor(lg, kLeft), monitor({"", 0, 5, 2, L""}, kRight)};
    const auto options = monitorOptions(&connected, dell);
    REQUIRE(options.options.size() == 4);
    CHECK(options.options[1].name == L"LG ULTRAGEAR");
    CHECK(options.options[1].size == L"2560 × 1440");
    REQUIRE(options.options[1].bounds);
    CHECK(EqualRect(&*options.options[1].bounds, &kLeft));
    CHECK(options.options[2].name == L"Unnamed monitor");
    // Not in it: no monitor, and one that is not connected.
    CHECK_FALSE(options.options[0].bounds);
    CHECK_FALSE(options.options[3].bounds);
}

namespace {

std::string show(const std::vector<RECT>& places) {
    std::string text;
    for (const RECT& r : places) {
        text += std::to_string(r.left) + "," + std::to_string(r.top) + "-" +
                std::to_string(r.right) + "," + std::to_string(r.bottom) + " ";
    }
    return text;
}

}  // namespace

TEST_CASE("monitor picture: to scale, as they stand") {
    // Three in a row, 5760 wide. The width decides.
    CHECK(show(monitorPicture({{0, 0, 1920, 1080}, {1920, 0, 3840, 1080}, {3840, 0, 5760, 1080}},
                              {576, 200}, 4)) == "0,0-188,104 192,0-380,104 384,0-572,104 ");
    // The height decides. The one on the left has negative coordinates, and stands lower.
    CHECK(show(monitorPicture({{0, 0, 2000, 1000}, {-1000, 500, 0, 1000}}, {1000, 100}, 0)) ==
          "100,0-300,100 0,50-100,100 ");
    CHECK(show(monitorPicture({{0, 0, 1920, 1080}}, {500, 108}, 4)) == "0,0-188,104 ");
}

TEST_CASE("monitor picture: mirrored ones divide their place") {
    CHECK(show(monitorPicture({{0, 0, 1000, 500}, {1000, 0, 2000, 500}, {0, 0, 1000, 500}},
                              {200, 100}, 0)) == "0,0-50,50 100,0-200,50 50,0-100,50 ");
}

TEST_CASE("monitor picture: nothing that cannot be clicked") {
    CHECK(monitorPicture({}, {500, 80}, 4).empty());
    // A tiny one beside a huge one, and bounds that make no sense.
    for (const RECT& place : monitorPicture(
             {{0, 0, 20000, 10000}, {20000, 0, 20100, 50}, {5, 5, 5, 5}}, {300, 80}, 4)) {
        CHECK(place.right - place.left >= 8);
        CHECK(place.bottom - place.top >= 8);
    }
    CHECK(monitorPicture({{5, 5, 5, 5}}, {300, 80}, 4).size() == 1);
}

TEST_CASE("monitor options: a missing monitor stays selected and is not taken for its twin") {
    const std::vector<Monitor> connected{monitor(lgOtherPort, kLeft)};
    const auto options = monitorOptions(&connected, lg);
    CHECK(labels(options) == Labels{L"no screen", L"LG ULTRAGEAR (GSM), 2560 × 1440",
                                    L"LG ULTRAGEAR (GSM), not connected"});
    CHECK(options.selected == 2);
    REQUIRE(options.options[2].id);
    CHECK(options.options[2].id->targetId == lg.targetId);
}

TEST_CASE("monitor options: a monitor is listed once after mirroring or extending") {
    const MonitorId mirrored{"GSM", 1, 5, 0x04007105, L"LG TV"};
    const MonitorId extended{"GSM", 1, 5, 0x00007105, L"LG TV"};
    for (const auto& [now, saved] :
         {std::pair{extended, mirrored}, std::pair{mirrored, extended}}) {
        const std::vector<Monitor> connected{monitor(dell, kLeft), monitor(now, kRight)};
        const auto options = monitorOptions(&connected, saved);
        CHECK(labels(options) == Labels{L"no screen", L"DELL U2720Q (DEL), 2560 × 1440",
                                        L"LG TV (GSM), 2560 × 1440"});
        CHECK(options.selected == 2);
    }
}

TEST_CASE("monitor options: nothing is called unconnected before the first scan") {
    const auto options = monitorOptions(nullptr, lg);
    CHECK(labels(options) == Labels{L"no screen", L"LG ULTRAGEAR (GSM)"});
    CHECK(options.selected == 1);
}

TEST_CASE("monitor options: monitors without a name or maker") {
    const std::vector<Monitor> connected{
        monitor({"BOE", 1, static_cast<uint32_t>(DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INTERNAL), 1, L""},
                kLeft),
        monitor({"", 0, 5, 2, L""}, kRight)};
    CHECK(labels(monitorOptions(&connected, std::nullopt)) ==
          Labels{L"no screen", L"Built-in screen (BOE), 2560 × 1440",
                 L"Unnamed monitor, 2560 × 1440"});
}

TEST_CASE("monitor options: twins are told apart by position") {
    const std::vector<Monitor> sideBySide{monitor(lg, kRight), monitor(lgOtherPort, kLeft)};
    CHECK(labels(monitorOptions(&sideBySide, std::nullopt)) ==
          Labels{L"no screen", L"LG ULTRAGEAR (GSM), 2560 × 1440, right",
                 L"LG ULTRAGEAR (GSM), 2560 × 1440, left"});

    const std::vector<Monitor> stacked{monitor(lg, kLeft), monitor(lgOtherPort, kBelow)};
    CHECK(labels(monitorOptions(&stacked, std::nullopt)) ==
          Labels{L"no screen", L"LG ULTRAGEAR (GSM), 2560 × 1440, top",
                 L"LG ULTRAGEAR (GSM), 2560 × 1440, bottom"});

    const std::vector<Monitor> corner{monitor(lg, kLeft), monitor(lgOtherPort, kRight),
                                      monitor(lgHdmi, kBelow)};
    CHECK(labels(monitorOptions(&corner, std::nullopt)) ==
          Labels{L"no screen", L"LG ULTRAGEAR (GSM), 2560 × 1440, at 0, 0",
                 L"LG ULTRAGEAR (GSM), 2560 × 1440, at 2560, 0",
                 L"LG ULTRAGEAR (GSM), 2560 × 1440, at 100, 1440"});
}

TEST_CASE("monitor options: three in a row") {
    const MonitorId third{"GSM", 100, 10, 9, L"LG ULTRAGEAR"};
    const std::vector<Monitor> row{monitor(lg, kRight), monitor(lgOtherPort, kLeft),
                                   monitor(third, {-2560, 0, 0, 1440})};
    CHECK(labels(monitorOptions(&row, std::nullopt)) ==
          Labels{L"no screen", L"LG ULTRAGEAR (GSM), 2560 × 1440, right",
                 L"LG ULTRAGEAR (GSM), 2560 × 1440, middle",
                 L"LG ULTRAGEAR (GSM), 2560 × 1440, left"});
}

TEST_CASE("monitor options: mirrored twins are told apart by connector, then by port") {
    const std::vector<Monitor> connectors{monitor(lg, kLeft), monitor(lgHdmi, kLeft)};
    CHECK(labels(monitorOptions(&connectors, std::nullopt)) ==
          Labels{L"no screen", L"LG ULTRAGEAR (GSM), 2560 × 1440, DisplayPort",
                 L"LG ULTRAGEAR (GSM), 2560 × 1440, HDMI"});

    const std::vector<Monitor> ports{monitor(lg, kLeft), monitor(lgOtherPort, kLeft)};
    CHECK(labels(monitorOptions(&ports, std::nullopt)) ==
          Labels{L"no screen", L"LG ULTRAGEAR (GSM), 2560 × 1440, DisplayPort, port ID 1",
                 L"LG ULTRAGEAR (GSM), 2560 × 1440, DisplayPort, port ID 2"});
}

TEST_CASE("monitor options: mirrored twins beside another twin") {
    const std::vector<Monitor> mixed{monitor(lg, kLeft), monitor(lgHdmi, kLeft),
                                     monitor(lgOtherPort, kRight)};
    const auto all = labels(monitorOptions(&mixed, std::nullopt));
    CHECK(all[3] == L"LG ULTRAGEAR (GSM), 2560 × 1440, right");
    CHECK(std::set<std::wstring>(all.begin(), all.end()).size() == 4);
}

namespace {

GameRow savedRow(const GameOptions& options, bool running = true) {
    return {L"C:\\A\\a.exe", L"Alpha", Engine::Unity, running, true, lg, options};
}

GamePage pageFor(const GameOptions& options, GameState state) {
    GameStatus status;
    status.state = state;
    return gamePage(savedRow(options), &status, {});
}

const GameFacts kOnSteam{.steam = {SteamMatch::Found, 77, true}};
constexpr GameOptions kBoth{.borderless = true, .keepRunning = true};

}  // namespace

TEST_CASE("rows: carry the output of saved games") {
    const OutputId output{L"x", L"Headphones"};
    const GameProfile saved{.exePath = L"C:\\a.exe", .name = L"A", .output = output};
    CHECK(mergeGames({}, {saved})[0].output == output);
    CHECK(mergeGames({runningGame(L"C:\\a.exe", L"A")}, {saved})[0].output == output);
}

TEST_CASE("rows: carry the options of saved games") {
    const GameOptions options{.keepRunning = true};
    const auto rows = mergeGames({runningGame(L"C:\\a.exe", L"A")},
                                 {{L"C:\\a.exe", L"A", Engine::Unity, lg, options},
                                  {L"C:\\b.exe", L"B", Engine::Unity, lg, options}});
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].options == options);
    CHECK(rows[1].options == options);
}

TEST_CASE("page: a game that is not set up") {
    const GameRow row{L"C:\\a.exe", L"A", Engine::Unity, true, false, std::nullopt, {}};
    const GamePage page = gamePage(row, nullptr, kOnSteam);
    CHECK_FALSE(page.borderless.enabled);
    CHECK(page.borderless.note == L"choose a screen first");
    CHECK_FALSE(page.keepAbove.enabled);
    CHECK_FALSE(page.lockMouse.enabled);
    CHECK(page.keepRunning.enabled);
    CHECK_FALSE(page.keepRunning.checked);
    CHECK_FALSE(page.controller.enabled);
    // Not as if it were already on.
    CHECK_FALSE(page.controller.checked);
    CHECK(page.antiCheatNote.empty());
}

TEST_CASE("page: options follow their main option") {
    GamePage page = gamePage(savedRow({}, false), nullptr, kOnSteam);
    CHECK(page.borderless.enabled);
    CHECK_FALSE(page.borderless.checked);
    CHECK(page.borderless.note == L"without a border, also if the game is in a window");
    CHECK_FALSE(page.keepAbove.enabled);

    page = gamePage(savedRow({.borderless = true, .keepAbove = true, .keepRunning = true}, false),
                    nullptr, kOnSteam);
    CHECK(page.borderless.checked);
    CHECK(page.keepAbove.enabled);
    CHECK(page.keepAbove.checked);
    CHECK(page.lockMouse.enabled);
    CHECK_FALSE(page.lockMouse.checked);
    CHECK(page.keepRunning.checked);
    CHECK(page.keepRunning.note == L"it does not pause when you click somewhere else");
    CHECK(page.controller.enabled);
    CHECK(page.controller.checked);
    CHECK(page.controller.note == L"also while you type in another app");

    // What has no effect is not shown as if it had.
    page = gamePage(savedRow({.keepAbove = true}), nullptr, kOnSteam);
    CHECK_FALSE(page.keepAbove.enabled);
    CHECK_FALSE(page.keepAbove.checked);
}

TEST_CASE("page: a game that does not let itself be moved") {
    for (const GameState state : {GameState::ExclusiveFullscreen, GameState::GaveUp}) {
        CHECK(pageFor(kBoth, state).borderless.note ==
              L"set the game to windowed or borderless in its own options");
    }
}

TEST_CASE("page: controller") {
    GameFacts facts;
    const GamePage outside = gamePage(savedRow(kBoth), nullptr, facts);
    CHECK_FALSE(outside.controller.enabled);
    CHECK_FALSE(outside.controller.checked);
    CHECK(outside.controller.note == L"not in Steam");
    facts.steam.match = SteamMatch::Ambiguous;
    const GamePage several = gamePage(savedRow(kBoth), nullptr, facts);
    CHECK_FALSE(several.controller.enabled);
    CHECK_FALSE(several.controller.checked);
    CHECK(several.controller.note == L"several games in Steam lead to this one");
    GameStatus status;
    status.controllerNeedsAdmin = true;
    CHECK(gamePage(savedRow(kBoth), &status, kOnSteam).controller.note ==
          L"Steam runs as administrator");
}

TEST_CASE("cards: the question about scaling") {
    Card card = scalingCard(savedRow(kBoth));
    CHECK(card.heading == L"Alpha would look blurry on LG ULTRAGEAR");
    CHECK(card.text == L"Windows enlarges it there · Fix changes that for this game only · then close "
                       L"the game and start it again");
    CHECK(card.buttons ==
          std::vector<CardButton>{{2, L"Not Now"}, {102, L"Use Anyway"}, {101, L"Fix"}});
    CHECK(card.defaultId == 101);
    CHECK(card.cancelId == 2);
    CHECK(card.byItself);
    CHECK(scalingCard(savedRow(kBoth, false)).text ==
          L"Windows enlarges it there · Fix changes that for this game only");
    // Without a monitor there is nothing to ask, but the text must still read well.
    GameRow row = savedRow(kBoth);
    row.monitor.reset();
    CHECK(scalingCard(row).heading == L"Alpha would look blurry on its screen");
}

TEST_CASE("cards: what is risky is not the default") {
    Card card = antiCheatCard(L"Alpha");
    CHECK(card.heading == L"Alpha uses anti-cheat");
    CHECK(card.text == antiCheatWarning());
    CHECK(card.buttons == std::vector<CardButton>{{2, L"Cancel"}, {6, L"Keep Running"}});
    CHECK(card.defaultId == 2);
    CHECK(card.cancelId == 2);
    CHECK_FALSE(card.byItself);
    card = helperCard(L"Alpha", L"BattlEye");
    CHECK(card.heading == L"load the helper into Alpha?");
    CHECK(card.text == gz::helperWarning(L"BattlEye"));
    CHECK(card.buttons == std::vector<CardButton>{{2, L"Cancel"}, {6, L"Load"}});
    CHECK(card.defaultId == 2);
    CHECK(card.cancelId == 2);
}

TEST_CASE("cards: messages") {
    const Card card = messageCard(L"not saved", L"The disk is full.");
    CHECK(card.heading == L"not saved");
    CHECK(card.text == L"The disk is full.");
    CHECK(card.buttons == std::vector<CardButton>{{1, L"OK"}});
    CHECK(card.defaultId == 1);
    CHECK(card.cancelId == 1);
    CHECK(startErrorCard(L"Alpha", ERROR_FILE_NOT_FOUND) ==
          messageCard(L"Alpha could not be started", L"Its exe is not there any more."));
    CHECK(elevationCard(ElevationResult::Refused) ==
          messageCard(L"unpauz0r runs without administrator rights",
                      elevationMessage(ElevationResult::Refused)));
}

TEST_CASE("page: a game with anti-cheat") {
    const GameFacts facts{.antiCheat = L"BattlEye"};
    GamePage page = gamePage(savedRow({}), nullptr, facts);
    CHECK(page.antiCheatNote == L"uses anti-cheat (BattlEye)");
    CHECK_FALSE(page.canAccept);

    page = gamePage(savedRow({.keepRunning = true}), nullptr, facts);
    CHECK(page.antiCheatNote ==
          L"uses anti-cheat (BattlEye) · off until you accept the risk");
    CHECK(page.canAccept);

    page = gamePage(savedRow({.keepRunning = true, .antiCheatAccepted = true}), nullptr, facts);
    CHECK_FALSE(page.canAccept);
    CHECK(antiCheatWarning() ==
          L"This game uses anti-cheat. unpauz0r will only send it the messages Windows sends when "
          L"you switch back to it. It loads nothing into the game, but it cannot promise how the "
          L"anti-cheat reacts.");
}

TEST_CASE("window title: tells the version, and that it runs as administrator") {
    CHECK(windowTitle(L"1.2.3", false) == L"unpauz0r 1.2.3");
    CHECK(windowTitle(L"1.2.3", true) == L"unpauz0r 1.2.3 · administrator");
}

TEST_CASE("settings page") {
    const SettingsPage page = settingsPage(
        {.closeToTray = false, .startWithWindows = true, .theme = ThemeChoice::Light}, {});
    CHECK(page.startWithWindows);
    CHECK_FALSE(page.closeToTray);
    CHECK_FALSE(page.runAsAdmin);
    CHECK(page.theme == ThemeChoice::Light);
    CHECK(page.shortcut == L"Ctrl+Alt+P");
    CHECK(settingsPage({.shortcut = {0, VK_F5}}, {}).shortcut == L"F5");
    CHECK(settingsPage({.shortcut = {}}, {}).shortcut == L"none");
}

TEST_CASE("settings page: administrator") {
    using Note = std::pair<std::wstring, Tone>;
    const auto noteFor = [](bool on, const SettingsFacts& facts) {
        const SettingsPage page = settingsPage({.runAsAdmin = on}, facts);
        return Note{page.adminNote, page.adminTone};
    };
    const std::wstring why = L"needed for games and a Steam that run as administrator";
    CHECK(noteFor(false, {}) == Note{why, Tone::Dim});
    CHECK(noteFor(true, {.elevated = true}) == Note{why, Tone::Dim});
    CHECK(noteFor(true, {}) ==
          Note{L"Windows did not allow it · tries again at the next start", Tone::Warn});
    CHECK(noteFor(false, {.elevated = true}) ==
          Note{L"runs as administrator now, but not at the next start", Tone::Dim});
    // Any program could then put another file in its place.
    CHECK(noteFor(true, {.elevated = true, .exeCanBeChanged = true}) ==
          Note{L"other programs can change unpauz0r.exe where it is · move it to Program Files",
               Tone::Warn});
}

TEST_CASE("settings page: both shortcuts") {
    SettingsPage page = settingsPage({}, {});
    CHECK(page.muteShortcut == L"Ctrl+Alt+M");
    CHECK(page.shortcutNote == L"click a field and press the new keys");
    CHECK(page.shortcutTone == Tone::Dim);
    page = settingsPage({}, {.hasAltGr = true});
    CHECK(page.shortcut == L"Ctrl+Alt+P");
    CHECK(page.shortcutNote == L"click a field and press the new keys · AltGr counts as Ctrl+Alt");
    page = settingsPage({}, {.shortcutTaken = true, .hasAltGr = true});
    CHECK(page.shortcutNote == L"Ctrl+Alt+P does not work · another program uses it");
    CHECK(page.shortcutTone == Tone::Warn);
    page = settingsPage({}, {.muteShortcutTaken = true});
    CHECK(page.shortcutNote == L"Ctrl+Alt+M does not work · another program uses it");
    page = settingsPage({}, {.shortcutTaken = true, .muteShortcutTaken = true});
    CHECK(page.shortcutNote ==
          L"Ctrl+Alt+P and Ctrl+Alt+M do not work · other programs use them");
}

TEST_CASE("page: where the sound plays") {
    const std::wstring usual = L"Headphones · Arctis";
    GameRow row = savedRow({.borderless = true});
    SoundRow sound = gamePage(row, nullptr, {}, usual).sound;
    CHECK(sound.from == SoundFrom::WindowsDefault);
    CHECK(sound.canUseScreen);
    CHECK(sound.screenNote == L"LG ULTRAGEAR now, and follows if you change the screen");
    CHECK(sound.defaultNote == L"now Headphones · Arctis");
    CHECK(sound.note.empty());
    CHECK(gamePage(row, nullptr, {}).sound.defaultNote.empty());

    row.options.sound = true;
    CHECK(gamePage(row, nullptr, {}).sound.from == SoundFrom::Screen);
    row.options.borderless = false;
    sound = gamePage(row, nullptr, {}).sound;
    CHECK(sound.from == SoundFrom::Screen);  // Kept, for when it fills the screen again.
    CHECK_FALSE(sound.canUseScreen);
    CHECK(sound.screenNote == L"needs fill the screen · uses the Windows default until then");
    row.options.sound = false;
    CHECK(gamePage(row, nullptr, {}).sound.screenNote == L"needs fill the screen");
    row.monitor.reset();
    sound = gamePage(row, nullptr, {}).sound;
    CHECK_FALSE(sound.canUseScreen);
    CHECK(sound.screenNote == L"choose a screen first");
    row.options.sound = true;
    CHECK(gamePage(row, nullptr, {}).sound.screenNote ==
          L"choose a screen first · uses the Windows default until then");
    row.output = OutputId{L"x", L"Speakers"};
    CHECK(gamePage(row, nullptr, {}).sound.from == SoundFrom::Fixed);
}

TEST_CASE("page: what there is to know about the sound") {
    GameStatus status;
    status.state = GameState::Fitted;
    const auto noteFor = [&](const GameRow& row, SoundState sound) {
        status.sound = sound;
        return gamePage(row, &status, {}).sound.note;
    };
    const GameRow screen = savedRow({.borderless = true, .sound = true});
    CHECK(noteFor(screen, SoundState::OnMonitor).empty());
    CHECK(noteFor(screen, SoundState::Default).empty());
    CHECK(noteFor(screen, SoundState::NextStart) == L"the game only picks its output when it starts");
    CHECK(noteFor(screen, SoundState::OwnOutput) ==
          L"the game picks its own output · look in its options");
    CHECK(noteFor(screen, SoundState::Waiting) == L"moves as soon as the game plays something");
    CHECK(noteFor(screen, SoundState::NoOutput) == L"this screen has no sound output");
    CHECK(noteFor(screen, SoundState::Ambiguous) == L"several screens of this model are connected");
    CHECK(noteFor(screen, SoundState::Failed) ==
          L"Windows did not allow it · use its volume mixer");

    GameRow fixed = savedRow({});
    fixed.output = OutputId{L"x", L"Headphones"};
    CHECK(noteFor(fixed, SoundState::OnMonitor).empty());
    CHECK(noteFor(fixed, SoundState::NoOutput) == L"not connected · uses the Windows default");
    CHECK(noteFor(fixed, SoundState::Ambiguous) == L"not connected · uses the Windows default");
    CHECK(noteFor(fixed, SoundState::NextStart) == L"the game only picks its output when it starts");
    // Nothing is sent, so there is nothing to know.
    CHECK(noteFor(savedRow({.borderless = true}), SoundState::NextStart).empty());
}

TEST_CASE("tray: muted") {
    GameStatus status;
    status.exePath = savedRow({}).exePath;
    status.muted = true;
    GameProfile saved;
    saved.exePath = status.exePath;
    saved.name = L"Alpha";
    CHECK(trayLines({status}, {saved}) ==
          std::vector<gz::TrayLine>{{L"Alpha: Running, muted", status.exePath}});
}

TEST_CASE("shortcut messages") {
    const Shortcut shortcut{MOD_CONTROL, 'C'};
    CHECK(shortcutMessage(ShortcutProblem::None, shortcut).empty());
    CHECK(shortcutMessage(ShortcutProblem::TooFewModifiers, shortcut) ==
          L"Ctrl+C would not work in other apps any more · use two of Ctrl, Alt and Shift with "
          L"another key, or an F key");
    CHECK(shortcutMessage(ShortcutProblem::Reserved, {0, VK_F12}) ==
          L"Windows needs F12 itself · choose another one");
    CHECK(shortcutMessage(ShortcutProblem::TypesCharacter, {MOD_CONTROL | MOD_ALT, '2'}) ==
          L"Ctrl+Alt+2 is saved · while a game runs, it no longer types its character with AltGr");
    CHECK(shortcutMessage(ShortcutProblem::Taken, {0, VK_F5}) ==
          L"another program already uses F5 · choose another one");
    CHECK(shortcutMessage(ShortcutProblem::UsedHere, {0, VK_F5}) ==
          L"unpauz0r already uses F5 for the other one · choose another one");
}

TEST_CASE("administrator: what is told") {
    CHECK(elevationMessage(ElevationResult::TakenOver).empty());
    CHECK(elevationMessage(ElevationResult::Refused) ==
          L"Windows did not let unpauz0r run as administrator, so it runs without. Games that run "
          L"as administrator cannot be helped.");
    CHECK(elevationMessage(ElevationResult::Failed) ==
          elevationMessage(ElevationResult::Refused));
    CHECK(elevationMessage(ElevationResult::OtherAccount) ==
          L"Windows would run unpauz0r with another account, which has other saved games and "
          L"settings. So it runs without administrator rights. To change that, the account you are "
          L"signed in with has to be an administrator.");
}

TEST_CASE("tray: a line for each game that is looked after") {
    const std::vector<GameProfile> saved{
        {L"C:\\a.exe", L"Alpha", Engine::Unity, lg, {.borderless = true}},
        {L"C:\\b.exe", L"Beta", Engine::Unity, lg, {.keepRunning = true}},
        {L"C:\\c.exe", L"Gamma", Engine::Unity, lg, {}}};
    std::vector<GameStatus> status(4);
    status[0].exePath = L"C:\\a.exe";
    status[0].state = GameState::Fitted;
    status[1].exePath = L"c:/B.EXE";
    status[2].exePath = L"C:\\c.exe";
    status[3].exePath = L"C:\\Folder\\not saved.exe";
    status[3].state = GameState::Fitted;
    CHECK(trayLines(status, saved) ==
          std::vector<gz::TrayLine>{{L"Alpha: Running on LG ULTRAGEAR", L"C:\\a.exe"},
                                    {L"Beta: Running", L"c:/B.EXE"},
                                    {L"not saved: Running borderless", L"C:\\Folder\\not saved.exe"}});
    CHECK(trayLines({}, saved).empty());
}

TEST_CASE("tray: notifications") {
    CHECK(noticeText(KeeperNotice::Kind::NeedsAdmin, L"Alpha", true) ==
          L"Alpha runs as administrator. unpauz0r can only help if it does too. Open it to change "
          L"that.");
    CHECK(noticeText(KeeperNotice::Kind::NeedsScalingChoice, L"Alpha", true) ==
          L"Windows scales Alpha, so it may look blurry and lower its resolution. Open unpauz0r to "
          L"choose what to do.");
    CHECK(noticeText(KeeperNotice::Kind::NeedsScalingChoice, L"Alpha", false) ==
          L"Windows scales Alpha, so it may look blurry and lower its resolution. Set it up in "
          L"unpauz0r first.");
}

TEST_CASE("blocked message: tells what is known") {
    CHECK(contains(blockedMessage(0), L"does not respond"));
    CHECK(contains(blockedMessage(ERROR_ACCESS_DENIED), L"administrator"));
    CHECK_FALSE(contains(blockedMessage(ERROR_ACCESS_DENIED), L"does not respond"));
    CHECK(contains(blockedMessage(ERROR_INVALID_HANDLE), L"Windows error 6"));
    CHECK_FALSE(contains(blockedMessage(ERROR_INVALID_HANDLE), L"already running"));
}

TEST_CASE("startup message: silent when files are fine or missing") {
    const TempDir temp;
    Store store(temp.path());
    store.load();
    REQUIRE(store.gamesStatus() == LoadStatus::Missing);
    CHECK(startupMessage(store).empty());

    REQUIRE(store.upsert({L"C:\\a.exe", L"A", Engine::Unity, std::nullopt}));
    REQUIRE(store.setSettings({}));
    store.load();
    REQUIRE(store.gamesStatus() == LoadStatus::Ok);
    CHECK(startupMessage(store).empty());
}

TEST_CASE("startup message: one for each file with a problem, with its path") {
    const TempDir temp;
    writeText(temp.path() / L"games.json", "{ damaged");
    writeText(temp.path() / L"settings.json", R"({"version": 999})");
    Store store(temp.path());
    store.load();
    const std::wstring message = startupMessage(store);
    CHECK(contains(message, store.gamesPath().native()));
    CHECK(contains(message, L"damaged"));
    CHECK(contains(message, store.settingsPath().native()));
    CHECK(contains(message, L"newer version"));

    // Only what is wrong is mentioned.
    writeText(temp.path() / L"settings.json", "[]");
    store.load();
    REQUIRE(store.gamesStatus() == LoadStatus::Missing);
    REQUIRE(store.settingsStatus() == LoadStatus::Corrupt);
    CHECK_FALSE(contains(startupMessage(store), store.gamesPath().native()));
    CHECK(contains(startupMessage(store), store.settingsPath().native()));
}

TEST_CASE("startup message: a file that cannot be read") {
    const TempDir temp;
    std::filesystem::create_directory(temp.path() / L"games.json");
    Store store(temp.path());
    store.load();
    REQUIRE(store.gamesStatus() == LoadStatus::Unreadable);
    CHECK(contains(startupMessage(store), store.gamesPath().native()));
    CHECK(contains(startupMessage(store), L"could not be read"));
}

TEST_CASE("startup message: no data folder at all is told once") {
    Store store{std::filesystem::path()};
    store.load();
    const std::wstring message = startupMessage(store);
    CHECK(contains(message, L"data folder"));
    CHECK_FALSE(contains(message, L"games.json"));
}

TEST_CASE("save error: tells why") {
    const std::wstring exe = L"C:\\a.exe";
    const TempDir temp;
    writeText(temp.path() / L"games.json", R"({"version": 999})");
    Store store(temp.path());
    store.load();
    REQUIRE_FALSE(store.upsert({exe, L"A", Engine::Unity, std::nullopt}));
    CHECK(contains(saveError(store, exe), L"newer version"));
    CHECK(contains(saveError(store, exe), store.gamesPath().native()));

    std::filesystem::remove(temp.path() / L"games.json");
    std::filesystem::create_directory(temp.path() / L"games.json");
    store.load();
    REQUIRE_FALSE(store.upsert({exe, L"A", Engine::Unity, std::nullopt}));
    CHECK(contains(saveError(store, exe), L"could not be read"));

    std::filesystem::remove(temp.path() / L"games.json");
    store.load();
    std::filesystem::create_directory(temp.path() / L"games.json");
    REQUIRE_FALSE(store.upsert({exe, L"A", Engine::Unity, std::nullopt}));
    CHECK(contains(saveError(store, exe), L"could not be written"));
    CHECK(contains(saveError(store, exe), store.gamesPath().native()));

    std::filesystem::remove(temp.path() / L"games.json");
    store.load();
    writeText(temp.path() / L"games.json", R"({"version": 1, "games": []})");
    REQUIRE_FALSE(store.upsert({exe, L"A", Engine::Unity, std::nullopt}));
    CHECK(contains(saveError(store, exe), L"has changed"));
    CHECK(contains(saveError(store, exe), store.gamesPath().native()));
    store.load();

    const std::wstring loneSurrogate = L"C:\\\xD800.exe";
    REQUIRE_FALSE(store.upsert({loneSurrogate, L"A", Engine::Unity, std::nullopt}));
    CHECK(contains(saveError(store, loneSurrogate), L"path of this game"));

    Store nowhere{std::filesystem::path()};
    nowhere.load();
    CHECK(contains(saveError(nowhere, exe), L"data folder"));
}

TEST_CASE("command line: for the installer") {
    CHECK(parseCommandLine({}).job == Job::Run);
    CHECK(parseCommandLine({L"--quit"}).job == Job::Quit);
    CommandLine line = parseCommandLine({L"--uninstall", L"--data-dir", L"C:\\a"});
    CHECK(line.job == Job::Uninstall);
    CHECK_FALSE(line.forget);
    CHECK(line.dataDir);
    line = parseCommandLine({L"--uninstall", L"--forget"});
    CHECK(line.error.empty());
    CHECK(line.forget);
    // Never by accident.
    CHECK_FALSE(parseCommandLine({L"--forget"}).error.empty());
    CHECK_FALSE(parseCommandLine({L"--quit", L"--forget"}).error.empty());
    CHECK_FALSE(parseCommandLine({L"--quit", L"--uninstall"}).error.empty());
    CHECK(parseCommandLine({L"--is-running", L"--data-dir", L"C:\\a"}).job == Job::IsRunning);
    CHECK_FALSE(parseCommandLine({L"--is-running", L"--quit"}).error.empty());
}

TEST_CASE("command line") {
    CHECK(parseCommandLine({}).error.empty());
    CHECK_FALSE(parseCommandLine({}).dataDir);

    const auto good = parseCommandLine({L"--data-dir", L"C:\\Temp\\Å b"});
    CHECK(good.error.empty());
    REQUIRE(good.dataDir);
    CHECK(good.dataDir->native() == L"C:\\Temp\\Å b");

    // Never falls back to the user's real data.
    CHECK_FALSE(parseCommandLine({L"--data-dir"}).error.empty());
    CHECK_FALSE(parseCommandLine({L"--data-dir", L""}).error.empty());
    CHECK_FALSE(parseCommandLine({L"--data-dir", L"--other"}).error.empty());
    CHECK_FALSE(parseCommandLine({L"--data-dri", L"C:\\Temp"}).error.empty());
    CHECK(contains(parseCommandLine({L"--data-dri", L"C:\\Temp"}).error, L"--data-dri"));

    const auto tray = parseCommandLine({L"--tray", L"--elevated-for", L"S-1-5-7"});
    CHECK(tray.error.empty());
    CHECK(tray.tray);
    CHECK(tray.elevatedForUser == L"S-1-5-7");
    CHECK_FALSE(good.tray);
    CHECK(good.elevatedForUser.empty());
    CHECK_FALSE(parseCommandLine({L"--elevated-for"}).error.empty());
    CHECK_FALSE(parseCommandLine({L"--elevated-for", L"--tray"}).error.empty());
}

TEST_CASE("instance name: one for each data folder") {
    const std::wstring name = instanceName(L"C:\\Data\\Åäö");
    CHECK(name == instanceName(L"c:/data/x/../åÄÖ\\"));
    CHECK(name != instanceName(L"C:\\Data\\Åäö2"));
    CHECK(name.find(L'\\') == std::wstring::npos);
    CHECK(name.size() < 200);
}

TEST_CASE("instance name: the same for each path that leads to the folder") {
    const TempDir temp;
    const std::filesystem::path real = temp.path() / L"real Å";
    const std::filesystem::path link = temp.path() / L"link";
    std::filesystem::create_directory(real);
    // A junction, as symbolic links need special rights.
    const std::wstring command =
        L"mklink /J \"" + link.native() + L"\" \"" + real.native() + L"\" >nul";
    REQUIRE(_wsystem(command.c_str()) == 0);

    CHECK(instanceName(link) == instanceName(real));
    CHECK(instanceName(link.native() + L"\\") == instanceName(real));
    CHECK(instanceName(real) != instanceName(temp.path()));

    // Also before the app has made its folder, and the name stays the same after that.
    const std::wstring before = instanceName(link / L"new" / L"data");
    CHECK(before == instanceName(real / L"new" / L"data"));
    CHECK(before != instanceName(real));
    std::filesystem::create_directories(real / L"new" / L"data");
    CHECK(before == instanceName(real / L"new" / L"data"));
    CHECK(before == instanceName(link / L"new" / L"data"));
}

TEST_CASE("page: the helper") {
    const std::wstring usual = L"for a game that still pauses or goes silent · experimental";
    GamePage page = gamePage(savedRow({.helper = true}), nullptr, {});
    CHECK_FALSE(page.helper.enabled);  // Only for a game that is kept running.
    CHECK_FALSE(page.helper.checked);
    CHECK(page.helper.note == usual);

    page = gamePage(savedRow({.keepRunning = true}), nullptr, {});
    CHECK(page.helper.enabled);
    CHECK_FALSE(page.helper.checked);
    CHECK(page.helper.note == usual);

    const GameOptions on{.keepRunning = true, .helper = true};
    page = gamePage(savedRow(on, false), nullptr, {});
    CHECK(page.helper.checked);
    CHECK(page.helper.note == usual);
    GameStatus status;
    const auto noteFor = [&](gz::HelperState helper) {
        status.helper = helper;
        return gamePage(savedRow(on), &status, {}).helper.note;
    };
    CHECK(noteFor(gz::HelperState::Off) == usual);
    CHECK(noteFor(gz::HelperState::Starting) == L"loading…");
    CHECK(noteFor(gz::HelperState::Working) == L"loaded");
    CHECK(noteFor(gz::HelperState::AntiCheat) == L"not loaded: anti-cheat");
    CHECK(noteFor(gz::HelperState::Failed) ==
          L"could not be loaded · restarting your PC may help");

    const GameFacts facts{.antiCheat = L"BattlEye"};
    CHECK_FALSE(gamePage(savedRow(on), nullptr, facts).helper.enabled);
    CHECK_FALSE(gamePage(savedRow(on), nullptr, facts).helper.checked);
    CHECK(gamePage(savedRow({.keepRunning = true, .helper = true, .antiCheatAccepted = true}),
                   nullptr, facts).helper.checked);
}

TEST_CASE("page: the question before the helper is turned on") {
    CHECK(gz::helperWarning(std::nullopt).find(L"anti-cheat") == std::wstring::npos);
    CHECK(gz::helperWarning(L"BattlEye").find(L"(BattlEye). The helper is not loaded while that "
                                              L"runs.") != std::wstring::npos);
}

TEST_CASE("page: starting the game") {
    CHECK(pageHead(savedRow({}, false), nullptr, {}).button == PageButton::Start);
    CHECK(pageHead(savedRow({}, false), nullptr, {.starting = true}).button == PageButton::Starting);

    CHECK(gz::startError(ERROR_ELEVATION_REQUIRED) ==
          L"Steam runs as administrator, so unpauz0r must too. You can turn that on in the settings.");
    CHECK(gz::startError(ERROR_FILE_NOT_FOUND) == L"Its exe is not there any more.");
    CHECK(gz::startError(ERROR_ACCESS_DENIED).starts_with(L"Windows says: "));
}

TEST_CASE("page: a game started without Steam") {
    GameStatus status;
    status.withoutSteam = gz::GameOrigin{gz::GameOrigin::Kind::User};
    GamePage page = gamePage(savedRow({.keepRunning = true}), &status, kOnSteam);
    CHECK(page.controller.checked);
    CHECK(page.controller.note == L"started without Steam · close it and start it here");

    // Starting it in Steam would lead to the launcher again.
    status.withoutSteam = gz::GameOrigin{gz::GameOrigin::Kind::Launcher, L"Epic"};
    page = gamePage(savedRow({.keepRunning = true}), &status, kOnSteam);
    CHECK(page.controller.note == L"started by Epic · Steam gives it no controller");
}

TEST_CASE("list words") {
    const GameRow row = savedRow(kBoth);
    GameStatus status{.state = GameState::Fitted};
    CHECK(rowWord(row, &status) == RowWord{L"LG ULTRAGEAR", Tone::Accent});
    status.muted = true;
    CHECK(rowWord(row, &status) == RowWord{L"muted", Tone::Fg});
    status = {.state = GameState::NeedsScalingChoice, .scaled = true};
    CHECK(rowWord(row, &status) == RowWord{L"question", Tone::Warn});
    status.needsRestart = true;
    CHECK(rowWord(row, &status) == RowWord{L"restart it", Tone::Warn});
    status = {.state = GameState::NeedsAdmin, .needsAdmin = true};
    CHECK(rowWord(row, &status) == RowWord{L"administrator", Tone::Warn});
    status = {.state = GameState::Fitted, .controllerNeedsAdmin = true};
    CHECK(rowWord(row, &status) == RowWord{L"administrator", Tone::Warn});
    status = {.state = GameState::Fitted, .keepRunningPaused = true};
    CHECK(rowWord(row, &status) == RowWord{L"question", Tone::Warn});

    status = {.state = GameState::WaitingForMonitor};
    CHECK(rowWord(row, &status) == RowWord{L"LG ULTRAGEAR", Tone::Dim});
    CHECK(rowWord(savedRow(kBoth, false), nullptr) == RowWord{L"LG ULTRAGEAR", Tone::Dim});
}

TEST_CASE("list words: a game without a screen") {
    GameRow row = savedRow({}, false);
    row.monitor.reset();
    CHECK(rowWord(row, nullptr) == RowWord{L"not set up", Tone::Dim});
    row.options.keepRunning = true;
    CHECK(rowWord(row, nullptr) == RowWord{});
    row.options = {};
    row.saved = false;
    row.running = true;
    CHECK(rowWord(row, nullptr) == RowWord{L"not set up", Tone::Dim});
}

namespace {

PageHead headFor(const GameOptions& options, const GameStatus& status, bool running = true) {
    return pageHead(savedRow(options, running), running ? &status : nullptr, {});
}

}  // namespace

TEST_CASE("page head: a game that runs as it should") {
    GameStatus status{.state = GameState::Fitted};
    CHECK(headFor(kBoth, status) ==
          PageHead{L"running · on LG ULTRAGEAR · keeps going while you use other apps", Tone::Dim,
                   PageButton::Mute});
    status.muted = true;
    CHECK(headFor({.borderless = true}, status) ==
          PageHead{L"running · on LG ULTRAGEAR · muted", Tone::Dim, PageButton::Unmute});
    status = {};
    CHECK(headFor({}, status) == PageHead{L"running", Tone::Dim, PageButton::Mute});
    CHECK(pageHead(savedRow(kBoth), nullptr, {}) ==
          PageHead{L"running · keeps going while you use other apps", Tone::Dim, PageButton::Mute});
}

TEST_CASE("page head: a game that does not run") {
    CHECK(headFor(kBoth, {}, false) == PageHead{L"not running", Tone::Dim, PageButton::Start});
    CHECK(pageHead(savedRow(kBoth, false), nullptr, {.starting = true}) ==
          PageHead{L"starting…", Tone::Dim, PageButton::Starting});
}

TEST_CASE("page head: a game that is not where it should be") {
    const GameOptions options{.borderless = true};
    const auto lineFor = [&](GameState state) { return headFor(options, {.state = state}); };
    CHECK(lineFor(GameState::WaitingForWindow) ==
          PageHead{L"running · waits for its window", Tone::Dim, PageButton::Mute});
    CHECK(lineFor(GameState::WaitingForMonitor) ==
          PageHead{L"running · waits for LG ULTRAGEAR", Tone::Dim, PageButton::Mute});
    CHECK(lineFor(GameState::GaveUp) ==
          PageHead{L"running · it does not let itself be moved", Tone::Dim, PageButton::Mute});
    CHECK(lineFor(GameState::ExclusiveFullscreen) == lineFor(GameState::GaveUp));
}

TEST_CASE("page head: something for the user to do") {
    GameStatus status{.state = GameState::NeedsScalingChoice, .scaled = true};
    CHECK(headFor(kBoth, status) ==
          PageHead{L"running · waits for your answer · not on LG ULTRAGEAR yet", Tone::Warn,
                   PageButton::Mute});
    status.needsRestart = true;
    CHECK(headFor(kBoth, status) ==
          PageHead{L"running · close it and start it again", Tone::Warn, PageButton::Mute});
    status = {.state = GameState::NeedsAdmin, .needsAdmin = true};
    CHECK(headFor(kBoth, status) == PageHead{L"running · needs unpauz0r as administrator",
                                             Tone::Warn, PageButton::RunAsAdmin});
    // Nothing is turned on that would need it.
    CHECK(headFor({}, status) == PageHead{L"running", Tone::Dim, PageButton::Mute});
    status = {.state = GameState::Fitted, .controllerNeedsAdmin = true};
    CHECK(headFor(kBoth, status).button == PageButton::RunAsAdmin);
    status = {.state = GameState::Fitted, .keepRunningPaused = true};
    CHECK(headFor(kBoth, status) == PageHead{L"running · on LG ULTRAGEAR · waits for your answer",
                                             Tone::Warn, PageButton::Mute});
}

TEST_CASE("page: what to do about a game that Windows enlarges") {
    const GameFacts enlarged{.scaled = true};
    GamePage page = gamePage(savedRow(kBoth, false), nullptr, enlarged);
    CHECK(page.question == L"it would look blurry on LG ULTRAGEAR");
    CHECK(page.questionText.ends_with(L"from its next start."));
    CHECK_FALSE(page.canFixLater);
    CHECK(gamePage(savedRow({}, false), nullptr, enlarged).question.empty());
    GameStatus status{.state = GameState::NeedsScalingChoice, .scaled = true};
    page = gamePage(savedRow(kBoth), &status, {});
    CHECK(page.questionText.ends_with(L"then close it and start it again."));
    // The user has said that it is fine, but can still change that.
    status.state = GameState::Fitted;
    page = gamePage(savedRow({.borderless = true, .scalingAccepted = true}), &status, {});
    CHECK(page.question.empty());
    CHECK(page.canFixLater);
    CHECK(page.borderless.note == L"it can look blurry here, as Windows enlarges it");
    status.needsRestart = true;  // It is fixed.
    page = gamePage(savedRow(kBoth), &status, enlarged);
    CHECK(page.question.empty());
    CHECK_FALSE(page.canFixLater);
}

TEST_CASE("page: each option says what it does, unless there is something to know") {
    const GamePage page = gamePage(savedRow(kBoth), nullptr, kOnSteam);
    CHECK(page.onTitle == L"on LG ULTRAGEAR");
    for (const gz::OptionRow* const row :
         {&page.borderless, &page.lockMouse, &page.keepAbove, &page.keepRunning,
          &page.controller, &page.helper}) {
        CHECK_FALSE(row->note.empty());
    }
    GameRow without = savedRow({});
    without.monitor.reset();
    CHECK(gamePage(without, nullptr, {}).onTitle == L"on the screen");
    CHECK(gamePage(without, nullptr, {}).borderless.note == L"choose a screen first");
}

TEST_CASE("page: details of a game") {
    using Details = std::vector<std::pair<std::wstring, std::wstring>>;
    CHECK(gameDetails(savedRow({}), kOnSteam) == Details{{L"file", L"C:\\A\\a.exe"},
                                                         {L"engine", L"Unity"},
                                                         {L"Steam", L"found"},
                                                         {L"anti-cheat", L"none found"},
                                                         {L"picture", L"its icon"}});
    const GameFacts facts{.steam = {SteamMatch::Ambiguous}, .antiCheat = L"BattlEye"};
    const Details details = gameDetails(savedRow({}), facts);
    CHECK(details[2].second == L"several games lead to this one");
    CHECK(details[3].second == L"BattlEye");
    CHECK(gameDetails(savedRow({}), {})[2].second == L"not found");
}

TEST_CASE("page: without a game it says how to get one") {
    const std::wstring hint = L"start a game and it shows up here by itself, ready to be set up\n"
                              L"or add games without starting them";
    CHECK(gz::emptyPage(false, true, false) == gz::EmptyPage{L"looking for running games…", L"", false});
    CHECK(gz::emptyPage(true, false, false) == gz::EmptyPage{L"no games yet", hint, true});
    CHECK(gz::emptyPage(true, true, false) == gz::EmptyPage{L"pick a game in the list", hint, true});
    CHECK(gz::emptyPage(true, true, true) == gz::EmptyPage{L"nothing found", L"", false});
}

TEST_CASE("status line") {
    CHECK(gamesLine({}, 0) == L"no game running");
    CHECK(gamesLine({}, 1) == L"1 game running");
    const GameStatus asks{.state = GameState::NeedsScalingChoice, .scaled = true};
    CHECK(gamesLine({asks, {}}, 2) == L"2 games running · 1 question");
    CHECK(gamesLine({asks, {.keepRunningPaused = true}}, 2) == L"2 games running · 2 questions");
    GameStatus fixed = asks;
    fixed.needsRestart = true;
    CHECK(gamesLine({fixed}, 1) == L"1 game running");

    Settings settings;
    CHECK(shortcutLine(settings, true, L"1.2.3") ==
          L"administrator · Ctrl+Alt+P borderless · Ctrl+Alt+M mute · 1.2.3");
    CHECK(shortcutLine(settings, false, L"1.2.3") ==
          L"Ctrl+Alt+P borderless · Ctrl+Alt+M mute · 1.2.3");
    settings.shortcut = {};
    CHECK(shortcutLine(settings, false, L"1.2.3") == L"Ctrl+Alt+M mute · 1.2.3");
    settings.muteShortcut = {};
    CHECK(shortcutLine(settings, false, L"1.2.3") == L"1.2.3");
}

namespace {

std::vector<GameRow> someRows() {
    return {{.exePath = L"C:\\a.exe", .name = L"Alpha", .running = true},
            {.exePath = L"C:\\b.exe", .name = L"Beta", .saved = true},
            {.exePath = L"C:\\g.exe", .name = L"Gamma Ångström", .saved = true}};
}

}  // namespace

TEST_CASE("list items: groups, counts and folding") {
    using Items = std::vector<ListItem>;
    CHECK(listItems({}, L"", {}).empty());
    CHECK(listItems(someRows(), L"", {}) ==
          Items{{.isGroup = true, .group = GameGroup::Running, .count = 1},
                {.group = GameGroup::Running, .row = 0},
                {.isGroup = true, .group = GameGroup::Saved, .count = 2},
                {.group = GameGroup::Saved, .row = 1},
                {.group = GameGroup::Saved, .row = 2}});
    CHECK(listItems(someRows(), L"", {GameGroup::Saved}) ==
          Items{{.isGroup = true, .group = GameGroup::Running, .count = 1},
                {.group = GameGroup::Running, .row = 0},
                {.isGroup = true, .group = GameGroup::Saved, .count = 2, .folded = true}});
    CHECK(groupName(GameGroup::Saved) == L"saved");
}

TEST_CASE("list items: the filter") {
    using Items = std::vector<ListItem>;
    // Also in a group that is folded.
    CHECK(listItems(someRows(), L"MMA", {GameGroup::Saved}) ==
          Items{{.isGroup = true, .group = GameGroup::Saved, .count = 1},
                {.group = GameGroup::Saved, .row = 2}});
    CHECK(listItems(someRows(), L"å", {}).size() == 2);
    CHECK(listItems(someRows(), L"nothing like it", {}).empty());
}

TEST_CASE("a game whose sound needs a new start says so where it is seen") {
    GameRow row = savedRow({.borderless = true, .sound = true, .keepRunning = true});
    row.running = true;
    GameStatus status;
    status.state = GameState::Fitted;
    status.sound = SoundState::NextStart;
    CHECK(rowWord(row, &status) == RowWord{L"restart it", Tone::Warn});
    CHECK(pageHead(row, &status, {}) ==
          PageHead{L"running · close it and start it again for its sound", Tone::Warn, PageButton::Mute});
    status.muted = true;  // Then nobody misses it.
    CHECK(rowWord(row, &status) == RowWord{L"muted", Tone::Fg});
    CHECK(pageHead(row, &status, {}).tone == Tone::Dim);
    status.muted = false;
    row.options.sound = false;
    CHECK(pageHead(row, &status, {}).tone == Tone::Dim);
    // A fixed output needs no screen.
    row.output = OutputId{L"x", L"Headphones"};
    row.options.borderless = false;
    CHECK(rowWord(row, &status) == RowWord{L"restart it", Tone::Warn});
    CHECK(pageHead(row, &status, {}).tone == Tone::Warn);
}

TEST_CASE("outputs: those in use and the default come first") {
    const std::vector<SoundOutput> all{
        {L"tv", "GSM", 1, L"LG TV", L"NVIDIA"},
        {L"ifi", "", 0, L"Speakers", L"iFi"},
        {L"phones", "", 0, L"Headphones", L"Arctis", true},
        {L"chat", "", 0, L"Headset", L"Arctis"}};
    GameProfile game{.exePath = L"C:\\a.exe", .name = L"A"};
    // Saved with an old id, and still the same thing.
    game.output = OutputId{L"old", L"Speakers", L"iFi"};
    const auto labelsOf = [](const OutputOptions& options) {
        Labels result;
        for (const OutputOptions::Option& option : options.options) {
            result.push_back(option.label);
        }
        return result;
    };
    const Labels sorted{L"Headphones · Arctis", L"Speakers · iFi", L"Headset · Arctis", L"LG TV"};

    OutputOptions options = outputOptions(&all, {game}, std::nullopt);
    CHECK(options.known);
    CHECK(labelsOf(options) == sorted);
    CHECK(options.top == 2);
    CHECK_FALSE(options.selected);
    CHECK(options.options[1].id.id == L"ifi");

    options = outputOptions(&all, {game}, game.output);
    CHECK(labelsOf(options) == sorted);
    CHECK(options.selected == 1);

    const OutputId gone{L"x", L"Speakers", L"EVO4"};
    options = outputOptions(&all, {}, gone);
    REQUIRE(options.options.size() == 5);
    CHECK(options.options[4].label == L"Speakers · EVO4, not connected");
    CHECK(options.options[4].id == gone);
    CHECK(options.selected == 4);
    CHECK(options.top == 1);

    options = outputOptions(nullptr, {game}, gone);
    CHECK_FALSE(options.known);
    CHECK(labelsOf(options) == Labels{L"Speakers · EVO4"});
    CHECK(options.selected == 0);
    CHECK(outputOptions(nullptr, {}, std::nullopt).options.empty());

    CHECK(defaultOutputLabel(&all) == L"Headphones · Arctis");
    CHECK(defaultOutputLabel(nullptr).empty());
}

TEST_CASE("scaling: which games are asked about") {
    using Paths = std::vector<std::wstring>;
    GameStatus waits;
    waits.exePath = L"C:\\a.exe";
    waits.state = GameState::NeedsScalingChoice;
    GameStatus restart = waits;
    restart.exePath = L"C:\\b.exe";
    restart.needsRestart = true;
    GameStatus fine;
    fine.exePath = L"C:\\c.exe";
    fine.state = GameState::Fitted;
    std::set<std::wstring, PathLess> asked;
    CHECK(newQuestions({waits, restart, fine}, asked, {}) == Paths{L"C:\\a.exe"});
    CHECK(newQuestions({waits}, asked, {}).empty());  // Once for each run.
    CHECK(newQuestions({}, asked, {}).empty());       // It has ended.
    CHECK(asked.empty());
    // Those that were changed with many others wait on their own page.
    CHECK(newQuestions({waits}, asked, {L"c:\\A.exe"}).empty());
    CHECK(newQuestions({waits}, asked, {}) == Paths{L"C:\\a.exe"});
}

TEST_CASE("sound: where unpauz0r sends it") {
    GameProfile game{.exePath = L"C:\\a.exe", .name = L"A", .monitor = dell};
    game.options = {.borderless = true, .sound = true};
    CHECK(soundPlace(game) == screenLabel(dell));
    game.options.borderless = false;
    CHECK(soundPlace(game).empty());
    setSound(game, SoundFrom::Fixed, OutputId{L"x", L"Speakers", L"Realtek(R) Audio"});
    CHECK(soundPlace(game) == L"Speakers · Realtek(R) Audio");
    setSound(game, SoundFrom::WindowsDefault);
    game.options.borderless = true;
    CHECK(soundPlace(game).empty());
}

TEST_CASE("note: the sound of a game that has to be started again") {
    CHECK(gz::soundNoteText(L"Balatro", L"LG TV") ==
          gz::NoteText{L"Balatro's sound is not on LG TV",
                       L"It only picks its output when it starts. Close it and start it again."});
}

TEST_CASE("settings page: what opens the launcher") {
    CHECK(settingsPage({}, {}).launcherButtons == LauncherButtons::Select);
    CHECK(contains(settingsPage({}, {}).launcherNote, L"again closes it"));
    for (const LauncherButtons buttons : {LauncherButtons::Start, LauncherButtons::StartAndSelect}) {
        const SettingsPage page = settingsPage({.launcherButtons = buttons}, {});
        CHECK(page.launcherButtons == buttons);
        CHECK(contains(page.launcherNote, L"Steam"));  // It changes its layout with Start.
    }
}

TEST_CASE("settings page: the launcher and its screen") {
    CHECK(settingsPage({}, {}).launcher);
    CHECK_FALSE(settingsPage({.launcher = false}, {}).launcher);
    const std::vector<Monitor> connected{{{"GSM", 1, 5, 28933, L"LG TV"}, nullptr, {0, 0, 1920, 1080}, true}};
    MonitorOptions options = launcherScreens(&connected, std::nullopt);
    REQUIRE(options.options.size() == 2);
    CHECK(options.options[0].label == L"the screen most games are set to");
    CHECK(options.selected == 0);
    options = launcherScreens(&connected, connected[0].id);
    CHECK(options.selected == 1);
}

TEST_CASE("page: which picture a game has") {
    GameRow row = savedRow({});
    CHECK(gameDetails(row, {.cover = L"C:\\c.jpg"})[4].second == L"Steam's cover");
    row.picture = L"1.png";
    CHECK(gameDetails(row, {.cover = L"C:\\c.jpg"})[4].second == L"your own");
    const auto rows = mergeGames({{.exePath = L"C:\\a.exe"}},
                                 {{.exePath = L"C:\\a.exe", .picture = L"1.png"}, {.exePath = L"C:\\b.exe", .picture = L"2.png"}});
    REQUIRE(rows.size() == 2);
    CHECK(rows[0].picture == L"1.png");
    CHECK(rows[1].picture == L"2.png");
}

TEST_CASE("page: a game whose file is gone") {
    const GameRow row = savedRow(kBoth, false);
    GameFacts facts{.isGone = true};
    CHECK(pageHead(row, nullptr, facts) == PageHead{L"its file is gone", Tone::Warn, PageButton::ChooseFile});
    CHECK(rowWord(row, nullptr, facts) == RowWord{L"file is gone", Tone::Warn});
    facts.movedTo = L"D:\\Games\\Balatro\\Balatro.exe";
    CHECK(pageHead(row, nullptr, facts) ==
          PageHead{L"its file is gone · one like it is in D:\\Games\\Balatro", Tone::Warn,
                   PageButton::UseMoved});
}

TEST_CASE("page: the other picture that a game can have") {
    const GameFacts withCover{.cover = L"C:\\c.jpg"};
    GameRow row = savedRow({}, false);
    CHECK(otherPicture(row, {}).empty());
    CHECK(otherPicture(row, withCover) == L"Use Its Icon");
    row.picture = gz::kIconOnly;
    CHECK(otherPicture(row, withCover) == L"Use Steam's Cover");
    CHECK(gameDetails(row, withCover)[4].second == L"its icon");
    CHECK(otherPicture(row, {}).empty());
    row.picture = L"1a.png";
    CHECK(otherPicture(row, withCover) == L"Use the Game's");
    CHECK(otherPicture(row, {}) == L"Use the Game's");
}
