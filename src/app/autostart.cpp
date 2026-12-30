#include "app/autostart.h"

#include "app/elevation.h"
#include "core/log.h"
#include "core/process.h"

#include <comdef.h>
#include <taskschd.h>
#include <wrl/client.h>

#include <format>
#include <optional>
#include <vector>

namespace gz {
namespace {

using Microsoft::WRL::ComPtr;

// Windows startar inte längre rader än så från Run. Gränsen är löjligt jävla låg.
constexpr size_t kMaxRunCommand = 260;

// COM så länge den här lever. Någon annan jävel kan redan ha startat det.
class Com {
public:
    Com() : result_(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~Com() {
        if (SUCCEEDED(result_)) {
            CoUninitialize();
        }
    }
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;

private:
    const HRESULT result_;
};

// The Windows error in a result of COM, if it is one.
DWORD errorOf(HRESULT result) {
    return SUCCEEDED(result)                             ? 0
           : HRESULT_FACILITY(result) == FACILITY_WIN32 ? static_cast<DWORD>(HRESULT_CODE(result))
                                                        : static_cast<DWORD>(result);
}

HRESULT openFolder(ComPtr<ITaskFolder>& folder) {
    ComPtr<ITaskService> service;
    HRESULT result = CoCreateInstance(CLSID_TaskScheduler, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_PPV_ARGS(&service));
    if (SUCCEEDED(result)) {
        const _variant_t none;
        result = service->Connect(none, none, none, none);
    }
    return SUCCEEDED(result) ? service->GetFolder(_bstr_t(L"\\"), &folder) : result;
}

std::wstring escaped(const std::wstring& text) {
    std::wstring result;
    for (const wchar_t c : text) {
        switch (c) {
            case L'&':
                result += L"&amp;";
                break;
            case L'<':
                result += L"&lt;";
                break;
            case L'>':
                result += L"&gt;";
                break;
            default:
                result += c;
        }
    }
    return result;
}

std::wstring quoted(const std::wstring& exe) {
    return L"\"" + exe + L"\"";
}

struct FoundTask {
    bool exists = false;
    bool right = false;
};
FoundTask findTask(const std::wstring& name, const std::wstring& exe,
                   const std::wstring& arguments) {
    FoundTask found;
    ComPtr<ITaskFolder> folder;
    ComPtr<IRegisteredTask> task;
    if (FAILED(openFolder(folder)) || FAILED(folder->GetTask(_bstr_t(name.c_str()), &task))) {
        return found;
    }
    found.exists = true;
    ComPtr<ITaskDefinition> definition;
    ComPtr<IPrincipal> principal;
    ComPtr<IActionCollection> actions;
    ComPtr<IAction> action;
    ComPtr<IExecAction> start;
    TASK_RUNLEVEL_TYPE level = TASK_RUNLEVEL_LUA;
    VARIANT_BOOL enabled = VARIANT_FALSE;
    _bstr_t path;
    _bstr_t given;
    if (SUCCEEDED(task->get_Enabled(&enabled)) && SUCCEEDED(task->get_Definition(&definition)) &&
        SUCCEEDED(definition->get_Principal(&principal)) &&
        SUCCEEDED(principal->get_RunLevel(&level)) &&
        SUCCEEDED(definition->get_Actions(&actions)) && SUCCEEDED(actions->get_Item(1, &action)) &&
        SUCCEEDED(action.As(&start)) && SUCCEEDED(start->get_Path(path.GetAddress())) &&
        SUCCEEDED(start->get_Arguments(given.GetAddress()))) {
        const auto text = [](const _bstr_t& value) {
            return value.length() == 0 ? std::wstring() : std::wstring(value, value.length());
        };
        found.right = enabled != VARIANT_FALSE && level == TASK_RUNLEVEL_HIGHEST &&
                      text(path) == quoted(exe) && text(given) == arguments;
    }
    return found;
}

DWORD makeTask(const std::wstring& name, const std::wstring& xml) {
    ComPtr<ITaskFolder> folder;
    HRESULT result = openFolder(folder);
    if (SUCCEEDED(result)) {
        const _variant_t none;
        ComPtr<IRegisteredTask> task;
        result = folder->RegisterTask(_bstr_t(name.c_str()), _bstr_t(xml.c_str()),
                                      TASK_CREATE_OR_UPDATE, none, none,
                                      TASK_LOGON_INTERACTIVE_TOKEN, none, &task);
    }
    return errorOf(result);
}

DWORD deleteTask(const std::wstring& name) {
    ComPtr<ITaskFolder> folder;
    HRESULT result = openFolder(folder);
    if (SUCCEEDED(result)) {
        result = folder->DeleteTask(_bstr_t(name.c_str()), 0);
    }
    return errorOf(result);
}

std::optional<std::wstring> readValue(const std::wstring& key, const std::wstring& name) {
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name.c_str(), RRF_RT_REG_SZ, nullptr, nullptr,
                     &size) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    std::vector<wchar_t> text(size / sizeof(wchar_t) + 1);
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name.c_str(), RRF_RT_REG_SZ, nullptr,
                     text.data(), &size) != ERROR_SUCCESS) {
        return std::nullopt;
    }
    return std::wstring(text.data());
}

