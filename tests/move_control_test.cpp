#include "app/move_control.h"

#include "temp_dir.h"

#include <doctest/doctest.h>
#include <windows.h>

#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

using namespace gz;

namespace {

using Kind = SoundChoice::Kind;

const MonitorId kMsi{"MSI", 1, 10, 1, L"MSI G241"};
const MonitorId kAsus{"AUS", 2, 5, 2, L"ASUS VN247"};
const MonitorId kTv{"GSM", 3, 5, 3, L"LG TV"};
const MonitorId kSamsung{"SAM", 4, 5, 4, L"SAMSUNG TV"};
constexpr size_t kFromMsi = 0, kFromAsus = 1, kFromTv = 2, kFromGone = 3, kFromNone = 4, kFromAll = 5;
constexpr size_t kToMsi = 0, kToAsus = 1, kToTv = 2;

Monitor at(const MonitorId& id, LONG left) {
    return {id, nullptr, {left, 0, left + 1920, 1080}, left == 0};
}

// The rest of the app. Three games on the TV, one of them not filling it, one on the MSI, one on a
// screen that is gone, and one without.
struct App {
    App() {
        store.load();
        add(L"Alpha", kTv, {.borderless = true, .sound = true});
        add(L"beta", kTv, {.borderless = true});
        add(L"Gamma", kTv, {.sound = true});
        add(L"Delta", kMsi, {.borderless = true});
        add(L"Epsilon", kSamsung, {.borderless = true});
        add(L"Zeta", std::nullopt);
    }
    void add(const std::wstring& name, std::optional<MonitorId> monitor, GameOptions options = {}) {
        GameProfile game;
        game.exePath = exe(name);
        game.name = name;
        game.monitor = std::move(monitor);
        game.options = options;
        REQUIRE(store.upsert(game));
    }
    static std::wstring exe(const std::wstring& name) { return L"C:\\" + name + L".exe"; }
    const GameProfile& game(const std::wstring& name) const {
        const GameProfile* const found = findGame(store.games(), exe(name));
        REQUIRE(found != nullptr);
        return *found;
    }
    std::wstring screenOf(const std::wstring& name) const {
        const auto& monitor = game(name).monitor;
        return monitor ? monitor->label : L"";
    }
    std::wstring detailOf(const std::wstring& name) {
        for (const MovePage::Row& row : control.page().rows) {
            if (row.name == name) {
                return row.detail;
            }
        }
        return L"not in the list";
    }
    void breakFile() const { std::ofstream(store.gamesPath(), std::ios::binary) << "changed"; }

    TempDir folder;
    Store store{folder.path()};
    std::optional<std::vector<Monitor>> screens{{at(kMsi, 0), at(kAsus, 1920), at(kTv, 3840)}};
    std::optional<std::vector<SoundOutput>> outputs{
        {{L"tv", "GSM", 3, L"LG TV", L"NVIDIA"},
         {L"msi", "MSI", 1, L"MSI G241", L"NVIDIA"},
         {L"phones", "", 0, L"Headphones", L"Arctis", true}}};
    std::vector<std::vector<GameChange>> changed;
    std::vector<std::wstring> told;
    MoveControl control{store,
                        {.monitors = [this] { return screens ? &*screens : nullptr; },
                         .outputs = [this] { return outputs ? &*outputs : nullptr; },
                         .changed = [this](const auto& changes) { changed.push_back(changes); },
                         .tell = [this](const std::wstring& heading,
                                        const std::wstring& text) { told.push_back(heading + L"|" + text); }}};
};

size_t chosenOf(const std::vector<MovePage::Tile>& tiles) {
    size_t chosen = tiles.size();
    for (size_t i = 0; i < tiles.size(); ++i) {
        if (tiles[i].chosen) {
            CHECK(chosen == tiles.size());
            chosen = i;
        }
    }
    return chosen;
}

}  // namespace

