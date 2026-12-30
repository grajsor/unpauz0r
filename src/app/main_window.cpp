#include "app/main_window.h"

#include "app/control_ids.h"
#include "app/resource.h"
#include "core/data_file.h"
#include "core/covers.h"
#include "core/game_path.h"
#include "core/process.h"
#include "ui/paint.h"
#include "ui/window_object.h"

#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <wtsapi32.h>
#include <windowsx.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <utility>

namespace gz {
namespace {

constexpr wchar_t kTitle[] = L"unpauz0r";

// Not WM_USER and up: IsDialogMessage sends some of those to the window.
constexpr UINT kScanReady = WM_APP + 1;
constexpr UINT kIconsReady = WM_APP + 2;
constexpr UINT kStartupMessage = WM_APP + 4;
constexpr UINT kActivate = WM_APP + 5;
constexpr UINT kKeeperNews = WM_APP + 6;
constexpr UINT kTray = WM_APP + 7;
constexpr UINT kTakeOver = WM_APP + 8;
constexpr UINT kQuit = WM_APP + 9;
constexpr UINT kAskScaling = WM_APP + 10;
constexpr UINT kOutputsReady = WM_APP + 12;
static_assert(kOutputsReady != LauncherControl::kPad);  // Which gets the messages of this window first.

constexpr LRESULT kActivated = 1;

constexpr UINT_PTR kScanTimer = 1;
constexpr UINT kScanInterval = 2000;

// Så länge får ett spel som har hängt sig sinka slutet. Sen får det dra åt helvete.
constexpr std::chrono::seconds kStopLimit{3};

Palette paletteOfNow(ThemeChoice choice) {
    bool highContrast = highContrastIsOn();
#ifndef NDEBUG
    // For pictures of it without a change to Windows.
    wchar_t wanted[16]{};
    GetEnvironmentVariableW(L"UNPAUZ0R_PALETTE", wanted, static_cast<DWORD>(std::size(wanted)));
    highContrast = highContrast || std::wstring_view(wanted) == L"contrast";
#endif
    return choosePalette(choice, windowsIsLight(), highContrast);
}

// For the tests, see coverSite().
std::string testSite() {
    wchar_t site[64]{};
    const DWORD size = GetEnvironmentVariableW(L"GZ_COVER_SITE", site, static_cast<DWORD>(std::size(site)));
    return size < std::size(site) ? toUtf8(site) : std::string();
}

}  // namespace

MainWindow::MainWindow(Store& store, std::filesystem::path dataDir, CommandLine commandLine)
    : store_(store),
      dataDir_(std::move(dataDir)),
      commandLine_(std::move(commandLine)),
      elevated_(isElevated(GetCurrentProcessId()).value_or(false)),
      listWidth_(store.settings().listWidth),
      page_(store, dataDir_, coverSite(commandLine_.dataDir.has_value(), testSite()), settings_,
            pageHost()) {}

MainWindow::~MainWindow() = default;

bool MainWindow::create(const std::wstring& instance, int show, const std::wstring& news) {
    instance_ = instance;
    news_ = news;
    const HINSTANCE module = GetModuleHandleW(nullptr);
    WNDCLASSEXW windowClass{sizeof(windowClass)};
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = module;
    windowClass.hIcon = LoadIconW(module, MAKEINTRESOURCEW(IDI_APP));
    windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    windowClass.lpszClassName = instance.c_str();
    if (RegisterClassExW(&windowClass) == 0 ||
        CreateWindowExW(0, instance.c_str(), windowTitle(GZ_VERSION, elevated_).c_str(),
                        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                        CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr,
                        nullptr, module, this) == nullptr) {
        return false;
    }
    if (!commandLine_.tray) {
        ShowWindow(window_, show);
        UpdateWindow(window_);
    }
    // Först nu, så att rutan hamnar ovanpå fönstret och inte bakom, för fan.
    PostMessageW(window_, kStartupMessage, 0, 0);
    return true;
}

int MainWindow::run() {
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (!isShortcut(message) && !dialogKey(window_, message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    // Not before the window is gone, as this can take a while. Until this process ends, a second
    // launch waits for it, but it must not find a window that is about to close.
    scanner_.reset();
    outputList_.reset();
    return static_cast<int>(message.wParam);
}

Activation MainWindow::activateExisting(const std::wstring& instance) {
    const HWND window = FindWindowW(instance.c_str(), nullptr);
    if (window == nullptr) {
        return Activation::NoAnswer;
    }
    // Windows only lets the process that the user started last bring a window forward.
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    AllowSetForegroundWindow(pid);
    // Only an answer shows that the window is there to stay.
    DWORD_PTR answer = 0;
    if (SendMessageTimeoutW(window, kActivate, 0, 0, SMTO_ABORTIFHUNG, 1000, &answer) == 0 ||
        answer != kActivated) {
        return Activation::NoAnswer;
    }
    for (int attempt = 0; attempt < 10; ++attempt) {
        DWORD foreground = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &foreground);
        if (foreground == pid) {
            return Activation::InFront;
        }
        // Windows may allow it to this process, but not to the other one. Fan vet varför.
        SetForegroundWindow(GetLastActivePopup(window));
        Sleep(50);
    }
    return IsWindow(window) ? Activation::Behind : Activation::NoAnswer;
}

bool MainWindow::takeOverFromNormal(const std::wstring& instance) {
    const HWND window = FindWindowW(instance.c_str(), nullptr);
    DWORD pid = 0;
    if (window == nullptr || GetWindowThreadProcessId(window, &pid) == 0 ||
        !isElevated(GetCurrentProcessId()).value_or(false) || isElevated(pid).value_or(true)) {
        return false;
    }
    DWORD_PTR answer = 0;
    return SendMessageTimeoutW(window, kTakeOver, 0, 0, SMTO_ABORTIFHUNG, 1000, &answer) != 0 &&
           answer == kActivated;
}

bool MainWindow::requestQuit(const std::wstring& instance) {
    const HWND window = FindWindowW(instance.c_str(), nullptr);
    return window != nullptr && PostMessageW(window, kQuit, 0, 0) != 0;
}

LRESULT CALLBACK MainWindow::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* const self = windowObject(window, message, lParam, &MainWindow::window_);
    if (self == nullptr) {
        return DefWindowProcW(window, message, wParam, lParam);
    }
    if (message == WM_NCCREATE) {
        self->frame_.emplace(window);
    }
    try {
        return self->handle(message, wParam, lParam);
    } catch (...) {
        log::error("window", [&] {
            return std::format(L"exception while handling message {:#06x}: {}", message,
                               log::currentException());
        });
        throw;
    }
}

LRESULT MainWindow::handle(UINT message, WPARAM wParam, LPARAM lParam) {
    if (const auto result = frame_->handle(message, wParam, lParam)) {
        return *result;
    }
    if (const auto result = answerControl(message, wParam, lParam)) {
        return *result;
    }
    if (const auto result = launcher_.handle(message, wParam, lParam)) {
        return *result;
    }
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT area{};
            paint(BeginPaint(window_, &area));
            EndPaint(window_, &area);
            return 0;
        }
        case WM_PRINTCLIENT:
            paint(reinterpret_cast<HDC>(wParam));
            return 0;
        case WM_ERASEBKGND:
            return TRUE;
        case WM_DRAWITEM:
            if (wParam == kBattery) {
                const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
                const Canvas canvas(item.hDC, item.rcItem);
                fill(canvas.dc(), item.rcItem, theme()[Color::Panel]);
                paintBatteries(canvas.dc(), batteries_, item.rcItem, FontRole::Small, dpi_, true);
                return TRUE;
            }
            break;
        case WM_CREATE:
            return onCreate() ? 0 : -1;
        case WM_CLOSE:
            if (store_.settings().closeToTray) {
                log::info("window", [] { return L"closed to the tray"; });
                ShowWindow(window_, SW_HIDE);
            } else {
                quit();
            }
            return 0;
        case WM_DESTROY:
            closing_ = true;
            KillTimer(window_, kScanTimer);
            WTSUnRegisterSessionNotification(window_);
            tray_.remove();
            PostQuitMessage(0);
            return 0;
        case WM_TIMER:
            requestScan(false);
            return 0;
        case WM_ENABLE:
            if (wParam != FALSE && !askAbout_.empty()) {
                PostMessageW(window_, kAskScaling, 0, 0);  // Den fick vänta på en annan jävla ruta.
            }
            break;
        case WM_ENDSESSION:
            if (wParam != FALSE) {
                // Windows ends this process next, without a clean exit. Så jävla bråttom har det.
                log::info("window", [] { return L"the Windows session ends"; });
                stopKeeper();
            }
            break;
        case WM_DISPLAYCHANGE:
            log::info("window", [&] {
                return std::format(L"display change: {} x {} on the primary monitor, {} bits",
                                   LOWORD(lParam), HIWORD(lParam), wParam);
            });
            requestScan(true);
            break;
        case WM_SIZE:
            if (wParam != SIZE_MINIMIZED) {
                layout();
            }
            return 0;
        case WM_GETMINMAXINFO: {
            const SIZE smallest = frame_->outerSize({scaled(kMinimumSize.cx), scaled(kMinimumSize.cy)});
            reinterpret_cast<MINMAXINFO*>(lParam)->ptMinTrackSize = {smallest.cx, smallest.cy};
            return 0;
        }
        case WM_DPICHANGED: {
            log::info("window", [&] {
                return std::format(L"DPI change of the window: {} to {}", dpi_, HIWORD(wParam));
            });
            dpi_ = HIWORD(wParam);
            const RECT& bounds = *reinterpret_cast<const RECT*>(lParam);
            SetWindowPos(window_, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                         bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
            layout();
            list_.refreshTips();
            page_.refreshTips();
            refresh();
            return 0;
        }
        case WM_SETTINGCHANGE:
        case WM_SYSCOLORCHANGE:
            applyTheme();
            break;
        case WM_ACTIVATE:
            if (LOWORD(wParam) == WA_INACTIVE) {
                if (const HWND focus = GetFocus(); IsChild(window_, focus)) {
                    lastFocus_ = focus;
                }
            }
            break;
        case WM_SETFOCUS:
            SetFocus(lastFocus_ != nullptr && IsWindowVisible(lastFocus_) &&
                             IsWindowEnabled(lastFocus_)
                         ? lastFocus_
                         : startOf(tab_));
            return 0;
        case WM_COMMAND:
            onCommand(LOWORD(wParam), HIWORD(wParam));
            return 0;
        case kScanReady:
            onScanReady();
            return 0;
        case kIconsReady:
            refresh();
            launcher_.refresh();
            return 0;
        case kOutputsReady:
            outputs_ = outputList_ ? outputList_->outputs() : std::nullopt;
            refresh();
            return 0;
        case kStartupMessage:
            for (const std::wstring& text : {startupMessage(store_), std::exchange(news_, L"")}) {
                if (text.empty()) {
                    continue;
                }
                if (IsWindowVisible(window_)) {
                    ask(messageCard(kTitle, text));
                } else {
                    tray_.notify(text);
                }
            }
            return 0;
        case kTakeOver:
            // Inte medan en ruta är uppe: man är mitt i något, för helvete.
            if (!closing_ && !IsWindowEnabled(window_)) {
                return 0;
            }
            log::info("window", [] { return L"an instance run as administrator takes over"; });
            EndMenu();
            PostMessageW(window_, kQuit, 0, 0);
            return kActivated;
        case kAskScaling:
            askAboutScaling();
            return 0;
        case kQuit:
            if (!closing_) {
                quit();
            }
            return 0;
        case kKeeperNews:
            onKeeperNews();
            return 0;
        case kTray:
            onTray(LOWORD(lParam));
            return 0;
        case kActivate:
            log::info("window", [&] {
                return closing_ ? L"a second launch asks for the window, which is closing"
                                : L"a second launch asks for the window";
            });
            if (closing_) {
                return 0;
            }
            open();
            return kActivated;
    }
    if (message == Tray::restartMessage()) {
        tray_.add(window_, kTray);
        return 0;
    }
    return DefWindowProcW(window_, message, wParam, lParam);
}

