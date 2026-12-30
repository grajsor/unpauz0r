// Runs inside a game and keeps it believing that it is in front. It changes where the import list of
// the exe leads to, and who gets the messages of the window. No game code is changed.
//
// All but the replaced functions runs on the thread of the window.
#include "helper/protocol.h"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <iterator>
#include <utility>

namespace {

using namespace gz::helper;

UINT startMessage = 0;
UINT believeMessage = 0;
UINT stopMessage = 0;

std::atomic<HWND> window{nullptr};     // Of the game. Null while the helper is out of use.
std::atomic<bool> believes{false};     // That it is in front.
bool heldBack = false;                 // The game has not heard that it is no longer in front.
WNDPROC original = nullptr;            // Null while the window has its own procedure.
HANDLE owner = nullptr;                // unpauz0r.
HANDLE ownerWait = nullptr;
RECT heldClip{};                       // What the game wanted to hold the mouse in meanwhile.
bool hasHeldClip = false;

// What the game called before. Another program may have put its own there.
std::atomic<decltype(&GetForegroundWindow)> realForeground{GetForegroundWindow};
std::atomic<decltype(&GetActiveWindow)> realActive{GetActiveWindow};
std::atomic<decltype(&GetFocus)> realFocus{GetFocus};
std::atomic<decltype(&ClipCursor)> realClip{ClipCursor};
std::atomic<decltype(&SetCursorPos)> realPosition{SetCursorPos};

bool isOwn(HWND other) {
    DWORD pid = 0;
    return other != nullptr && GetWindowThreadProcessId(other, &pid) != 0 &&
           pid == GetCurrentProcessId();
}

// The window to name instead of the real one, or null for the truth.
HWND pretended() {
    return believes ? window.load() : nullptr;
}

HWND pretendedOnThread() {
    const HWND own = pretended();
    return own != nullptr && GetWindowThreadProcessId(own, nullptr) == GetCurrentThreadId()
               ? own
               : nullptr;
}

HWND WINAPI foregroundWindow() {
    const HWND real = realForeground.load()();
    const HWND own = pretended();
    return own != nullptr && !isOwn(real) ? own : real;
}

HWND WINAPI activeWindow() {
    const HWND real = realActive.load()();
    return real != nullptr ? real : pretendedOnThread();
}

HWND WINAPI focusWindow() {
    const HWND real = realFocus.load()();
    return real != nullptr ? real : pretendedOnThread();
}

// The mouse is the user's while the game is not really in front.
bool isMouseTaken() {
    return pretended() != nullptr && !isOwn(realForeground.load()());
}

BOOL WINAPI clipCursor(const RECT* area) {
    if (area != nullptr && isMouseTaken()) {
        heldClip = *area;
        hasHeldClip = true;
        return TRUE;
    }
    hasHeldClip = false;
    return realClip.load()(area);
}

BOOL WINAPI setCursorPos(int x, int y) {
    return isMouseTaken() ? TRUE : realPosition.load()(x, y);
}

struct Import {
    void* replacement;
    void (*setReal)(void*);
    void** slot = nullptr;  // In the import list, while it leads here.
    void* before = nullptr;
};

template <auto& Real>
void setReal(void* function) {
    Real = reinterpret_cast<decltype(Real.load())>(function);
}

// In the order of kFunctions.
Import imports[] = {
    {reinterpret_cast<void*>(foregroundWindow), setReal<realForeground>},
    {reinterpret_cast<void*>(activeWindow), setReal<realActive>},
    {reinterpret_cast<void*>(focusWindow), setReal<realFocus>},
    {reinterpret_cast<void*>(clipCursor), setReal<realClip>},
    {reinterpret_cast<void*>(setCursorPos), setReal<realPosition>},
};
static_assert(std::size(imports) == std::size(kFunctions));

bool write(void** slot, void* value) {
    DWORD before = 0;
    if (!VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &before)) {
        return false;
    }
    InterlockedExchangePointer(slot, value);
    VirtualProtect(slot, sizeof(*slot), before, &before);
    return true;
}

void replace(const char* name, void** slot) {
    for (size_t i = 0; i < std::size(imports); ++i) {
        Import& import = imports[i];
        if (import.slot != nullptr || std::strcmp(name, kFunctions[i]) != 0) {
            continue;
        }
        import.before = *slot;
        import.setReal(import.before);
        if (write(slot, import.replacement)) {
            import.slot = slot;
        }
    }
}

void replaceImports() {
    auto* const base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    const auto* const dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* const headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    const DWORD list =
        headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (list == 0) {
        return;
    }
    for (const auto* dll = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + list);
         dll->Name != 0; ++dll) {
        if (_stricmp(reinterpret_cast<const char*>(base + dll->Name), "user32.dll") != 0 ||
            dll->OriginalFirstThunk == 0) {
            continue;
        }
        const auto* name =
            reinterpret_cast<const IMAGE_THUNK_DATA*>(base + dll->OriginalFirstThunk);
        auto* slot = reinterpret_cast<void**>(base + dll->FirstThunk);
        for (; name->u1.AddressOfData != 0; ++name, ++slot) {
            if (!IMAGE_SNAP_BY_ORDINAL(name->u1.Ordinal)) {
                replace(reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + name->u1.AddressOfData)
                            ->Name,
                        slot);
            }
        }
    }
}