TEST_CASE("move page: at first") {
    App app;
    const MovePage page = app.control.page();
    REQUIRE(page.from.size() == 6);
    REQUIRE(page.to.size() == 3);
    CHECK(chosenOf(page.from) == kFromTv);
    CHECK(chosenOf(page.to) == 3);
    CHECK(page.fill == FillChoice::Keep);
    CHECK(page.sound == Kind::Keep);
    CHECK_FALSE(page.canMove);
    CHECK_FALSE(page.canSwap);
    CHECK(page.button == L"Nothing to Move");
    CHECK(page.swap == L"Swap Two Screens");
    CHECK(page.empty == L"choose where the games go");
    CHECK(page.done.empty());
    CHECK(page == app.control.page());

    CHECK(page.from[kFromTv].name == L"LG TV");
    CHECK(page.from[kFromTv].detail == L"3 games");
    CHECK(page.from[kFromAsus].detail == L"0 games");
    CHECK(page.from[kFromGone].detail == L"1 game · not connected");
    CHECK(page.from[kFromGone].warn);
    CHECK(page.from[kFromGone].dashed);
    CHECK(page.from[kFromNone].dashed);
    CHECK_FALSE(page.from[kFromAll].dashed);
    CHECK(page.from[kFromAll].detail == L"6 games");
    CHECK(page.to[kToAsus].name == L"ASUS VN247");
    CHECK(page.to[kToAsus].detail == L"1920 × 1080");
}

TEST_CASE("move page: at first without a game on a screen") {
    App app;
    for (const wchar_t* const name : {L"Alpha", L"beta", L"Gamma", L"Delta"}) {
        REQUIRE(app.store.remove(App::exe(name)));
    }
    const MovePage page = app.control.page();
    CHECK(chosenOf(page.from) == page.from.size() - 1);
}

TEST_CASE("move page: before the screens are known") {
    App app;
    SUBCASE("not yet") { app.screens.reset(); }
    SUBCASE("Windows cannot tell") { app.screens->clear(); }
    const MovePage page = app.control.page();
    CHECK(page.from.empty());
    CHECK(page.empty == L"looking for your screens…");
    CHECK_FALSE(page.canMove);
    app.control.chooseSource(0);
    app.control.chooseTarget(0);
    app.control.move();
    app.control.swap();
    app.control.undo();
    CHECK(app.changed.empty());
}

TEST_CASE("move page: what it says about a move") {
    App app;
    app.control.page();
    app.control.chooseTarget(kToMsi);
    MovePage page = app.control.page();
    CHECK(page.canMove);
    CHECK(page.title == L"these games move");
    CHECK(page.button == L"Move 3 Games to MSI G241");
    CHECK(page.empty.empty());
    CHECK(page.canSwap);
    CHECK(page.swap == L"Swap LG TV and MSI G241");
    CHECK(page.swapNote == L"swap: 3 games go to MSI G241, 1 goes to LG TV");
    CHECK(page.fillKeepNote == L"2 of these have it on, 1 off");
    CHECK(page.fillNote == L"1 of these does not fill the screen · it stays where it opens");
    CHECK(page.soundKeepNote == L"1 follows to MSI G241 · 2 use the Windows default");
    CHECK(page.soundScreenNote == L"MSI G241");
    CHECK_FALSE(page.soundScreenWarns);
    CHECK(page.soundDefaultNote == L"now Headphones · Arctis");
    CHECK(page.soundNote == L"1 of these uses the Windows default until it fills the screen");
    REQUIRE(page.rows.size() == 3);
    CHECK(page.rows[0].name == L"Alpha");
    CHECK(page.rows[1].name == L"beta");
    CHECK(page.rows[0].detail == L"LG TV → MSI G241 · sound: MSI G241");
    CHECK(page.rows[1].detail == L"LG TV → MSI G241 · sound: Windows default");
    CHECK(page.rows[2].detail == L"LG TV → MSI G241 · sound: Windows default");

    app.control.chooseFill(FillChoice::On);
    page = app.control.page();
    CHECK(page.fillNote.empty());
    CHECK(page.soundNote.empty());
    CHECK(page.soundKeepNote == L"2 follow to MSI G241 · 1 uses the Windows default");
    CHECK(app.detailOf(L"Gamma") == L"LG TV → MSI G241 · fill on · sound: MSI G241");

    app.control.chooseFill(FillChoice::Off);
    page = app.control.page();
    CHECK(page.fillNote == L"3 of these do not fill the screen · they stay where they open");
    CHECK_FALSE(page.canUseScreen);
    CHECK(page.soundScreenNote == L"needs fill the screen");
    CHECK(page.soundKeepNote == L"3 use the Windows default");
    CHECK(app.detailOf(L"Alpha") == L"LG TV → MSI G241 · fill off · sound: Windows default");
}

