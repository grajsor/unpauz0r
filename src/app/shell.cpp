#include "app/shell.h"

#include "core/process.h"

#include <objbase.h>
#include <shlobj.h>

#include <string>

namespace gz {

HRESULT showInExplorer(const std::filesystem::path& file) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    PIDLIST_ABSOLUTE item = nullptr;
    HRESULT result = SHParseDisplayName(file.c_str(), nullptr, &item, 0, nullptr);
    if (SUCCEEDED(result)) {
        result = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
    }
    CoTaskMemFree(item);
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
    return result;
}

bool isInProgramFiles() {
    const std::wstring exe = currentExe();
    PWSTR folder = nullptr;
    const bool found = SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFiles, 0, nullptr, &folder));
    const std::wstring programs = found ? std::wstring(folder) + L"\\" : std::wstring();
    CoTaskMemFree(folder);
    return found && exe.size() > programs.size() &&
           CompareStringOrdinal(exe.c_str(), static_cast<int>(programs.size()), programs.c_str(),
                                static_cast<int>(programs.size()), TRUE) == CSTR_EQUAL;
}

}  // namespace gz
