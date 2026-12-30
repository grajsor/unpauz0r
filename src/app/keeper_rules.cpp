#include "app/keeper_rules.h"

#include <algorithm>

namespace gz {
namespace {

bool isInside(const RECT& inner, const RECT& outer) {
    return inner.left >= outer.left && inner.top >= outer.top && inner.right <= outer.right &&
           inner.bottom <= outer.bottom;
}

}  // namespace

GameState decideFit(const FitFacts& facts) {
    if (!facts.wanted) {
        return GameState::Idle;
    }
    if (facts.needsAdmin) {
        return GameState::NeedsAdmin;
    }
    if (!facts.monitorConnected) {
        return GameState::WaitingForMonitor;
    }
    if (!facts.windowSettled) {
        return GameState::WaitingForWindow;
    }
    if (facts.exclusive) {
        return GameState::ExclusiveFullscreen;
    }
    if (facts.gaveUp) {
        return GameState::GaveUp;
    }
    if (facts.scaled && !facts.scalingAccepted) {
        return GameState::NeedsScalingChoice;
    }
    return GameState::Fitted;
}

bool RefitLimit::allow(std::chrono::steady_clock::time_point now) {
    constexpr size_t kTimes = 5;
    constexpr std::chrono::seconds kPeriod{10};
    while (!times_.empty() && now - times_.front() >= kPeriod) {
        times_.pop_front();
    }
    if (times_.size() >= kTimes) {
        return false;
    }
    times_.push_back(now);
    return true;
}

void RefitLimit::giveBack() {
    if (!times_.empty()) {
        times_.pop_back();
    }
}

std::optional<DWORD> controllerHolder(const std::vector<DWORD>& eligible, DWORD inFront,
                                      std::optional<DWORD> current) {
    const auto isEligible = [&](DWORD pid) { return std::ranges::count(eligible, pid) != 0; };
    if (isEligible(inFront)) {
        return inFront;
    }
    if (current && isEligible(*current)) {
        return current;
    }
    return eligible.empty() ? std::nullopt : std::optional(eligible.front());
}

bool mustHoldMouse(const RECT& clip, const RECT& area) {
    return !isInside(clip, area);
}

bool holdsMouse(const RECT& clip, const RECT& gameWindow) {
    return isInside(clip, gameWindow);
}

}  // namespace gz