TEST_CASE("move page: a screen without sound, or that is not sure") {
    App app;
    app.control.page();
    CHECK(app.control.page().soundScreenNote == L"choose a screen first");
    CHECK(app.control.page().soundKeepNote == L"1 follows to its screen · 2 use the Windows default");
    app.control.chooseTarget(kToAsus);
    CHECK(app.control.page().soundScreenNote == L"this screen has no sound output");
    CHECK(app.control.page().soundScreenWarns);
    app.outputs->push_back({L"asus 1", "AUS", 2, L"ASUS VN247"});
    CHECK_FALSE(app.control.page().soundScreenWarns);
    app.outputs->push_back({L"asus 2", "AUS", 2, L"ASUS VN247"});
    CHECK(app.control.page().soundScreenNote == L"several screens of this model are connected");
    app.outputs.reset();
    CHECK_FALSE(app.control.page().soundScreenWarns);
    CHECK(app.control.page().soundDefaultNote.empty());
}

TEST_CASE("move page: on the same screen only the options change") {
    App app;
    app.control.page();
    app.control.chooseTarget(kToTv);
    MovePage page = app.control.page();
    CHECK(page.empty == L"nothing would change");
    CHECK_FALSE(page.canMove);
    CHECK_FALSE(page.canSwap);
    app.control.chooseFill(FillChoice::On);
    page = app.control.page();
    CHECK(page.button == L"Change 1 Game");
    CHECK(page.title == L"these games change");
    CHECK(app.detailOf(L"Gamma") == L"fill on · sound: LG TV");
    app.control.move();
    CHECK(app.control.page().done == L"1 game changed");
}

TEST_CASE("move page: a source without games") {
    App app;
    app.control.page();
    app.control.chooseTarget(kToTv);
    app.control.chooseSource(kFromAsus);
    const MovePage page = app.control.page();
    CHECK(page.empty == L"no games are set to ASUS VN247");
    CHECK(page.fillKeepNote.empty());
    CHECK(page.soundKeepNote.empty());
    CHECK(page.canSwap);
    CHECK(page.swapNote == L"swap: 3 games go to ASUS VN247");
}

TEST_CASE("move page: fill is on for games without a screen, unless the user has chosen") {
    App app;
    app.control.page();
    app.control.chooseTarget(kToMsi);
    app.control.chooseSource(kFromNone);
    CHECK(app.control.page().fill == FillChoice::On);
    CHECK(app.detailOf(L"Zeta") == L"no screen → MSI G241 · fill on · sound: Windows default");
    app.control.chooseSource(kFromTv);
    CHECK(app.control.page().fill == FillChoice::Keep);
    app.control.chooseFill(FillChoice::Off);
    app.control.chooseSource(kFromNone);
    CHECK(app.control.page().fill == FillChoice::Off);
}

