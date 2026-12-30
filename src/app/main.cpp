#include "app/elevation.h"
#include "app/maintenance.h"
#include "app/main_window.h"
#include "app/single_instance.h"
#include "app/start_log.h"
#include "app/view_model.h"
#include "core/log.h"
#include "core/process.h"
#include "core/store.h"

#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>

#include <format>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kTitle[] = L"unpauz0r";

std::vector<std::wstring> commandLineArguments() {
    int count = 0;
    wchar_t** const list = CommandLineToArgvW(GetCommandLineW(), &count);
    if (list == nullptr) {
        return {};
    }
    std::vector<std::wstring> arguments;
    for (int i = 1; i < count; ++i) {
        arguments.emplace_back(list[i]);
    }
    LocalFree(list);
    return arguments;
}

// How long a second launch tries to reach the first one, or waits for it to end.
constexpr ULONGLONG kPatience = 10000;

// For the installer: 0 if no instance runs any more.
constexpr int kRunsCode = 10;  // For --is-running. The setup knows it too.

int quitInstance(gz::SingleInstance& single, const std::wstring& instance) {
    const ULONGLONG deadline = GetTickCount64() + kPatience;
    bool isAsked = false;
    while (!single.acquire(100)) {
        isAsked = isAsked || gz::MainWindow::requestQuit(instance);
        if (single.error() != 0 || GetTickCount64() >= deadline) {
            gz::log::error("start", [&] {
                return std::format(L"the instance that runs {}",
                                   isAsked ? L"does not quit" : L"could not be asked to quit");
            });
            return 1;
        }
    }
    return 0;
}

int uninstall(const gz::CommandLine& commandLine, const std::filesystem::path& dataDir) {
    const std::wstring exe = gz::currentExe();
    gz::AutostartEntry entry = gz::autostartEntry(commandLine.dataDir);
    const DWORD error = gz::removeAutostart(entry, exe);
    gz::log::write(error == 0 ? gz::log::Level::Info : gz::log::Level::Error, "start", [&] {
        return L"takes away the start entry: " +
               (error == 0 ? std::wstring(L"done") : gz::log::errorText(error));
    });
    bool done = error == 0;
    if (commandLine.forget) {
        gz::log::file().close();
        gz::CompatFlags flags;
        done = gz::forgetEverything(dataDir, flags) && done;
    }
    return done ? 0 : 1;
}

std::filesystem::path usualDataDir() {
    const std::filesystem::path former = gz::formerDataDir();
    return gz::adoptOldData(former, gz::defaultDataDir(),
                            gz::isInstanceThere(gz::instanceName(former)));
}

int runApp(int show) {
    gz::CommandLine commandLine = gz::parseCommandLine(commandLineArguments());
    if (commandLine.dataDir) {
        // En annan process kan starta i en helt annan mapp, för fan.
        commandLine.dataDir = std::filesystem::absolute(*commandLine.dataDir);
    }
    if (!commandLine.elevatedForUser.empty() &&
        commandLine.elevatedForUser != gz::currentUserSid()) {
        return gz::kOtherAccountCode;  // Innan den hinner röra fel användares filer. Det vore en jävla katastrof.
    }
    const std::filesystem::path dataDir =
        commandLine.dataDir ? *commandLine.dataDir : usualDataDir();
    gz::startLog(dataDir);
    if (!commandLine.error.empty()) {
        gz::log::error("start", [&] { return commandLine.error; });
        MessageBoxW(nullptr, commandLine.error.c_str(), kTitle, MB_OK | MB_ICONERROR);
        return 2;
    }
    const std::wstring instance = gz::instanceName(dataDir);
    if (commandLine.job == gz::Job::IsRunning) {
        return gz::isInstanceThere(instance) ? kRunsCode : 0;
    }

    // The other instance may just be starting, with no window yet, or closing. Then this one waits
    // until it can reach the window or take over.
    gz::SingleInstance single(instance);
    if (commandLine.job != gz::Job::Run) {
        const int code = quitInstance(single, instance);
        return code != 0 || commandLine.job == gz::Job::Quit ? code
                                                             : uninstall(commandLine, dataDir);
    }
    bool takesOver = !commandLine.elevatedForUser.empty();
    if (takesOver) {
        gz::log::info("start", [] { return L"takes over as administrator"; });
        gz::announceTakeOver(instance);
    }
    const ULONGLONG deadline = GetTickCount64() + kPatience;
    for (DWORD wait = 0; !single.acquire(wait); wait = 100) {
        if (!takesOver && gz::MainWindow::takeOverFromNormal(instance)) {
            gz::log::info("start", [] {
                return L"runs as administrator and takes over from an instance that does not";
            });
            takesOver = true;
        }
        if (takesOver) {
            if (single.error() == 0 && GetTickCount64() < deadline) {
                continue;
            }
        } else if (commandLine.tray) {
            gz::log::info("start", [] { return L"another instance runs already"; });
            return 0;
        }
        switch (takesOver ? gz::Activation::NoAnswer
                          : gz::MainWindow::activateExisting(instance)) {
            case gz::Activation::InFront:
                gz::log::info("start", [] { return L"handed over to the instance that runs"; });
                return 0;
            case gz::Activation::Behind:
                gz::log::warning("start", [] {
                    return L"handed over to the instance that runs, but its window is not in front";
                });
                MessageBoxW(nullptr,
                            L"unpauz0r is already running, but Windows did not let its window come "
                            L"to the front. Select it in the taskbar.",
                            kTitle, MB_OK | MB_ICONINFORMATION);
                return 0;
            case gz::Activation::NoAnswer:
                break;
        }
        if (single.error() != 0 || GetTickCount64() >= deadline) {
            gz::log::error("start", [&] {
                return single.error() != 0
                           ? L"cannot tell whether another instance runs: " +
                                 gz::log::errorText(single.error())
                           : std::wstring(L"another instance runs but does not respond");
            });
            MessageBoxW(nullptr, gz::blockedMessage(single.error()).c_str(), kTitle,
                        MB_OK | MB_ICONERROR);
            return 1;
        }
    }

    const INITCOMMONCONTROLSEX controls{sizeof(controls),
                                        ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // For the names that screen readers get.

    gz::Store store(dataDir);
    store.load();
    std::wstring news;
    if (store.settings().runAsAdmin && commandLine.elevatedForUser.empty() &&
        !gz::isElevated(GetCurrentProcessId()).value_or(false)) {
        const gz::ElevationResult result =
            gz::restartElevated(commandLine, instance, gz::administratorLauncher(nullptr));
        if (result == gz::ElevationResult::TakenOver) {
            return 0;
        }
        news = gz::elevationMessage(result);
        if (result == gz::ElevationResult::OtherAccount) {
            gz::Settings settings = store.settings();
            settings.runAsAdmin = false;  // Annars blir det samma jävla visa vid varje start.
            store.setSettings(settings);
        }
    }
    gz::MainWindow window(store, dataDir, commandLine);
    if (!window.create(instance, show, news)) {
        gz::log::error("start", [] { return L"the window could not be created"; });
        MessageBoxW(nullptr, L"The window could not be created.", kTitle, MB_OK | MB_ICONERROR);
        return 1;
    }
    return window.run();
}

int runLogged(int show) {
    try {
        const int code = runApp(show);
        gz::log::info("start", [&] { return std::format(L"clean exit with code {}", code); });
        return code;
    } catch (...) {
        gz::log::error("start", [] {
            return L"ends because of an exception: " + gz::log::currentException();
        });
        throw;
    }
}

}  // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int show) {
    return runLogged(show);
}