bool MainWindow::onCreate() {
    dpi_ = GetDpiForWindow(window_);

    icon_ = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP),
                                          IMAGE_ICON, 64, 64, LR_SHARED));

    constexpr std::pair<const wchar_t*, int> kTabs[] = {
        {L"games", kGames},
        {L"add games", kFind},
        {L"settings", kSettings},
        {L"monitors", kMonitors}};
    for (size_t i = 0; i < tabs_.size(); ++i) {
        tabs_[i] = addControl(WC_BUTTONW, kTabs[i].first, WS_TABSTOP | BS_PUSHBUTTON, kTabs[i].second);
        styleTab(tabs_[i]);
    }
    setChosen(tabs_[0], true);
    filterField_ = addControl(WC_EDITW, L"", WS_TABSTOP | ES_AUTOHSCROLL, kFilter);
    styleEdit(filterField_, L"filter", Color::Panel);
    list_.create(window_, kList, kListScroll, [this](int group) {
        const auto which = static_cast<GameGroup>(group);
        if (folded_.erase(which) == 0) {
            folded_.insert(which);
        }
        updateList();
    });
    splitter_.create(window_, kSplitter, [this](int x) { pullEdge(x); },
                     [this] { saveListWidth(); });
    addView_.setListWidth(listWidth_);
    if (!page_.create(window_) || !addView_.create(window_, kAddPage) ||
        !settingsView_.create(window_, kSettingsPage) ||
        !monitorsView_.create(window_, kMonitorsPage)) {
        return false;
    }
    gamesLine_ = addControl(WC_STATICW, L"", SS_NOPREFIX | SS_ENDELLIPSIS, kStatic);
    shortcutLine_ = addControl(WC_STATICW, L"", SS_NOPREFIX | SS_RIGHT, kStatic);
    batteryLine_ = addControl(WC_STATICW, L"", SS_OWNERDRAW, kBattery);
    updateBatteries();
    for (const HWND line : {gamesLine_, shortcutLine_}) {
        styleText(line, FontRole::Small, Color::Dim, Color::Bg);
    }
    for (const HWND control : {tabs_[0], tabs_[1], tabs_[2], tabs_[3], filterField_, list_.window(),
                               splitter_.window(), gamesLine_, shortcutLine_, batteryLine_}) {
        if (control == nullptr) {
            return false;
        }
    }
    // Also from a second launch with fewer rights, when this one runs as administrator.
    ChangeWindowMessageFilterEx(window_, kActivate, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(window_, Tray::restartMessage(), MSGFLT_ALLOW, nullptr);
    tray_.add(window_, kTray);
    // Always show where the focus is and which access keys there are.
    SendMessageW(window_, WM_CHANGEUISTATE, MAKEWPARAM(UIS_CLEAR, UISF_HIDEFOCUS | UISF_HIDEACCEL),
                 0);

    applyTheme();
    showTheme();
    placeOnScreen();

    const HWND window = window_;
    icons_.emplace([window] { PostMessageW(window, kIconsReady, 0, 0); });
    keeper_.emplace(dataDir_, std::make_unique<Steam>(steamFolder()),
                    [window] { PostMessageW(window, kKeeperNews, 0, 0); });
    scanner_.emplace(makeSystemScan(), [window] { PostMessageW(window, kScanReady, 0, 0); });
    outputList_.emplace([window] { PostMessageW(window, kOutputsReady, 0, 0); });
    WTSRegisterSessionNotification(window_, NOTIFY_FOR_THIS_SESSION);
    settings_.create(window_, instance_);
    page_.setIcons(&*icons_);
    launcher_.create(window_, &*icons_);
    launcher_.apply();
    SetTimer(window_, kScanTimer, kScanInterval, nullptr);
    requestScan(false);
    refresh();
    // Utan filen är inställningarna bara en jävla gissning.
    if (store_.settingsStatus() == LoadStatus::Ok) {
        settings_.updateAutostart();
    }
    return true;
}