TEST_CASE("move page: sound") {
    App app;
    app.control.page();
    app.control.chooseTarget(kToMsi);
    SUBCASE("always from one output") {
        app.control.chooseSound(Kind::Fixed);
        MovePage page = app.control.page();
        CHECK(page.sound == Kind::Fixed);
        CHECK(page.empty == L"pick an output");
        CHECK_FALSE(page.canMove);
        REQUIRE(page.outputs.options.size() == 3);
        CHECK(page.outputs.top == 1);
        app.control.chooseOutput(page.outputs.options[0].id);
        page = app.control.page();
        CHECK(page.outputs.selected == 0);
        CHECK(app.detailOf(L"Alpha") == L"LG TV → MSI G241 · sound: Headphones · Arctis");
        app.control.move();
        CHECK(app.game(L"Alpha").output->id == L"phones");
        CHECK(app.game(L"Gamma").output->id == L"phones");
        app.control.chooseSource(kFromMsi);
        CHECK(app.control.page().soundKeepNote ==
              L"1 uses the Windows default · 3 stay on their own output");
    }
    SUBCASE("choosing an output is enough") {
        app.control.chooseOutput(app.control.page().outputs.options[1].id);
        CHECK(app.control.page().sound == Kind::Fixed);
        CHECK(app.control.page().canMove);
    }
    SUBCASE("of the screen is kept while fill is off, and saved") {
        app.control.chooseSound(Kind::Screen);
        app.control.chooseFill(FillChoice::Off);
        const MovePage page = app.control.page();
        CHECK(page.sound == Kind::Screen);
        CHECK_FALSE(page.canUseScreen);
        CHECK(page.soundNote == L"3 of these use the Windows default until they fill the screen");
        app.control.move();
        CHECK(app.game(L"beta").options.sound);
        CHECK_FALSE(app.game(L"beta").options.borderless);
    }
    SUBCASE("the default of Windows") {
        app.control.chooseSound(Kind::WindowsDefault);
        app.control.move();
        CHECK_FALSE(app.game(L"Alpha").options.sound);
    }
}

TEST_CASE("move page: moving, and undo") {
    App app;
    app.control.page();
    app.control.chooseTarget(kToMsi);
    app.control.chooseFill(FillChoice::On);
    app.control.chooseSound(Kind::Screen);
    app.control.move();
    REQUIRE(app.changed.size() == 1);
    CHECK(app.changed[0].size() == 3);
    CHECK(app.told.empty());
    CHECK(app.screenOf(L"Alpha") == L"MSI G241");
    CHECK(app.game(L"Gamma").options.borderless);
    MovePage page = app.control.page();
    CHECK(page.done == L"3 games moved to MSI G241");
    CHECK(page.from[kFromMsi].detail == L"4 games");
    CHECK(page.from[kFromTv].detail == L"0 games");
    CHECK(chosenOf(page.from) == kFromTv);
    CHECK(chosenOf(page.to) == kToMsi);
    CHECK(page.fill == FillChoice::Keep);
    CHECK(page.sound == Kind::Keep);
    CHECK(page.empty == L"no games are set to LG TV");
    Store again(app.folder.path());
    again.load();
    CHECK(findGame(again.games(), App::exe(L"Alpha"))->monitor->label == L"MSI G241");

    SUBCASE("undo") {
        app.control.undo();
        CHECK(app.changed.size() == 2);
        CHECK(app.screenOf(L"Alpha") == L"LG TV");
        CHECK(app.screenOf(L"Delta") == L"MSI G241");
        CHECK_FALSE(app.game(L"Gamma").options.borderless);
        CHECK_FALSE(app.game(L"beta").options.sound);
        CHECK(app.control.page().done.empty());
        app.control.undo();
        CHECK(app.changed.size() == 2);
    }
    SUBCASE("a second move is what can be undone then") {
        app.control.chooseSource(kFromGone);
        app.control.move();
        CHECK(app.control.page().done == L"1 game moved to MSI G241");
        app.control.undo();
        CHECK(app.screenOf(L"Epsilon") == L"SAMSUNG TV");
        CHECK(app.screenOf(L"Alpha") == L"MSI G241");
    }
    SUBCASE("there is no undo if the user has changed all of them") {
        for (const wchar_t* const name : {L"Alpha", L"beta", L"Gamma"}) {
            GameProfile game = app.game(name);
            game.monitor = kAsus;
            REQUIRE(app.store.upsert(game));
        }
        CHECK(app.control.page().done.empty());
    }
}

