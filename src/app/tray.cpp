#include "app/tray.h"

#include "app/resource.h"
#include "core/log.h"
#include "ui/menu.h"

#include <commctrl.h>
#include <shellapi.h>

#include <algorithm>
#include <iterator>

namespace gz {
namespace {

constexpr UINT kIconId = 1;
constexpr wchar_t kName[] = L"unpauz0r";

NOTIFYICONDATAW dataFor(HWND owner) {
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = owner;
    data.uID = kIconId;
    return data;
}

template <size_t Size>
void copyText(wchar_t (&target)[Size], const std::wstring& text) {
    const size_t length = std::min(text.size(), Size - 1);
    std::copy_n(text.begin(), length, target);
    target[length] = L'\0';
}

// In a menu, `&` marks an access key.
std::wstring forMenu(const std::wstring& text) {
    std::wstring result;
    for (const wchar_t c : text) {
        result += c;
        if (c == L'&') {
            result += c;
        }
    }
    return result;
}

}  // namespace

UINT Tray::restartMessage() {
    static const UINT message = RegisterWindowMessageW(L"TaskbarCreated");
    return message;
}

bool Tray::add(HWND owner, UINT message) {
    remove();
    owner_ = owner;
    LoadIconMetric(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_APP), LIM_SMALL, &icon_);
    NOTIFYICONDATAW data = dataFor(owner);
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    data.uCallbackMessage = message;
    data.hIcon = icon_;
    copyText(data.szTip, kName);
    data.uVersion = NOTIFYICON_VERSION_4;
    if (!Shell_NotifyIconW(NIM_ADD, &data)) {
        log::warning("tray", [] { return L"the icon could not be added, there may be no taskbar"; });
        return false;
    }
    Shell_NotifyIconW(NIM_SETVERSION, &data);
    return true;
}

void Tray::remove() {
    if (owner_ != nullptr) {
        NOTIFYICONDATAW data = dataFor(owner_);
        Shell_NotifyIconW(NIM_DELETE, &data);
        owner_ = nullptr;
    }
    if (icon_ != nullptr) {
        DestroyIcon(icon_);
        icon_ = nullptr;
    }
}

void Tray::notify(const std::wstring& text) {
    if (owner_ == nullptr) {
        return;
    }
    NOTIFYICONDATAW data = dataFor(owner_);
    data.uFlags = NIF_INFO;
    data.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
    copyText(data.szInfoTitle, kName);
    copyText(data.szInfo, text);
    Shell_NotifyIconW(NIM_MODIFY, &data);
}

Tray::Answer Tray::showMenu(const std::vector<std::wstring>& lines) {
    enum : int { kOpen = 1, kQuit, kFirstLine };
    std::vector<MenuItem> items{{kOpen, L"&Open unpauz0r"}, {}};
    for (size_t i = 0; i < lines.size(); ++i) {
        items.push_back({kFirstLine + static_cast<int>(i), forMenu(lines[i])});
    }
    if (!lines.empty()) {
        items.push_back({});
    }
    items.push_back({kQuit, L"&Quit"});
    POINT at{};
    GetCursorPos(&at);
    SetForegroundWindow(owner_);  // Annars stängs inte menyn av ett klick bredvid. Tack för den, Windows.
    const HWND owner = owner_;
    const int chosen = gz::showMenu(owner, {at.x, at.y, at.x, at.y}, items, MenuPlace::Above);
    PostMessageW(owner, WM_NULL, 0, 0);
    if (chosen >= kFirstLine) {
        return {Choice::Game, static_cast<size_t>(chosen - kFirstLine)};
    }
    return {chosen == kOpen ? Choice::Open : chosen == kQuit ? Choice::Quit : Choice::None};
}

}  // namespace gz
