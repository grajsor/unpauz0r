#include "app/game_starter.h"

#include "core/process.h"

#include <ole2.h>  // First, for the rest.

#include <exdisp.h>
#include <shellapi.h>
#include <shldisp.h>
#include <shlguid.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <wrl/client.h>

#include <filesystem>
#include <system_error>

namespace gz {
namespace {

using Microsoft::WRL::ComPtr;

class Text {
public:
    explicit Text(const std::wstring& text) : text_(SysAllocString(text.c_str())) {}
    ~Text() { SysFreeString(text_); }
    Text(const Text&) = delete;
    Text& operator=(const Text&) = delete;
    operator BSTR() const { return text_; }
    VARIANT variant() const {
        VARIANT value{};
        value.vt = VT_BSTR;
        value.bstrVal = text_;
        return value;
    }

private:
    BSTR text_;
};

// The object with which scripts use the desktop. It does its work in the Explorer that runs.
HRESULT desktopShell(ComPtr<IShellDispatch2>& shell) {
    ComPtr<IShellWindows> windows;
    HRESULT result =
        CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(&windows));
    ComPtr<IDispatch> desktop;
    if (SUCCEEDED(result)) {
        VARIANT place{};
        place.vt = VT_I4;
        place.lVal = CSIDL_DESKTOP;
        VARIANT none{};
        long window = 0;
        result = windows->FindWindowSW(&place, &none, SWC_DESKTOP, &window, SWFO_NEEDDISPATCH,
                                       &desktop);
        if (result == S_FALSE) {
            result = E_FAIL;
        }
    }
    ComPtr<IShellBrowser> browser;
    if (SUCCEEDED(result)) {
        result = IUnknown_QueryService(desktop.Get(), SID_STopLevelBrowser, IID_PPV_ARGS(&browser));
    }
    ComPtr<IShellView> view;
    if (SUCCEEDED(result)) {
        result = browser->QueryActiveShellView(&view);
    }
    ComPtr<IDispatch> background;
    if (SUCCEEDED(result)) {
        result = view->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(&background));
    }
    ComPtr<IShellFolderViewDual> folder;
    if (SUCCEEDED(result)) {
        result = background.As(&folder);
    }
    ComPtr<IDispatch> application;
    if (SUCCEEDED(result)) {
        result = folder->get_Application(&application);
    }
    return SUCCEEDED(result) ? application.As(&shell) : result;
}

// As if the user had clicked on it there. So it does not get the rights of unpauz0r.
DWORD openInExplorer(const std::wstring& target, const std::wstring& folder) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    HRESULT result = S_OK;
    {
        ComPtr<IShellDispatch2> shell;
        result = desktopShell(shell);
        if (SUCCEEDED(result)) {
            AllowSetForegroundWindow(ASFW_ANY);  // Annars öppnas spelet bakom det här jävla fönstret.
            const VARIANT none{};
            const Text directory(folder);
            VARIANT show{};
            show.vt = VT_I4;
            show.lVal = SW_SHOWNORMAL;
            result = shell->ShellExecute(Text(target), none,
                                         folder.empty() ? none : directory.variant(), none, show);
        }
    }
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
    return SUCCEEDED(result) ? 0 : static_cast<DWORD>(result);
}

bool isSelfElevated() {
    static const bool elevated = gz::isElevated(GetCurrentProcessId()).value_or(true);
    return elevated;
}

}  // namespace

DWORD GameStarter::start(const std::wstring& exePath, const SteamLookup& steam) {
    if (steam.match == SteamMatch::Found) {
        const std::optional<DWORD> pid = steam_->runningPid();
        if (!pid) {
            return open(startLink(steam), {});
        }
        return isElevated(*pid) ? ERROR_ELEVATION_REQUIRED : steam_->startGame(steam);
    }
    const std::filesystem::path exe = exePath;
    std::error_code error;
    if (!std::filesystem::is_regular_file(exe, error)) {
        return ERROR_FILE_NOT_FOUND;
    }
    return open(exePath, exe.parent_path().native());
}

bool GameStarter::isElevated(DWORD pid) const {
    return !isSelfElevated() && gz::isElevated(pid).value_or(false);
}

DWORD GameStarter::open(const std::wstring& target, const std::wstring& folder) {
    return openAsUser(target, folder);
}

DWORD openAsUser(const std::wstring& target, const std::wstring& folder) {
    if (isSelfElevated()) {
        return openInExplorer(target, folder);
    }
    SHELLEXECUTEINFOW info{};
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    info.lpFile = target.c_str();
    info.lpDirectory = folder.empty() ? nullptr : folder.c_str();
    info.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&info) ? 0 : GetLastError();
}

}  // namespace gz