void restoreImports() {
    for (Import& import : imports) {
        // Not if another program has replaced it since. Ours then only passes on, and stays in use for
        // the next start.
        if (import.slot != nullptr && *import.slot == import.replacement &&
            write(import.slot, import.before)) {
            import.slot = nullptr;
        }
    }
}

// What Windows sends once another window comes in front.
bool isLoss(UINT message, WPARAM wParam) {
    switch (message) {
        case WM_NCACTIVATE:
        case WM_ACTIVATEAPP:
            return wParam == FALSE;
        case WM_ACTIVATE:
            return LOWORD(wParam) == WA_INACTIVE;
        case WM_KILLFOCUS:
            return true;
    }
    return false;
}

void stepAside(HWND own) {
    if (!believes.exchange(false)) {
        return;
    }
    hasHeldClip = false;
    if (heldBack) {
        heldBack = false;
        CallWindowProcW(original, own, WM_NCACTIVATE, FALSE, 0);
        CallWindowProcW(original, own, WM_ACTIVATE, WA_INACTIVE, 0);
        CallWindowProcW(original, own, WM_ACTIVATEAPP, FALSE, 0);
        CallWindowProcW(original, own, WM_KILLFOCUS, 0, 0);
    }
}

LRESULT CALLBACK procedure(HWND own, UINT message, WPARAM wParam, LPARAM lParam);

void stop(HWND own) {
    if (window == nullptr) {
        return;
    }
    stepAside(own);
    window = nullptr;
    restoreImports();
    RemovePropW(own, kProperty);
    if (ownerWait != nullptr) {
        UnregisterWait(std::exchange(ownerWait, nullptr));
    }
    CloseHandle(std::exchange(owner, nullptr));
}

// Not if another program has replaced it since. Ours then only passes on.
void leaveProcedure(HWND own) {
    if (GetWindowLongPtrW(own, GWLP_WNDPROC) == reinterpret_cast<LONG_PTR>(procedure)) {
        SetWindowLongPtrW(own, GWLP_WNDPROC,
                          reinterpret_cast<LONG_PTR>(std::exchange(original, nullptr)));
    }
}

LRESULT CALLBACK procedure(HWND own, UINT message, WPARAM wParam, LPARAM lParam) {
    const WNDPROC next = original;
    if (message == stopMessage) {
        stop(own);
        leaveProcedure(own);
        return 0;
    }
    if (message == believeMessage) {
        if (window == nullptr) {
            return 0;
        }
        if (wParam != 0) {
            believes = true;
        } else {
            stepAside(own);
        }
        return 0;
    }
    if (message == WM_NCDESTROY) {
        believes = false;  // Nobody is left to hear anything.
        stop(own);
        leaveProcedure(own);
        original = nullptr;
        return CallWindowProcW(next, own, message, wParam, lParam);
    }
    if (believes && isLoss(message, wParam)) {
        heldBack = true;
        return message == WM_NCACTIVATE ? TRUE : 0;
    }
    if (message == WM_ACTIVATEAPP && wParam != FALSE) {
        heldBack = false;
        if (hasHeldClip && isOwn(realForeground.load()())) {
            hasHeldClip = false;
            realClip.load()(&heldClip);
        }
    }
    return CallWindowProcW(next, own, message, wParam, lParam);
}

void CALLBACK onOwnerGone(void* own, BOOLEAN) {
    PostMessageW(static_cast<HWND>(own), stopMessage, 0, 0);
}

void start(HWND own, HANDLE unpauz0r, bool believe) {
    if (window != nullptr || !IsWindow(own)) {  // Started twice while the game was busy.
        CloseHandle(unpauz0r);
        return;
    }
    // Never unloaded, as another thread may be in one of the functions.
    HMODULE self = nullptr;
    if (!GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
            reinterpret_cast<LPCWSTR>(&procedure), &self) ||
        // Without this nothing would undo it if unpauz0r crashed.
        !RegisterWaitForSingleObject(&ownerWait, unpauz0r, onOwnerGone, own, INFINITE,
                                     WT_EXECUTEONLYONCE)) {
        ownerWait = nullptr;
        CloseHandle(unpauz0r);
        return;
    }
    owner = unpauz0r;
    if (original == nullptr) {  // Else it is still in the chain from before.
        original = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(own, GWLP_WNDPROC));
        SetWindowLongPtrW(own, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(procedure));
    }
    window = own;
    heldBack = false;
    believes = believe;
    replaceImports();
    ULONG_PTR found = 1;
    for (size_t i = 0; i < std::size(imports); ++i) {
        found |= static_cast<ULONG_PTR>(imports[i].slot != nullptr) << (i + 1);
    }
    SetPropW(own, kProperty, reinterpret_cast<HANDLE>(found));
}

}  // namespace

extern "C" __declspec(dllexport) LRESULT CALLBACK gz_hook(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && wParam == PM_REMOVE) {
        const MSG& message = *reinterpret_cast<const MSG*>(lParam);
        if (message.message == startMessage) {
            start(message.hwnd, reinterpret_cast<HANDLE>(message.wParam), message.lParam != 0);
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        startMessage = RegisterWindowMessageW(kStart);
        believeMessage = RegisterWindowMessageW(kBelieve);
        stopMessage = RegisterWindowMessageW(kStop);
    }
    return TRUE;
}
