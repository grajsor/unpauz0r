#include "core/game_helper.h"
#include "core/process.h"

#include "helper/protocol.h"

#include <iterator>
#include <string_view>
#include <utility>

namespace gz {
namespace {

UINT messageId(const wchar_t* name) {
    return RegisterWindowMessageW(name);
}

// A 32-bit game cannot load the helper. Windows would run it in unpauz0r instead.
DWORD checkMachine(HANDLE process) {
    USHORT machine = IMAGE_FILE_MACHINE_UNKNOWN;
    USHORT native = IMAGE_FILE_MACHINE_UNKNOWN;
    if (!IsWow64Process2(process, &machine, &native)) {
        return GetLastError();
    }
    return machine == IMAGE_FILE_MACHINE_UNKNOWN ? 0 : ERROR_EXE_MACHINE_TYPE_MISMATCH;
}

// Gives the game a handle to this process that is only good for waiting.
DWORD giveSelf(HANDLE process, HANDLE& given) {
    return DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), process, &given, SYNCHRONIZE,
                           FALSE, 0)
               ? 0
               : GetLastError();
}

}  // namespace

DWORD GameHelper::start(HWND window, const std::filesystem::path& file, bool believe) {
    stop();
    DWORD pid = 0;
    const DWORD thread = GetWindowThreadProcessId(window, &pid);
    if (thread == 0) {
        return ERROR_INVALID_WINDOW_HANDLE;
    }
    const HANDLE process =
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_DUP_HANDLE, FALSE, pid);
    if (process == nullptr) {
        return GetLastError();
    }
    DWORD error = checkMachine(process);
    if (error == 0 && module_ == nullptr) {
        module_ = LoadLibraryW(file.c_str());
        error = module_ != nullptr ? 0 : GetLastError();
    }
    if (error == 0) {
        const auto procedure = reinterpret_cast<HOOKPROC>(
            reinterpret_cast<void*>(GetProcAddress(module_, "gz_hook")));
        hook_ = procedure != nullptr
                    ? SetWindowsHookExW(WH_GETMESSAGE, procedure, module_, thread)
                    : nullptr;
        error = hook_ != nullptr ? 0 : GetLastError();
    }
    HANDLE self = nullptr;
    if (error == 0) {
        error = giveSelf(process, self);
    }
    // The game loads the helper when it takes this message.
    if (error == 0 && !PostMessageW(window, messageId(helper::kStart),
                                    reinterpret_cast<WPARAM>(self), believe)) {
        error = GetLastError();
    }
    CloseHandle(process);
    if (error != 0) {
        if (hook_ != nullptr) {
            UnhookWindowsHookEx(std::exchange(hook_, nullptr));
        }
        return error;
    }
    window_ = window;
    believe_ = believe;
    return 0;
}

void GameHelper::believe(bool inFront) {
    if (believe_ != inFront && works()) {
        believe_ = inFront;
        SendNotifyMessageW(window_, messageId(helper::kBelieve), inFront, 0);
    }
}

void GameHelper::stop() {
    if (window_ != nullptr) {
        SendNotifyMessageW(window_, messageId(helper::kStop), 0, 0);
        window_ = nullptr;
    }
    if (hook_ != nullptr) {
        UnhookWindowsHookEx(std::exchange(hook_, nullptr));
    }
    if (module_ != nullptr) {
        FreeLibrary(std::exchange(module_, nullptr));
    }
}

bool GameHelper::works() const {
    return window_ != nullptr && GetPropW(window_, helper::kProperty) != nullptr;
}

std::wstring GameHelper::found() const {
    const auto bits = reinterpret_cast<ULONG_PTR>(GetPropW(window_, helper::kProperty));
    std::wstring names;
    for (size_t i = 0; i < std::size(helper::kFunctions); ++i) {
        if ((bits >> (i + 1) & 1) != 0) {
            const std::string_view name = helper::kFunctions[i];
            names += (names.empty() ? L"" : L", ") + std::wstring(name.begin(), name.end());
        }
    }
    return names;
}

std::filesystem::path helperFile() {
    return std::filesystem::path(currentExe()).replace_filename(GZ_HELPER_FILE);
}

}  // namespace gz
