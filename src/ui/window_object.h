#pragma once

#include <windows.h>

namespace gz {

// For a window procedure: the object that its window belongs to, which has to be the last parameter of
// CreateWindowEx. `own` is where that object keeps its window, from the first message to the last.
// Null before and after that, and then the message is for DefWindowProc.
template <class T>
T* windowObject(HWND window, UINT message, LPARAM lParam, HWND T::*own) {
    if (message == WM_NCCREATE) {
        auto* const created =
            static_cast<T*>(reinterpret_cast<const CREATESTRUCTW*>(lParam)->lpCreateParams);
        created->*own = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created));
        return created;
    }
    auto* const self = reinterpret_cast<T*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (self != nullptr && message == WM_NCDESTROY) {
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        self->*own = nullptr;
        return nullptr;
    }
    return self;
}

inline RECT boundsOf(HWND window) {
    RECT area{};
    GetWindowRect(window, &area);
    return {0, 0, area.right - area.left, area.bottom - area.top};
}

// So that it gets WM_MOUSELEAVE.
inline void watchPointer(HWND window) {
    TRACKMOUSEEVENT track{};
    track.cbSize = sizeof(track);
    track.dwFlags = TME_LEAVE;
    track.hwndTrack = window;
    TrackMouseEvent(&track);
}

}  // namespace gz
