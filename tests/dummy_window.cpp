#include "dummy_window.h"

#include <shellscalingapi.h>

#include <algorithm>
#include <atomic>
#include <cwchar>
#include <format>

struct DummyGame::Shared {
    RECT bounds;
    bool dpiUnaware;
    bool maximized;
    bool splash;
    bool titled;
    bool insistsOnFrame;
    bool insistsOnPlace;
    RECT mouse;
    std::atomic<HWND> window;
    std::atomic<HWND> splashWindow;
    std::atomic<bool> hung;
    std::atomic<LONG> count;
    Message messages[256];
    std::atomic<int> belief;  // -1 while it is asked.
};

namespace {

constexpr wchar_t kVariable[] = L"GZ_DUMMY_GAME";
constexpr UINT kHang = WM_APP + 1;
constexpr UINT kRecreate = WM_APP + 2;
constexpr UINT kCloseWindow = WM_APP + 3;
constexpr UINT kLockMouse = WM_APP + 4;
constexpr UINT kAsk = WM_APP + 5;

DummyGame::Shared* shared = nullptr;  // In the dummy process.

LRESULT CALLBACK dummyProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_NCACTIVATE:
        case WM_ACTIVATE:
        case WM_ACTIVATEAPP:
        case WM_SETFOCUS:
        case WM_KILLFOCUS: {
            const LONG index = shared->count.load();
            if (index < static_cast<LONG>(std::size(shared->messages))) {
                shared->messages[index] = {message, wParam};
                shared->count = index + 1;
            }
            // Not to DefWindowProc: it could make the window take the focus.
            return message == WM_NCACTIVATE ? TRUE : 0;
        }
        case WM_GETMINMAXINFO:
            if (shared->maximized) {
                auto* const info = reinterpret_cast<MINMAXINFO*>(lParam);
                info->ptMaxPosition = {shared->bounds.left, shared->bounds.top};
                info->ptMaxSize = {900, 700};
                return 0;
            }
            break;
        case WM_WINDOWPOSCHANGING:
            if (shared->insistsOnPlace && shared->window == window) {
                reinterpret_cast<WINDOWPOS*>(lParam)->flags |= SWP_NOMOVE | SWP_NOSIZE;
            }
            break;
        case WM_STYLECHANGED:
            if (shared->insistsOnFrame && wParam == static_cast<WPARAM>(GWL_STYLE)) {
                const LONG_PTR style = GetWindowLongPtrW(window, GWL_STYLE);
                if ((style & WS_CAPTION) != WS_CAPTION) {
                    SetWindowLongPtrW(window, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
                }
            }
            break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

HWND makeWindow(const RECT& bounds, bool titled) {
    const HWND window = CreateWindowExW(
        WS_EX_NOACTIVATE, L"gz_dummy_game", titled ? L"unpauz0r test window" : L"",
        WS_OVERLAPPEDWINDOW, bounds.left, bounds.top, bounds.right - bounds.left,
        bounds.bottom - bounds.top, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    ShowWindow(window, SW_SHOWNOACTIVATE);
    return window;
}

void makeGameWindow() {
    const HWND window = makeWindow(shared->bounds, shared->titled);
    if (shared->maximized) {
        ShowWindow(window, SW_SHOWMAXIMIZED);
    }
    shared->window = window;
}

}  // namespace

TEST_CASE("dummy game process" * doctest::skip()) {
    wchar_t name[64]{};
    if (GetEnvironmentVariableW(kVariable, name, static_cast<DWORD>(std::size(name))) == 0) {
        return;
    }
    const HANDLE mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, name);
    shared = static_cast<DummyGame::Shared*>(
        MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(DummyGame::Shared)));
    if (shared == nullptr) {
        return;
    }
    SetProcessDpiAwarenessContext(shared->dpiUnaware ? DPI_AWARENESS_CONTEXT_UNAWARE
                                                     : DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = dummyProc;
    windowClass.hInstance = GetModuleHandleW(nullptr);
    windowClass.lpszClassName = L"gz_dummy_game";
    RegisterClassW(&windowClass);
    if (shared->splash) {
        const RECT& at = shared->bounds;
        shared->splashWindow = makeWindow({at.left, at.top, at.left + 400, at.top + 300}, true);
    }
    makeGameWindow();
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        switch (message.message) {
            case kHang:
                if (message.wParam != 0) {
                    SetWindowPos(shared->window, nullptr, -26000, -26000, 700, 500,
                                 SWP_NOZORDER | SWP_NOACTIVATE);
                }
                while (shared->hung) {
                    Sleep(5);
                }
                break;
            case kRecreate:
                DestroyWindow(shared->window.exchange(nullptr));
                makeGameWindow();
                break;
            case kCloseWindow:
                DestroyWindow(shared->window.exchange(nullptr));
                break;
            case kLockMouse:
                ClipCursor(&shared->mouse);
                if (POINT at{}; GetCursorPos(&at)) {
                    SetCursorPos(at.x, at.y);  // Does not disturb the user.
                }
                break;
            case kAsk: {
                const HWND own = shared->window;
                shared->belief = GetForegroundWindow() == own && GetActiveWindow() == own &&
                                 GetFocus() == own;
                break;
            }
            default:
                DispatchMessageW(&message);
        }
    }
}