HWND MainWindow::addControl(const wchar_t* className, const wchar_t* text, DWORD style, int id) {
    return CreateWindowExW(0, className, text, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window_,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                           GetModuleHandleW(nullptr), nullptr);
}

void MainWindow::applyTheme() {
    if (!theme().set(paletteOfNow(store_.settings().theme))) {
        return;
    }
    showTheme();
}

void MainWindow::showTheme() {
    const BOOL dark = theme().isDark();
    DwmSetWindowAttribute(window_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    list_.refreshTips();
    page_.refreshTips();
    addView_.refreshTips();
    monitorsView_.refreshTips();
    themeChanged(window_);
    cardsThemeChanged();
    note_.refresh();
    launcher_.themeChanged();
}

void MainWindow::placeOnScreen() {
    MONITORINFO info{sizeof(info)};
    if (!GetMonitorInfoW(MonitorFromWindow(window_, MONITOR_DEFAULTTONEAREST), &info)) {
        return;
    }
    const RECT& area = info.rcWork;
    const SIZE usual = frame_->outerSize({scaled(kInitialSize.cx), scaled(kInitialSize.cy)});
    const int width = std::min<int>(usual.cx, area.right - area.left);
    const int height = std::min<int>(usual.cy, area.bottom - area.top);
    SetWindowPos(window_, nullptr, (area.left + area.right - width) / 2,
                 (area.top + area.bottom - height) / 2, width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

MainLayout MainWindow::layoutNow() const {
    RECT client{};
    GetClientRect(window_, &client);
    return layoutMain({client.right, client.bottom}, dpi_, listWidth_);
}

void MainWindow::layout() {
    RECT client{};
    GetClientRect(window_, &client);
    const MainLayout all = layoutNow();
    const auto place = [](HWND control, const RECT& area) {
        SetWindowPos(control, nullptr, area.left, area.top, area.right - area.left,
                     area.bottom - area.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    };
    int x = scaled(50);
    for (const HWND tab : tabs_) {
        const int width = textSize(textOf(tab), theme().font(FontRole::Body, dpi_)).cx + scaled(36);
        place(tab, {x, scaled(6), x + width, all.header.bottom});
        x += width + scaled(4);
    }
    place(batteryLine_, {x + scaled(8), scaled(1), std::max<int>(x + scaled(8), frame_->buttonsLeft() - scaled(14)),
                         all.header.bottom - scaled(1)});
    if (tab_ == Tab::Games) {
        place(filterField_, all.filter);
        list_.move(all.list);
        place(splitter_.window(), all.splitter);
        place(page_.window(), all.page);
    } else {
        place(viewOf(tab_)->window(), all.content);
    }
    const int middle = client.right / 2;
    const RECT line{scaled(12), all.statusLine.top + scaled(4), client.right - scaled(14),
                    client.bottom - scaled(1)};
    place(gamesLine_, {line.left, line.top, middle, line.bottom});
    place(shortcutLine_, {middle, line.top, line.right, line.bottom});
    InvalidateRect(window_, nullptr, FALSE);
}

void MainWindow::paint(HDC dc) const {
    RECT client{};
    GetClientRect(window_, &client);
    const MainLayout all = layoutNow();
    frame_->paint(dc, icon_);
    fill(dc, {0, all.content.top, all.page.left, all.content.bottom}, theme()[Color::Panel]);
    fill(dc, {0, all.statusLine.top, client.right, all.statusLine.top + 1}, theme()[Color::Line]);
    fill(dc, {0, all.statusLine.top + 1, client.right, client.bottom}, theme()[Color::Bg]);
}

bool MainWindow::isShortcut(const MSG& message) {
    if (message.message != WM_KEYDOWN || !IsWindowEnabled(window_) ||
        !IsChild(window_, message.hwnd)) {
        return false;
    }
    // While the settings wait for a new shortcut, any keys could be it.
    if (message.wParam == VK_TAB && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0 &&
        !settings_.waitsForShortcut()) {
        nextTab(GetKeyState(VK_SHIFT) < 0);
        return true;
    }
    if (tab_ != Tab::Games) {
        return viewOf(tab_)->key(message);
    }
    const bool inFilter = message.hwnd == filterField_;
    if (message.wParam == 'F' && GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0) {
        SetFocus(filterField_);
        SendMessageW(filterField_, EM_SETSEL, 0, -1);
        return true;
    }
    if (inFilter && message.wParam == VK_ESCAPE) {
        SetWindowTextW(filterField_, L"");
        return true;
    }
    if (inFilter && message.wParam == VK_DOWN) {
        SetFocus(list_.window());
        return true;
    }
    return false;
}

void MainWindow::onFilter() {
    std::wstring filter = textOf(filterField_);
    if (filter != filter_) {
        filter_ = std::move(filter);
        updateList();
        updateDetails();
    }
}

void MainWindow::showTab(Tab tab) {
    if (tab == tab_) {
        return;
    }
    const HWND focus = GetFocus();
    tab_ = tab;
    for (size_t i = 0; i < tabs_.size(); ++i) {
        setChosen(tabs_[i], i == static_cast<size_t>(tab));
    }
    layout();
    const int games = tab == Tab::Games ? SW_SHOWNA : SW_HIDE;
    // Not on something that is about to be hidden. In a hidden window there is no focus.
    if (focus != nullptr && IsChild(window_, focus)) {
        SetFocus(tabButton(tab));
    }
    lastFocus_ = nullptr;
    for (const HWND control : {filterField_, splitter_.window(), page_.window()}) {
        ShowWindow(control, games);
    }
    list_.show(tab == Tab::Games);
    for (const Tab other : {Tab::Add, Tab::Settings, Tab::Monitors}) {
        viewOf(other)->show(other == tab);
    }
    if (focus != nullptr && IsChild(window_, focus)) {
        SetFocus(startOf(tab));
    }
    if (tab == Tab::Add) {
        requestScan(true);
    }
    log::info("user", [&] { return L"tab " + textOf(tabButton(tab)); });
}

HWND MainWindow::startOf(Tab tab) const {
    switch (tab) {
        case Tab::Games:
            return list_.window();
        case Tab::Add:
            return addView_.start();
        case Tab::Monitors:
            return monitorsView_.start();
        case Tab::Settings:
            break;
    }
    return tabButton(tab);
}

View* MainWindow::viewOf(Tab tab) {
    switch (tab) {
        case Tab::Add:
            return &addView_;
        case Tab::Settings:
            return &settingsView_;
        case Tab::Monitors:
            return &monitorsView_;
        case Tab::Games:
            break;
    }
    return nullptr;
}

void MainWindow::nextTab(bool back) {
    const auto count = static_cast<int>(tabs_.size());
    showTab(static_cast<Tab>((static_cast<int>(tab_) + (back ? count - 1 : 1)) % count));
}

void MainWindow::pullEdge(int x) {
    RECT client{};
    GetClientRect(window_, &client);
    const int width = listWidthAt(x, {client.right, client.bottom}, dpi_);
    if (width != listWidth_) {
        listWidth_ = width;
        layout();
        addView_.setListWidth(width);
        UpdateWindow(window_);
    }
}

void MainWindow::saveListWidth() {
    Settings settings = store_.settings();
    if (settings.listWidth != listWidth_) {
        settings.listWidth = listWidth_;
        if (!store_.setSettings(settings)) {  // Skit samma, det är bara bekvämlighet. No message.
            log::warning("user", [] { return L"the width of the list was not remembered"; });
        }
    }
}

void MainWindow::onCommand(int id, int code) {
    switch (id) {
        case kGames:
        case kFind:
        case kSettings:
        case kMonitors:
            if (code == BN_CLICKED) {
                showTab(id == kGames      ? Tab::Games
                        : id == kFind     ? Tab::Add
                        : id == kSettings ? Tab::Settings
                                          : Tab::Monitors);
            }
            break;
        case kList:
            // At the head of a group the page stays as it is.
            if (code == LBN_SELCHANGE && !list_.selected().empty()) {
                selected_ = list_.selected();
                updateDetails();
            }
            break;
        case kFilter:
            if (code == EN_CHANGE) {
                onFilter();
            }
            break;
        default:
            if (code == BN_CLICKED) {
                page_.command(id);
            }
            break;
    }
}

void MainWindow::onScanReady() {
    std::optional<ScanResult> result = scanner_ ? scanner_->take() : std::nullopt;
    if (result && isCurrent(*result, generation_)) {
        scan_ = std::move(result);
        launcher_.notePlayed();
        updateKeeper();
        refresh();
        if (tab_ == Tab::Settings) {
            settingsView_.refreshScreens();
        }
        page_.scanned();
        launcher_.scanned();
        if (tab_ == Tab::Add && IsWindowVisible(window_)) {
            std::vector<FoundGame> apps;
            for (const RunningGame& app : scan_->running) {
                apps.push_back({.exePath = app.exePath, .name = app.name, .engine = app.engine});
            }
            std::set<std::wstring, PathLess> games;
            for (const RunningGame& game : scan_->games) {
                games.insert(game.exePath);
            }
            addView_.setRunning(apps, games);
        }
    }
}

void MainWindow::updateKeeper() {
    if (keeper_ && scan_) {
        keeper_->update({store_.games(), scan_->games, scan_->monitors,
                         settings_.waitsForShortcut() ? Shortcut{} : store_.settings().shortcut,
                         settings_.waitsForShortcut() ? Shortcut{} : store_.settings().muteShortcut});
    }
}

void MainWindow::onKeeperNews() {
    if (!keeper_) {
        return;
    }
    status_ = keeper_->status();
    for (const GameStatus& game : status_) {
        if (game.scaled && !game.needsRestart) {
            page_.setScaled(game.exePath, true);
        } else if (game.needsRestart || game.state == GameState::Fitted) {
            page_.setScaled(game.exePath, false);
        }
    }
    for (const std::wstring& exePath : newQuestions(status_, asked_, quiet_)) {
        askAbout_.insert(exePath);
    }
    for (const KeeperNotice& notice : keeper_->takeNotices()) {
        const GameProfile* const saved = findGame(store_.games(), notice.exePath);
        const bool isSetUp = saved != nullptr && saved->options.borderless;
        if (isSetUp && notice.kind == KeeperNotice::Kind::NeedsScalingChoice) {
            // The user has pressed the shortcut and waits for something to happen. Windows hides
            // notifications while a game is in front.
            quiet_.erase(notice.exePath);
            askAbout_.insert(notice.exePath);
            continue;
        }
        if (notice.kind == KeeperNotice::Kind::SoundNextStart) {
            if (saved != nullptr && !soundPlace(*saved).empty()) {
                tellAboutSound(*saved);
            }
            continue;
        }
        tray_.notify(noticeText(
            notice.kind,
            saved != nullptr ? saved->name : std::filesystem::path(notice.exePath).stem().native(),
            isSetUp));
    }
    if (!launcher_.awaited().empty() && statusOf(launcher_.awaited()) != nullptr) {
        launcher_.awaitedIsHere();
    }
    if (!noteGame_.empty()) {
        const GameProfile* const game = findGame(store_.games(), noteGame_);
        const GameStatus* const status = statusOf(noteGame_);
        const bool isTrue = status != nullptr && status->sound != SoundState::OnMonitor &&
                            status->sound != SoundState::OwnOutput;
        if (!isTrue || game == nullptr || soundPlace(*game) != notePlace_) {
            note_.close();
            noteGame_.clear();
        }
    }
    updateList();
    updateDetails();
    // Först när spelet är slut: medan fönstret ändras visar det allt möjligt skit en stund.
    if (!cardGame_.empty() && statusOf(cardGame_) == nullptr) {
        closeCard(window_);
    }
    if (!askAbout_.empty()) {
        PostMessageW(window_, kAskScaling, 0, 0);
    }
}

// Där man tittar, alltså på spelet. Windows gömmer sina egna notiser där, de jävlarna.
void MainWindow::tellAboutSound(const GameProfile& game) {
    if (!scan_ || scan_->monitors.empty()) {
        return;
    }
    const std::vector<Monitor>& monitors = scan_->monitors;
    const Monitor* monitor = game.monitor ? findMonitor(monitors, *game.monitor) : nullptr;
    if (monitor == nullptr) {  // With an output of its own, a game needs no screen.
        const auto primary = std::ranges::find_if(monitors, &Monitor::primary);
        monitor = primary != monitors.end() ? &*primary : &monitors.front();
    }
    notePlace_ = soundPlace(game);
    const NoteText text = soundNoteText(game.name, notePlace_);
    noteGame_ = game.exePath;
    note_.show(text.heading, text.text, monitor->bounds, [this] {
        noteGame_.clear();
        log::info("user", [] { return L"clicked the message about the sound away"; });
    });
    log::info("user", [&] {
        return std::format(L"told that the sound of \"{}\" needs a new start: {}", game.exePath,
                           note_.window() != nullptr ? L"done" : L"failed");
    });
}

// Once for each run of a game that waits for it, and each time the user turns on borderless or
// presses the shortcut.
void MainWindow::askAboutScaling() {
    if (closing_ || !keeper_ || !IsWindowEnabled(window_)) {
        return;  // Another message is open. WM_ENABLE leads here again.
    }
    if (settings_.waitsForShortcut()) {
        return;  // The keys that the user presses are not an answer. SettingsHost::waitIsOver leads here again.
    }
    std::wstring path;
    for (const GameStatus& game : status_) {
        if (!askAbout_.contains(game.exePath)) {
            continue;
        }
        if (game.state == GameState::NeedsScalingChoice && !game.needsRestart && path.empty()) {
            path = game.exePath;
        }
        if (game.state == GameState::NeedsScalingChoice || game.state == GameState::Fitted) {
            askAbout_.erase(game.exePath);
        }
    }
    if (path.empty()) {
        return;
    }
    selected_ = path;
    refresh();
    showTab(Tab::Games);
    if (!page_.shown() || !sameGame(page_.shown()->exePath, path)) {
        return;
    }
    path = page_.shown()->exePath;
    open();
    cardGame_ = path;
    const int answer = ask(scalingCard(*page_.shown()));
    cardGame_.clear();
    log::info("user", [&] {
        return std::format(L"question about scaling \"{}\": {}", path,
                           answer == kFixIt    ? L"fix"
                           : answer == kAsItIs ? L"use anyway"
                                               : L"not now");
    });
    // Fönstret kan ha hunnit ändra sig medan frågan var uppe, den fan.
    if (closing_ || !page_.shown() || !sameGame(page_.shown()->exePath, path)) {
        return;
    }
    if (answer == kFixIt) {
        page_.fix();
    } else if (answer == kAsItIs) {
        page_.useAnyway();
    }
}

int MainWindow::ask(const Card& card) { return showCard(window_, card, cardLeft()); }

int MainWindow::cardLeft() const { return layoutNow().page.left + scaled(16); }

void MainWindow::onTray(UINT event) {
    const bool isOpen =
        event == NIN_SELECT || event == NIN_KEYSELECT || event == NIN_BALLOONUSERCLICK;
    if (closing_ || (!isOpen && event != WM_CONTEXTMENU)) {
        return;  // Musen far över ikonen, och Windows berättar det varje jävla gång.
    }
    if (isOpen || !IsWindowEnabled(window_)) {
        open();
    } else {
        const std::vector<TrayLine> lines = trayLines(status_, store_.games());
        std::vector<std::wstring> texts;
        for (const TrayLine& line : lines) {
            texts.push_back(line.text);
        }
        const Tray::Answer answer = tray_.showMenu(texts);
        switch (answer.choice) {
            case Tray::Choice::Open:
                open();
                break;
            case Tray::Choice::Quit:
                quit();
                break;
            case Tray::Choice::Game:
                showGame(lines[answer.line].exePath);
                break;
            case Tray::Choice::None:
                break;
        }
    }
}

void MainWindow::showGame(const std::wstring& path) {
    selected_ = path;
    refresh();
    const auto row = std::ranges::find(rows_, selected_, &GameRow::exePath);
    if (row != rows_.end()) {
        folded_.erase(row->running ? GameGroup::Running : GameGroup::Saved);
        if (!fitsFilter(row->name, filter_)) {
            SetWindowTextW(filterField_, L"");
        }
        updateList();
        list_.select(selected_);
    }
    showTab(Tab::Games);
    open();
}

void MainWindow::open() {
    ShowWindow(window_, IsIconic(window_) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(GetLastActivePopup(window_));
    if (tab_ == Tab::Add) {
        requestScan(true);
    }
}

void MainWindow::quit() {
    log::info("window", [] { return L"quits"; });
    closing_ = true;
    ShowWindow(window_, SW_HIDE);
    launcher_.stop();
    stopKeeper();
    DestroyWindow(window_);
}

LauncherActions MainWindow::launcherActions() {
    return {
        .scan = [this] { return scan_ ? &*scan_ : nullptr; },
        .isStarting = [this](const std::wstring& exePath) { return page_.isStarting(exePath); },
        .pictureOf = [this](const GameRow& game) { return page_.pictureOf(game); },
        .start = [this](const std::wstring& exePath) { return page_.start(exePath); },
        .setCovered =
            [this](bool covered) {
                if (keeper_) {
                    keeper_->setCovered(covered);
                }
            },
        .gameStarted = [this] { refresh(); },
        .gameClosed = [this] { requestScan(true); },
        .batteriesChanged = [this] { updateBatteries(); },
    };
}

PageHost MainWindow::pageHost() {
    return {
        .scan = [this] { return scan_ ? &*scan_ : nullptr; },
        .statusOf = [this](std::wstring_view exePath) { return statusOf(exePath); },
        .outputs = [this] { return outputs_ ? &*outputs_ : nullptr; },
        .ask = [this](const Card& card) { return ask(card); },
        .left = [this] { return cardLeft(); },
        .gamesChanged = [this] { updateKeeper(); },
        .scanAgain = [this] { requestScan(true); },
        .refresh = [this] { refresh(); },
        .select = [this](const std::wstring& exePath) { selected_ = exePath; },
        .askAboutScaling =
            [this](const std::wstring& exePath) {
                quiet_.erase(exePath);
                askAbout_.insert(exePath);
            },
        .toggleMute =
            [this](const std::wstring& exePath) {
                if (keeper_) {
                    keeper_->toggleMute(exePath);
                }
            },
        .runAsAdmin =
            [this] {
                if (!settings_.turnOnAdmin(window_)) {
                    quit();
                }
            },
    };
}

HICON MainWindow::iconOf(const std::wstring& exePath) {
    const std::optional<size_t> row = findSelected(rows_, exePath);
    return icons_ && row ? icons_->get(rows_[*row].exePath, scaled(32), page_.pictureOf(rows_[*row]))
                         : nullptr;
}

MoveHost MainWindow::moveHost() {
    return {
        .monitors = [this] { return scan_ ? &scan_->monitors : nullptr; },
        .outputs = [this] { return outputs_ ? &*outputs_ : nullptr; },
        .changed =
            [this](const std::vector<GameChange>& changes) {
                stayOnPage(changes, quiet_, askAbout_);
                for (const GameChange& change : changes) {
                    if (changesScreen(change)) {
                        page_.setScaled(change.after.exePath, false);  // Known again on its new screen.
                    }
                }
                updateKeeper();
                requestScan(true);
                refresh();
            },
        .tell = [this](const std::wstring& heading,
                       const std::wstring& text) { ask(messageCard(heading, text)); },
    };
}

SettingsHost MainWindow::settingsHost() {
    return {
        .isClosing = [this] { return closing_; },
        .connected = [this] { return scan_ ? &scan_->monitors : nullptr; },
        .holdsShortcut = [this](ShortcutId id) { return keeper_ && keeper_->holdsHotkey(id); },
        .shortcutsChanged = [this] { updateKeeper(); },
        .waitIsOver =
            [this] {
                if (!askAbout_.empty()) {
                    PostMessageW(window_, kAskScaling, 0, 0);
                }
            },
        .shortcutsTried = [this] { updateStatusLine(); },
        .launcherChanged = [this] { launcher_.apply(); },
        .themeChanged = [this] { applyTheme(); },
        .quit = [this] { PostMessageW(window_, kQuit, 0, 0); },
    };
}

AddActions MainWindow::addActions() {
    return {
        .saved = [this] { return store_.games(); },
        .folders =
            [this] {
                const Settings settings = store_.settings();
                return FolderList(settings.gamesFolders, settings.gamesFoldersRemoved);
            },
        .connected = [this] { return scan_ ? &scan_->monitors : nullptr; },
        .rememberFolders =
            [this](const FolderList& folders) {
                Settings settings = store_.settings();
                settings.gamesFolders = folders.folders();
                settings.gamesFoldersRemoved = folders.removed();
                if (!store_.setSettings(settings)) {
                    log::warning("user",
                                 [] { return L"the folders with games were not remembered"; });
                }
                requestScan(true);
            },
        .add =
            [this](const std::vector<GameProfile>& games) {
                const bool done = addGames(games);
                updateKeeper();
                requestScan(true);
                if (done) {
                    showGame(games.front().exePath);
                    SetFocus(list_.window());
                } else {
                    refresh();
                }
                return done;
            },
        .pullEdge = [this](int x) { pullEdge(x); },
        .edgePulled = [this] { saveListWidth(); },
    };
}

bool MainWindow::addGames(const std::vector<GameProfile>& games) {
    for (const GameProfile& game : games) {
        const bool done = store_.upsert(game);
        log::write(done ? log::Level::Info : log::Level::Error, "user", [&] {
            return std::format(L"add \"{}\", \"{}\" with {}, {}: {}", game.exePath, game.name,
                               describe(game.monitor), describe(game.options),
                               done ? L"saved" : L"failed");
        });
        if (!done) {
            ask(messageCard(L"not saved",
                            L"The game was not added.\n\n" + saveError(store_, game.exePath)));
            return false;
        }
    }
    return true;
}

void MainWindow::stopKeeper() {
    if (keeper_ && !keeper_->stop(kStopLimit)) {
        log::warning("window", [] { return L"not all could be undone, the next start does it"; });
    }
    keeper_.reset();
}

// `dropRunning` is for when something has changed that makes a running scan useless.
void MainWindow::requestScan(bool dropRunning) {
    if (!scanner_) {
        return;
    }
    if (dropRunning) {
        ++generation_;
    }
    // All apps are only looked at while the user can see them.
    const bool all = tab_ == Tab::Add && IsWindowVisible(window_);
    scanner_->request({generation_, store_.games(), all,
                       keeper_ ? keeper_->toUndo() : std::set<std::wstring, PathLess>(),
                       store_.settings().gamesFolders,
                       tab_ == Tab::Games && IsWindowVisible(window_) ? selected_ : std::wstring()});
}

void MainWindow::refresh() {
    rows_ = mergeGames(scan_ ? scan_->games : std::vector<RunningGame>(), store_.games());
    const std::optional<size_t> selected = findSelected(rows_, selected_);
    selected_ = selected ? rows_[*selected].exePath : std::wstring();
    if (!wasSelected_ && selected_.empty()) {
        // At the start, the game that runs is most likely what the user came for.
        const auto running = std::ranges::find_if(rows_, &GameRow::running);
        selected_ = running != rows_.end() ? running->exePath : std::wstring();
    }
    wasSelected_ = wasSelected_ || !selected_.empty();
    updateList();
    updateDetails();
    if (tab_ == Tab::Monitors) {
        monitorsView_.refresh();
    }
}

const GameStatus* MainWindow::statusOf(std::wstring_view exePath) const {
    const auto status = std::ranges::find_if(
        status_, [&](const GameStatus& game) { return sameGame(game.exePath, exePath); });
    return status == status_.end() ? nullptr : &*status;
}

void MainWindow::updateList() {
    std::vector<GameListRow> rows;
    for (const ListItem& item : listItems(rows_, filter_, folded_)) {
        const int group = static_cast<int>(item.group);
        if (item.isGroup) {
            rows.push_back({.isGroup = true,
                            .group = group,
                            .folded = item.folded,
                            .count = item.count,
                            .text = groupName(item.group),
                            .word = {L"", item.group == GameGroup::Running ? Tone::Accent
                                                                           : Tone::Dim}});
            continue;
        }
        const GameRow& game = rows_[item.row];
        rows.push_back({.group = group,
                        .text = game.name,
                        .word = rowWord(game, game.running ? statusOf(game.exePath) : nullptr,
                                        page_.factsOf(game)),
                        .icon = iconOf(game.exePath),
                        .key = game.exePath});
    }
    list_.set(std::move(rows), filter_.empty() ? L"" : L"nothing found");
    if (!list_.isAtGroup() && list_.selected() != selected_) {
        list_.select(selected_);
    }
    updateStatusLine();
}

void MainWindow::updateBatteries() {
    batteries_ = launcher_.batteries();
    setText(batteryLine_, batteryText(batteries_));
    ShowWindow(batteryLine_, batteries_.empty() ? SW_HIDE : SW_SHOWNA);
    InvalidateRect(batteryLine_, nullptr, FALSE);
}

void MainWindow::updateStatusLine() {
    const auto running = static_cast<size_t>(std::ranges::count_if(rows_, &GameRow::running));
    setText(gamesLine_, gamesLine(status_, running));
    setText(shortcutLine_, shortcutLine(store_.settings(), elevated_, GZ_VERSION));
}

void MainWindow::updateDetails() {
    const auto row = std::ranges::find_if(
        rows_, [&](const GameRow& candidate) { return candidate.exePath == selected_; });
    if (row != rows_.end()) {
        page_.show(*row);
        return;
    }
    const bool filtered = !filter_.empty() && listItems(rows_, filter_, folded_).empty();
    page_.showNone(emptyPage(scan_ != std::nullopt, !rows_.empty(), filtered));
}

}  // namespace gz
