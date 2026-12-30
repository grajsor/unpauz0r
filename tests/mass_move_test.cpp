#include "app/mass_move.h"

#include <doctest/doctest.h>

#include <string>
#include <vector>

using namespace gz;

namespace {

using Kind = MoveSource::Kind;
using Names = std::vector<std::wstring>;

const MonitorId kMsi{"MSI", 1, 10, 1, L"MSI G241"};
const MonitorId kAsus{"AUS", 2, 5, 2, L"ASUS VN247"};
const MonitorId kTv{"GSM", 3, 5, 3, L"LG TV"};
const MonitorId kSamsung{"SAM", 4, 5, 4, L"SAMSUNG TV"};
const OutputId kPhones{L"phones", L"Headphones", L"Arctis"};

Monitor at(const MonitorId& id, LONG left) {
    return {id, nullptr, {left, 0, left + 1920, 1080}, left == 0};
}
const std::vector<Monitor> kScreens{at(kMsi, 0), at(kAsus, 1920), at(kTv, 3840)};

GameProfile game(const wchar_t* name, std::optional<MonitorId> monitor, GameOptions options = {}) {
    GameProfile made;
    made.exePath = L"C:\\" + std::wstring(name) + L".exe";
    made.name = name;
    made.monitor = std::move(monitor);
    made.options = options;
    return made;
}

const std::vector<GameProfile> kGames{
    game(L"a", kTv, {.borderless = true, .sound = true}), game(L"b", kMsi, {.borderless = true}),
    game(L"c", kTv), game(L"d", kSamsung, {.borderless = true}), game(L"e", std::nullopt)};

MoveSource from(Kind kind, std::optional<MonitorId> id = {}) { return {.kind = kind, .id = id}; }

Names namesOf(const std::vector<GameChange>& changes) {
    Names names;
    for (const GameChange& change : changes) {
        CHECK(change.before.exePath == change.after.exePath);
        names.push_back(change.after.name);
    }
    return names;
}
Names namesOf(const std::vector<GameProfile>& games) {
    Names names;
    for (const GameProfile& one : games) {
        names.push_back(one.name);
    }
    return names;
}

}  // namespace

TEST_CASE("move: where games can come from") {
    const std::vector<MoveSource> all = moveSources(kGames, kScreens);
    REQUIRE(all.size() == 6);
    const auto is = [&](size_t i, Kind kind, const wchar_t* label, size_t games) {
        CAPTURE(i);
        CHECK(all[i].kind == kind);
        CHECK(all[i].label == label);
        CHECK(all[i].games == games);
        CHECK(all[i].bounds.has_value() == (kind == Kind::Screen));
        CHECK(all[i].id.has_value() == (kind == Kind::Screen || kind == Kind::Gone));
    };
    is(0, Kind::Screen, L"MSI G241", 1);
    is(1, Kind::Screen, L"ASUS VN247", 0);
    is(2, Kind::Screen, L"LG TV", 2);
    is(3, Kind::Gone, L"SAMSUNG TV", 1);
    is(4, Kind::NoScreen, L"no screen", 1);
    is(5, Kind::All, L"all games", 5);

    SUBCASE("without games there is nothing that is gone or has no screen") {
        const std::vector<MoveSource> none = moveSources({}, kScreens);
        REQUIRE(none.size() == 4);
        CHECK(none[3].kind == Kind::All);
        CHECK(none[3].games == 0);
    }
    SUBCASE("those of one model that are gone are one") {
        MonitorId otherPort = kSamsung;
        otherPort.targetId = 99;
        std::vector<GameProfile> games = kGames;
        games.push_back(game(L"f", otherPort));
        const std::vector<MoveSource> sources = moveSources(games, kScreens);
        REQUIRE(sources.size() == 6);
        CHECK(sources[3].games == 2);
        CHECK(namesOf(gamesOf(sources[3], games, kScreens)) == Names{L"d", L"f"});
    }
}

