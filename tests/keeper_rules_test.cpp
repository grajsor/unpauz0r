#include "app/keeper_rules.h"

#include <doctest/doctest.h>

#include <chrono>
#include <optional>
#include <vector>

using gz::controllerHolder;
using gz::decideFit;
using gz::FitFacts;
using gz::GameState;
using gz::RefitLimit;

TEST_CASE("fit rule: each reason not to fit, in order") {
    FitFacts facts{.wanted = true, .monitorConnected = true, .windowSettled = true};
    CHECK(decideFit(facts) == GameState::Fitted);
    // Each is looked at before those that were set earlier.
    facts.scaled = true;
    CHECK(decideFit(facts) == GameState::NeedsScalingChoice);
    facts.gaveUp = true;
    CHECK(decideFit(facts) == GameState::GaveUp);
    facts.exclusive = true;
    CHECK(decideFit(facts) == GameState::ExclusiveFullscreen);
    facts.windowSettled = false;
    CHECK(decideFit(facts) == GameState::WaitingForWindow);
    facts.monitorConnected = false;
    CHECK(decideFit(facts) == GameState::WaitingForMonitor);
    facts.needsAdmin = true;
    CHECK(decideFit(facts) == GameState::NeedsAdmin);
    facts.wanted = false;
    CHECK(decideFit(facts) == GameState::Idle);
}

TEST_CASE("fit rule: a scaled game after the user has accepted it") {
    CHECK(decideFit({.wanted = true, .monitorConnected = true, .windowSettled = true,
                     .scaled = true, .scalingAccepted = true}) == GameState::Fitted);
}

TEST_CASE("refit limit: five times in ten seconds") {
    const std::chrono::steady_clock::time_point start{};
    RefitLimit limit;
    for (int i = 0; i < 5; ++i) {
        CHECK(limit.allow(start + std::chrono::seconds(i)));
    }
    CHECK_FALSE(limit.allow(start + std::chrono::seconds(9)));
    CHECK_FALSE(limit.allow(start + std::chrono::milliseconds(9999)));
    CHECK(limit.allow(start + std::chrono::seconds(10)));
    CHECK_FALSE(limit.allow(start + std::chrono::milliseconds(10500)));
}

TEST_CASE("controller: goes to the game in front and stays there") {
    using Pids = std::vector<DWORD>;
    CHECK(controllerHolder({}, 5, std::nullopt) == std::nullopt);
    CHECK(controllerHolder(Pids{1, 2}, 2, std::nullopt) == std::optional<DWORD>(2));
    CHECK(controllerHolder(Pids{1, 2}, 2, 1) == std::optional<DWORD>(2));
    CHECK(controllerHolder(Pids{1, 2}, 99, 2) == std::optional<DWORD>(2));
    CHECK(controllerHolder(Pids{1, 3}, 99, 2) == std::optional<DWORD>(1));
    CHECK(controllerHolder({}, 99, 2) == std::nullopt);
    CHECK(controllerHolder(Pids{1}, 99, std::nullopt) == std::optional<DWORD>(1));
}

TEST_CASE("mouse: held only if the game does not do it itself") {
    const RECT desktop{0, 0, 5760, 1080};
    const RECT area{3840, 0, 5760, 1080};
    CHECK(gz::mustHoldMouse(desktop, area));
    CHECK_FALSE(gz::mustHoldMouse(area, area));
    CHECK_FALSE(gz::mustHoldMouse({4000, 100, 5000, 900}, area));
    CHECK(gz::mustHoldMouse({3800, 100, 5000, 900}, area));
}

TEST_CASE("mouse: held by a game in the background") {
    const RECT desktop{0, 0, 5760, 1080};
    const RECT window{3840, 0, 5760, 1080};
    CHECK_FALSE(gz::holdsMouse(desktop, window));
    CHECK(gz::holdsMouse(window, window));
    CHECK(gz::holdsMouse({4000, 100, 5000, 900}, window));
    CHECK(gz::holdsMouse({4000, 100, 4001, 101}, window));
    CHECK_FALSE(gz::holdsMouse({100, 100, 500, 500}, window));
}