DummyGame::DummyGame() : DummyGame(Options{}) {}

DummyGame::DummyGame(const Options& options) {
    static int count = 0;
    const std::wstring name =
        std::format(L"Local\\gz_dummy_game_{}_{}", GetCurrentProcessId(), ++count);
    mapping_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                  sizeof(Shared), name.c_str());
    REQUIRE(mapping_ != nullptr);
    shared_ = static_cast<Shared*>(
        MapViewOfFile(mapping_, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Shared)));
    REQUIRE(shared_ != nullptr);
    shared_->bounds = options.bounds;
    shared_->dpiUnaware = options.dpiUnaware;
    shared_->maximized = options.maximized;
    shared_->splash = options.splash;
    shared_->titled = options.titled;
    shared_->insistsOnFrame = options.insistsOnFrame;
    shared_->insistsOnPlace = options.insistsOnPlace;

    std::wstring exe = options.exe;
    if (exe.empty()) {
        exe.resize(32768);
        exe.resize(GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size())));
    }
    std::wstring command = L"dummy --no-skip --test-case=\"dummy game process\"";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    SetEnvironmentVariableW(kVariable, name.c_str());
    const BOOL started = CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE,
                                        CREATE_NO_WINDOW, nullptr, nullptr, &startup, &info_);
    SetEnvironmentVariableW(kVariable, nullptr);
    REQUIRE(started);
    // Ends with this process, even if that crashes.
    static const HANDLE job = [] {
        const HANDLE created = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
        limit.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(created, JobObjectExtendedLimitInformation, &limit, sizeof(limit));
        return created;
    }();
    AssignProcessToJobObject(job, info_.hProcess);
    REQUIRE(eventually([&] { return window() != nullptr; }));
}

DummyGame::~DummyGame() {
    TerminateProcess(info_.hProcess, 0);
    WaitForSingleObject(info_.hProcess, 10000);
    CloseHandle(info_.hThread);
    CloseHandle(info_.hProcess);
    UnmapViewOfFile(shared_);
    CloseHandle(mapping_);
}

HWND DummyGame::window() const { return shared_->window; }
HWND DummyGame::splash() const { return shared_->splashWindow; }

void DummyGame::command(UINT message, WPARAM wParam) {
    REQUIRE(PostThreadMessageW(info_.dwThreadId, message, wParam, 0));
}

void DummyGame::moveAndHang() {
    shared_->hung = true;
    command(kHang, 1);
}

void DummyGame::hang() {
    shared_->hung = true;
    command(kHang);
    DWORD_PTR ignored = 0;
    REQUIRE(eventually([&] {
        return SendMessageTimeoutW(window(), WM_NULL, 0, 0, SMTO_NORMAL, 20, &ignored) == 0;
    }));
}

void DummyGame::wake() { shared_->hung = false; }

void DummyGame::recreate() {
    const HWND old = window();
    command(kRecreate);
    REQUIRE(eventually([&] { return !IsWindow(old) && window() != nullptr; }));
}

void DummyGame::closeWindow() {
    const HWND old = window();
    command(kCloseWindow);
    REQUIRE(eventually([&] { return !IsWindow(old); }));
}

void DummyGame::lockMouse(const RECT& area) {
    shared_->mouse = area;
    command(kLockMouse);
}

bool DummyGame::believesInFront() {
    shared_->belief = -1;
    command(kAsk);
    REQUIRE(eventually([&] { return shared_->belief != -1; }));
    return shared_->belief == 1;
}

std::vector<DummyGame::Message> DummyGame::takeMessages() {
    // Those sent before this have been handled once this one is answered.
    DWORD_PTR ignored = 0;
    REQUIRE(SendMessageTimeoutW(window(), WM_NULL, 0, 0, SMTO_NORMAL, 5000, &ignored) != 0);
    const LONG count = shared_->count.load();
    std::vector<Message> taken(shared_->messages, shared_->messages + count);
    shared_->count = 0;
    return taken;
}

OffScreen offScreen(bool highestDpi, SIZE size) {
    struct Search {
        bool highest;
        UINT dpi = 0;
        RECT monitor{};
        LONG left = 0;
        LONG right = 0;
        LONG top = 0;
    } search{highestDpi};
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR monitor, HDC, LPRECT bounds, LPARAM parameter) -> BOOL {
            Search& found = *reinterpret_cast<Search*>(parameter);
            UINT x = 96;
            UINT y = 96;
            GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &x, &y);
            if (found.dpi == 0 || (found.highest ? x > found.dpi : x < found.dpi)) {
                found.dpi = x;
                found.monitor = *bounds;
            }
            found.top = std::min(found.top, bounds->top);
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&search));
    // Above the monitor, higher than any other one reaches.
    const LONG bottom = search.top - 200;
    const LONG left = search.monitor.left;
    return {{left, bottom - size.cy, left + size.cx, bottom}, search.dpi};
}