void logChange(const wchar_t* what, DWORD error) {
    log::write(error == 0 ? log::Level::Info : log::Level::Error, "start", [&] {
        return std::format(L"start with Windows: {}: {}", what,
                           error == 0 ? L"done" : log::errorText(error));
    });
}

}  // namespace

Autostart wantedAutostart(const Settings& settings) {
    return !settings.startWithWindows ? Autostart::Off
           : settings.runAsAdmin      ? Autostart::Task
                                      : Autostart::RunKey;
}

Autostart possibleAutostart(const Settings& settings, bool elevated, Autostart current) {
    const Autostart wanted = wantedAutostart(settings);
    return wanted == Autostart::Task && !elevated && current != Autostart::Task
               ? Autostart::RunKey
               : wanted;
}

std::wstring AutostartEntry::runCommand(const std::wstring& exe) const {
    return quoted(exe) + (arguments_.empty() ? L"" : L" " + arguments_);
}

Autostart AutostartEntry::current(const std::wstring& exe) const {
    const Com com;
    return findTask(name_, exe, arguments_).right           ? Autostart::Task
           : readValue(runKey_, name_) == runCommand(exe) ? Autostart::RunKey
                                                          : Autostart::Off;
}

DWORD AutostartEntry::apply(Autostart wanted, const std::wstring& exe) {
    const Com com;
    const FoundTask task = findTask(name_, exe, arguments_);
    const std::optional<std::wstring> value = readValue(runKey_, name_);
    // Den nya först, så att det för fan alltid finns en.
    if (wanted == Autostart::Task && !task.right) {
        const DWORD error = makeTask(name_, taskXml(exe, arguments_, currentUserSid()));
        logChange(L"making the task", error);
        if (error != 0) {
            return error;
        }
    }
    if (wanted == Autostart::RunKey && value != runCommand(exe)) {
        const std::wstring command = runCommand(exe);
        const DWORD error =
            command.size() > kMaxRunCommand
                ? ERROR_FILENAME_EXCED_RANGE
                : static_cast<DWORD>(RegSetKeyValueW(
                      HKEY_CURRENT_USER, runKey_.c_str(), name_.c_str(), REG_SZ, command.c_str(),
                      static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t))));
        logChange(L"writing the Run key", error);
        if (error != 0) {
            return error;
        }
    }
    DWORD result = 0;
    if (wanted != Autostart::RunKey && value) {
        result = static_cast<DWORD>(
            RegDeleteKeyValueW(HKEY_CURRENT_USER, runKey_.c_str(), name_.c_str()));
        logChange(L"removing it from the Run key", result);
    }
    if (wanted != Autostart::Task && task.exists) {
        result = deleteTask(name_);
        logChange(L"removing the task", result);
    }
    return result;
}

std::wstring taskXml(const std::wstring& exe, const std::wstring& arguments,
                     const std::wstring& user) {
    return L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>"
           L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">"
           L"<RegistrationInfo><Description>Starts unpauz0r as administrator when you sign in. "
           L"Turn it off in the settings of unpauz0r.</Description></RegistrationInfo>"
           L"<Triggers><LogonTrigger><Enabled>true</Enabled><UserId>" +
           escaped(user) +
           L"</UserId></LogonTrigger></Triggers>"
           L"<Principals><Principal id=\"Author\"><UserId>" +
           escaped(user) +
           L"</UserId><LogonType>InteractiveToken</LogonType>"
           L"<RunLevel>HighestAvailable</RunLevel></Principal></Principals>"
           L"<Settings><MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>"
           L"<DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>"
           L"<StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>"
           L"<ExecutionTimeLimit>PT0S</ExecutionTimeLimit><Priority>5</Priority></Settings>"
           L"<Actions Context=\"Author\"><Exec><Command>" +
           escaped(quoted(exe)) + L"</Command><Arguments>" + escaped(arguments) +
           L"</Arguments></Exec></Actions></Task>";
}

}  // namespace gz