TEST_CASE("move page: swap") {
    App app;
    app.control.page();
    app.control.chooseTarget(kToMsi);
    app.control.chooseFill(FillChoice::Off);
    app.control.swap();
    CHECK(app.screenOf(L"Alpha") == L"MSI G241");
    CHECK(app.screenOf(L"Delta") == L"LG TV");
    CHECK(app.game(L"Alpha").options.borderless);  // Only the screens.
    CHECK(app.control.page().done == L"LG TV and MSI G241 swapped");
    app.control.undo();
    CHECK(app.screenOf(L"Alpha") == L"LG TV");
    CHECK(app.screenOf(L"Delta") == L"MSI G241");
}

TEST_CASE("move page: a target that is unplugged before the click") {
    App app;
    app.control.page();
    app.control.chooseTarget(kToMsi);
    REQUIRE(app.control.page().canMove);
    app.screens->erase(app.screens->begin());
    app.control.move();
    app.control.swap();
    CHECK(app.changed.empty());
    CHECK(app.screenOf(L"Alpha") == L"LG TV");
    const MovePage page = app.control.page();
    CHECK(chosenOf(page.to) == page.to.size());
    CHECK(page.empty == L"choose where the games go");
}

TEST_CASE("move page: a source that is unplugged, and comes back") {
    App app;
    app.control.page();
    app.control.chooseTarget(kToMsi);
    const std::vector<Monitor> all = *app.screens;
    SUBCASE("with games it is still the source") {
        app.screens->pop_back();
        MovePage page = app.control.page();
        REQUIRE(chosenOf(page.from) < page.from.size());
        CHECK(page.from[chosenOf(page.from)].name == L"LG TV");
        CHECK(page.from[chosenOf(page.from)].warn);
        CHECK_FALSE(page.canSwap);
        CHECK(page.button == L"Move 3 Games to MSI G241");
        app.screens = all;
        CHECK(chosenOf(app.control.page().from) == kFromTv);
    }
    SUBCASE("without games another one is") {
        app.control.chooseSource(kFromAsus);
        app.screens->erase(app.screens->begin() + 1);
        const MovePage page = app.control.page();
        CHECK(page.from[chosenOf(page.from)].name == L"LG TV");
    }
    SUBCASE("while Windows cannot tell, the choice waits") {
        app.control.chooseSource(kFromAsus);
        app.screens->clear();
        app.control.page();
        app.screens = all;
        CHECK(chosenOf(app.control.page().from) == kFromAsus);
        CHECK(chosenOf(app.control.page().to) == kToMsi);
    }
}

TEST_CASE("move page: what cannot be saved changes nothing") {
    App app;
    app.control.page();
    app.control.chooseTarget(kToMsi);
    app.control.move();
    app.control.chooseSource(kFromGone);
    app.breakFile();
    app.control.move();
    REQUIRE(app.told.size() == 1);
    CHECK(app.told[0].starts_with(L"not saved|No game was changed."));
    CHECK(app.told[0].find(L"has changed since unpauz0r read it") != std::wstring::npos);
    CHECK(app.changed.size() == 1);
    CHECK(app.screenOf(L"Epsilon") == L"SAMSUNG TV");
    CHECK(app.control.page().done == L"3 games moved to MSI G241");
    app.control.undo();
    CHECK(app.told.size() == 2);
    CHECK(app.control.page().done == L"3 games moved to MSI G241");
}