TEST_CASE("move: twins have their own games") {
    MonitorId second = kTv;
    second.targetId = 7;
    const std::vector<Monitor> twins{at(kTv, 0), at(second, 1920)};
    const std::vector<GameProfile> games{game(L"a", kTv), game(L"b", second), game(L"c", second)};
    const std::vector<MoveSource> sources = moveSources(games, twins);
    REQUIRE(sources.size() == 3);
    CHECK(sources[0].games == 1);
    CHECK(sources[1].games == 2);
    CHECK(sources[0].label != sources[1].label);
    CHECK_FALSE(sameSource(sources[0], sources[1]));
    CHECK(namesOf(gamesOf(sources[1], games, twins)) == Names{L"b", L"c"});
    CHECK(namesOf(plannedChanges({.source = sources[1], .target = kTv}, games, twins)) ==
          Names{L"b", L"c"});
}

TEST_CASE("move: a screen that is mirrored now is not gone") {
    MonitorId mirrored = kTv;
    mirrored.targetId |= 0x04000000;
    const std::vector<MoveSource> sources = moveSources({game(L"a", mirrored)}, kScreens);
    REQUIRE(sources.size() == 4);
    CHECK(sources[2].games == 1);
    CHECK(sameSource(from(Kind::Screen, mirrored), from(Kind::Screen, kTv)));
}

TEST_CASE("move: the same source, whatever it is called") {
    const std::vector<MoveSource> all = moveSources(kGames, kScreens);
    for (size_t i = 0; i < all.size(); ++i) {
        for (size_t j = 0; j < all.size(); ++j) {
            CHECK(sameSource(all[i], all[j]) == (i == j));
        }
    }
    CHECK(sameSource(from(Kind::All), all.back()));
}

TEST_CASE("move: only the games for which something changes") {
    SUBCASE("those that are there already are not") {
        MonitorId mirrored = kTv;
        mirrored.targetId |= 0x04000000;
        std::vector<GameProfile> games = kGames;
        games.push_back(game(L"f", mirrored));
        const auto changes = plannedChanges({.source = from(Kind::All), .target = kTv}, games, kScreens);
        CHECK(namesOf(changes) == Names{L"b", L"d", L"e"});
        for (const GameChange& change : changes) {
            CHECK(change.after.monitor->targetId == kTv.targetId);
        }
    }
    SUBCASE("a screen's games go to another one") {
        const auto changes =
            plannedChanges({.source = from(Kind::Screen, kTv), .target = kMsi}, kGames, kScreens);
        REQUIRE(namesOf(changes) == Names{L"a", L"c"});
        CHECK(changes[0].before.monitor->product == kTv.product);
        CHECK(changes[0].after.monitor->product == kMsi.product);
        CHECK(changes[0].after.options == changes[0].before.options);
    }
    SUBCASE("without a target, or with one that is gone, nothing does") {
        CHECK(plannedChanges({.source = from(Kind::All)}, kGames, kScreens).empty());
        CHECK(plannedChanges({.source = from(Kind::All), .target = kSamsung}, kGames, kScreens).empty());
        CHECK(plannedChanges({.source = from(Kind::All), .target = kTv}, kGames, {}).empty());
    }
    SUBCASE("on the same screen only the options do") {
        Move move{.source = from(Kind::Screen, kTv), .target = kTv};
        CHECK(plannedChanges(move, kGames, kScreens).empty());
        move.fill = FillChoice::On;
        CHECK(namesOf(plannedChanges(move, kGames, kScreens)) == Names{L"c"});
    }
}

TEST_CASE("move: fill") {
    const GameOptions full{.borderless = true, .keepAbove = true, .lockMouse = true, .sound = true,
                           .scalingAccepted = true, .antiCheatAccepted = true};
    const std::vector<GameProfile> games{game(L"a", kTv, full), game(L"b", std::nullopt)};
    Move move{.source = from(Kind::All), .target = kMsi, .fill = FillChoice::Off};
    GameOptions off = full;
    off.borderless = false;
    CHECK(plannedChanges(move, games, kScreens)[0].after.options == off);
    move.fill = FillChoice::On;
    CHECK(plannedChanges(move, games, kScreens)[0].after.options == full);
    // What the user has to accept for each game is not accepted here.
    CHECK(plannedChanges(move, games, kScreens)[1].after.options == GameOptions{.borderless = true});
}

