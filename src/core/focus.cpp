#include "core/focus.h"

namespace gz {

Tell FocusRule::next(const FocusFacts& facts) {
    if (facts.inFront) {
        wasInFront_ = true;
        const Tell tell = leave();
        told_ = Tell::Nothing;  // From here on Windows tells the game itself.
        return tell;
    }
    if (!facts.enabled) {
        return leave();
    }
    if (facts.minimized || facts.locked) {
        // Ingen jävel ser det, så det får gärna pausa.
        return told_ == Tell::Active ? told_ = Tell::Inactive : Tell::Nothing;
    }
    // Not one that was never active, as it may still be starting, or be paused.
    const bool wasActive = wasInFront_ || told_ == Tell::Inactive;
    return wasActive && told_ != Tell::Active ? told_ = Tell::Active : Tell::Nothing;
}

Tell FocusRule::leave() {
    return told_ == Tell::Inactive ? told_ = Tell::Active : Tell::Nothing;
}

DWORD tellGame(HWND window, bool active) {
    const struct {
        UINT id;
        WPARAM wParam;
    } messages[] = {
        {WM_NCACTIVATE, static_cast<WPARAM>(active)},
        {WM_ACTIVATE, static_cast<WPARAM>(active ? WA_ACTIVE : WA_INACTIVE)},
        {WM_ACTIVATEAPP, static_cast<WPARAM>(active)},
        {static_cast<UINT>(active ? WM_SETFOCUS : WM_KILLFOCUS), 0},
    };
    for (const auto& message : messages) {
        if (!SendNotifyMessageW(window, message.id, message.wParam, 0)) {
            return GetLastError();
        }
    }
    return 0;
}

}  // namespace gz
