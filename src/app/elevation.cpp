#include "app/elevation.h"

#include "core/log.h"
#include "core/process.h"

#include <shellapi.h>

#include <chrono>
#include <format>
#include <iterator>
#include <utility>

namespace gz {
namespace {

// Tills den nya processen har tagit över. Det kan ta en jävla tid på en upptagen dator.
constexpr DWORD kPatience = 15000;

std::wstring eventName(const std::wstring& instance) {
    return L"Local\\" + instance + L"-takeover";
}

ElevationResult resultOf(HANDLE process, HANDLE takenOver) {
    const HANDLE handles[] = {takenOver, process};
    switch (WaitForMultipleObjects(static_cast<DWORD>(std::size(handles)), handles, FALSE,
                                   kPatience)) {
        case WAIT_OBJECT_0:
            return ElevationResult::TakenOver;
        case WAIT_OBJECT_0 + 1: {
            DWORD code = 0;
            GetExitCodeProcess(process, &code);
            return code == kOtherAccountCode ? ElevationResult::OtherAccount
                                             : ElevationResult::Failed;
        }
    }
    // Den får för fan inte ta över senare, när den här har gått vidare.
    TerminateProcess(process, 1);
    return ElevationResult::Failed;
}

const wchar_t* nameOf(ElevationResult result) {
    switch (result) {
        case ElevationResult::TakenOver:
            return L"it takes over";
        case ElevationResult::Refused:
            return L"refused";
        case ElevationResult::OtherAccount:
            return L"it would run with another account";
        case ElevationResult::Failed:
            break;
    }
    return L"failed";
}

}  // namespace

std::wstring quoteArgument(const std::wstring& argument) {
    if (!argument.empty() && argument.find_first_of(L" \t\"") == std::wstring::npos) {
        return argument;
    }
    std::wstring result = L"\"";
    size_t backslashes = 0;
    for (const wchar_t c : argument) {
        // Bara de före ett citattecken ska dubblas. Vem fan kom på det?
        if (c == L'"') {
            result.append(backslashes + 1, L'\\');
        }
        backslashes = c == L'\\' ? backslashes + 1 : 0;
        result += c;
    }
    result.append(backslashes, L'\\');
    return result + L'"';
}

std::wstring commandLineText(const CommandLine& commandLine) {
    std::wstring result;
    const auto add = [&](const std::wstring& argument) {
        result += (result.empty() ? L"" : L" ") + quoteArgument(argument);
    };
    if (commandLine.tray) {
        add(L"--tray");
    }
    if (commandLine.dataDir) {
        add(L"--data-dir");
        add(commandLine.dataDir->native());
    }
    if (!commandLine.elevatedForUser.empty()) {
        add(L"--elevated-for");
        add(commandLine.elevatedForUser);
    }
    return result;
}

Launcher administratorLauncher(HWND owner) {
    return [owner](const std::wstring& arguments) {
        const std::wstring exe = currentExe();
        SHELLEXECUTEINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
        info.hwnd = owner;
        info.lpVerb = L"runas";
        info.lpFile = exe.c_str();
        info.lpParameters = arguments.c_str();
        info.nShow = SW_SHOWNORMAL;
        Launched result;
        if (!ShellExecuteExW(&info)) {
            result.error = GetLastError();
        }
        result.process = info.hProcess;
        return result;
    };
}

ElevationResult restartElevated(CommandLine commandLine, const std::wstring& instance,
                                const Launcher& launch) {
    ElevationResult result = ElevationResult::Failed;
    DWORD error = 0;
    commandLine.elevatedForUser = currentUserSid();
    const HANDLE takenOver = CreateEventW(nullptr, TRUE, FALSE, eventName(instance).c_str());
    if (takenOver == nullptr || commandLine.elevatedForUser.empty()) {
        error = GetLastError();
    } else {
        ResetEvent(takenOver);
        const Launched launched = launch(commandLineText(commandLine));
        error = launched.error;
        if (launched.process != nullptr) {
            result = resultOf(launched.process, takenOver);
            CloseHandle(launched.process);
        } else if (error == ERROR_CANCELLED) {
            result = ElevationResult::Refused;
        }
    }
    if (takenOver != nullptr) {
        CloseHandle(takenOver);
    }
    log::write(result == ElevationResult::TakenOver ? log::Level::Info : log::Level::Warning,
               "start", [&] {
                   return std::format(L"start again as administrator: {}{}", nameOf(result),
                                      error == 0 ? L"" : L", " + log::errorText(error));
               });
    return result;
}

AutostartEntry autostartEntry(const std::optional<std::filesystem::path>& dataDir) {
    return AutostartEntry(kRunKey, dataDir ? instanceName(*dataDir) : L"unpauz0r",
                          commandLineText({.dataDir = dataDir, .tray = true}));
}

void announceTakeOver(const std::wstring& instance) {
    const HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, eventName(instance).c_str());
    if (event != nullptr) {
        SetEvent(event);
        CloseHandle(event);
    }
}

}  // namespace gz