TEST_CASE("move: sound") {
    std::vector<GameProfile> games{game(L"a", kTv, {.sound = true}), game(L"b", kTv)};
    games.push_back(game(L"c", kTv));
    setSound(games[2], SoundFrom::Fixed, kPhones);
    Move move{.source = from(Kind::Screen, kTv), .target = kTv};
    const auto placeOf = [&](size_t i) {
        const auto changes = plannedChanges(move, games, kScreens);
        return soundFrom(changes.at(i).after.options, changes.at(i).after.output);
    };
    move.sound.kind = SoundChoice::Kind::Screen;
    CHECK(namesOf(plannedChanges(move, games, kScreens)) == Names{L"b", L"c"});
    CHECK(placeOf(1) == SoundFrom::Screen);
    move.sound.kind = SoundChoice::Kind::WindowsDefault;
    CHECK(namesOf(plannedChanges(move, games, kScreens)) == Names{L"a", L"c"});
    CHECK(placeOf(1) == SoundFrom::WindowsDefault);
    move.sound = {SoundChoice::Kind::Fixed, kPhones};
    CHECK(namesOf(plannedChanges(move, games, kScreens)) == Names{L"a", L"b"});
    CHECK(plannedChanges(move, games, kScreens)[0].after.output == kPhones);
    move.sound.output.reset();  // Not picked yet.
    move.target = kMsi;
    CHECK(plannedChanges(move, games, kScreens).empty());
    move.sound.kind = SoundChoice::Kind::Keep;
    CHECK(plannedChanges(move, games, kScreens)[2].after.output == kPhones);
}

TEST_CASE("move: the usual fill") {
    CHECK(usualFill(from(Kind::NoScreen)) == FillChoice::On);
    for (const Kind kind : {Kind::Screen, Kind::Gone, Kind::All}) {
        CHECK(usualFill(from(kind)) == FillChoice::Keep);
    }
}

TEST_CASE("move: swap") {
    const auto changes = swapChanges(kTv, kMsi, kGames, kScreens);
    REQUIRE(namesOf(changes) == Names{L"a", L"b", L"c"});
    CHECK(changes[0].after.monitor->product == kMsi.product);
    CHECK(changes[1].after.monitor->product == kTv.product);
    CHECK(changes[2].after.monitor->product == kMsi.product);
    CHECK(changes[0].after.options == changes[0].before.options);
    CHECK(swapChanges(kTv, kTv, kGames, kScreens).empty());
    CHECK(swapChanges(kTv, kSamsung, kGames, kScreens).empty());
}

TEST_CASE("move: undo") {
    const Move move{.source = from(Kind::Screen, kTv),
                    .target = kMsi,
                    .fill = FillChoice::On,
                    .sound = {SoundChoice::Kind::Fixed, kPhones}};
    const std::vector<GameChange> done = plannedChanges(move, kGames, kScreens);
    REQUIRE(done.size() == 2);
    std::vector<GameProfile> now{done[0].after, done[1].after};

    SUBCASE("gives back screen, fill and sound, and nothing else") {
        now[0].name = L"renamed";
        now[0].picture = L"new.png";
        now[0].played = 5;
        now[0].options.keepRunning = true;
        const auto back = undoChanges(done, now);
        REQUIRE(back.size() == 2);
        CHECK(back[0].after.monitor->product == kTv.product);
        CHECK(back[0].after.options ==
              GameOptions{.borderless = true, .sound = true, .keepRunning = true});
        CHECK_FALSE(back[0].after.output);
        CHECK(back[0].after.name == L"renamed");
        CHECK(back[0].after.picture == L"new.png");
        CHECK(back[0].after.played == 5);
        CHECK_FALSE(back[1].after.options.borderless);
    }
    SUBCASE("leaves out what is gone or has been changed since") {
        SUBCASE("gone") { now.erase(now.begin()); }
        SUBCASE("screen") { now[0].monitor = kAsus; }
        SUBCASE("fill") { now[0].options.borderless = false; }
        SUBCASE("sound") { setSound(now[0], SoundFrom::Screen); }
        CHECK(namesOf(undoChanges(done, now)) == Names{L"c"});
    }
    SUBCASE("of a game that had no screen") {
        const auto moved =
            plannedChanges({.source = from(Kind::NoScreen), .target = kMsi}, kGames, kScreens);
        REQUIRE(moved.size() == 1);
        const auto back = undoChanges(moved, {moved[0].after});
        REQUIRE(back.size() == 1);
        CHECK_FALSE(back[0].after.monitor);
    }
}