TEST_CASE("move page: a game that comes or goes meanwhile") {
    App app;
    app.control.page();
    app.control.chooseTarget(kToMsi);
    app.add(L"New", kTv);
    CHECK(app.control.page().button == L"Move 4 Games to MSI G241");
    REQUIRE(app.store.remove(App::exe(L"New")));
    REQUIRE(app.store.remove(App::exe(L"Alpha")));
    CHECK(app.control.page().button == L"Move 2 Games to MSI G241");
}

TEST_CASE("move page: a TV that is on another port now") {
    App app;
    MonitorId otherPort = kTv;
    otherPort.targetId = 99;
    app.add(L"Old port", otherPort);
    MovePage page = app.control.page();
    size_t gone = 0;
    while (page.from[gone].name != L"LG TV" || !page.from[gone].warn) {
        REQUIRE(++gone < page.from.size());
    }
    app.control.chooseSource(gone);
    app.control.chooseTarget(kToTv);
    page = app.control.page();
    CHECK(chosenOf(page.from) == gone);
    CHECK(page.button == L"Move 1 Game to LG TV");
    app.control.move();
    CHECK(app.game(L"Old port").monitor->targetId == kTv.targetId);
}

TEST_CASE("move page: picking the output that is still in the field chooses it again") {
    App app;
    const MovePage page = app.control.page();
    const OutputId phones = page.outputs.options[0].id;
    app.control.chooseOutput(phones);
    app.control.chooseSound(Kind::WindowsDefault);
    app.control.chooseOutput(phones);
    CHECK(app.control.page().sound == Kind::Fixed);
    CHECK(app.control.page().outputs.selected == 0);
}

TEST_CASE("move page: says so if the new screen has no sound") {
    App app;
    app.control.page();
    app.control.chooseTarget(kToAsus);
    MovePage page = app.control.page();
    CHECK(page.soundKeepNote == L"3 use the Windows default");
    CHECK(page.soundNote == L"this screen has no sound output · they use the Windows default");
    CHECK(app.detailOf(L"Alpha") == L"LG TV → ASUS VN247 · sound: Windows default");
    app.control.chooseSound(Kind::WindowsDefault);
    CHECK(app.control.page().soundNote.empty());
    app.control.chooseSound(Kind::Keep);
    app.outputs.reset();  // Not known yet, so nothing is claimed.
    CHECK(app.detailOf(L"Alpha") == L"LG TV → ASUS VN247 · sound: ASUS VN247");
}

TEST_CASE("move page: one of two alike is unplugged") {
    App app;
    MonitorId twin = kTv;
    twin.targetId = 7;
    app.screens->push_back(at(twin, 5760));
    const auto kindOf = [&] {
        const MovePage page = app.control.page();
        const MovePage::Tile& tile = page.from[chosenOf(page.from)];
        return tile.warn ? L"gone " + tile.detail : tile.name + L" " + tile.detail;
    };
    app.control.page();
    SUBCASE("the one with the games") {
        app.control.chooseSource(kFromTv);
        app.screens->erase(app.screens->begin() + 2);
        CHECK(kindOf() == L"gone 3 games · not connected");
    }
    SUBCASE("the one without: the source is not the other one, but the usual one") {
        app.control.chooseSource(3);
        app.control.chooseTarget(kToMsi);
        app.screens->pop_back();
        CHECK(kindOf() == L"LG TV 3 games");
    }
}

TEST_CASE("move: games that were moved wait on their own page") {
    GameProfile fills;
    fills.exePath = L"C:\\a.exe";
    fills.options.borderless = true;
    GameProfile not_;
    not_.exePath = L"C:\\b.exe";
    std::set<std::wstring, PathLess> quiet;
    std::set<std::wstring, PathLess> askAbout{L"C:\\a.exe", L"C:\\b.exe", L"C:\\c.exe"};
    stayOnPage({{fills, fills}, {not_, not_}}, quiet, askAbout);
    CHECK(quiet == std::set<std::wstring, PathLess>{L"C:\\a.exe"});
    CHECK(askAbout == std::set<std::wstring, PathLess>{L"C:\\b.exe", L"C:\\c.exe"});
}
