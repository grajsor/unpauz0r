#include "app/choose_file.h"

#include <shobjidl.h>
#include <wrl/client.h>

namespace gz {

using Microsoft::WRL::ComPtr;

std::vector<std::wstring> chooseFile(HWND window, FileKind kind, const std::wstring& start) {
    const bool folders = kind == FileKind::Folders;
    std::vector<std::wstring> chosen;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    {
        ComPtr<IFileOpenDialog> dialog;
        ComPtr<IShellItemArray> items;
        DWORD count = 0;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&dialog)))) {
            DWORD options = 0;
            dialog->GetOptions(&options);
            dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST |
                               (folders ? FOS_PICKFOLDERS | FOS_ALLOWMULTISELECT
                                        : FOS_FILEMUSTEXIST));
            const COMDLG_FILTERSPEC types =
                kind == FileKind::Picture
                    ? COMDLG_FILTERSPEC{L"Pictures and icons",
                                        L"*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.ico;*.exe"}
                    : COMDLG_FILTERSPEC{L"Programs", L"*.exe"};
            if (!folders) {
                dialog->SetFileTypes(1, &types);
            }
            dialog->SetTitle(folders                     ? L"Folders with games"
                             : kind == FileKind::Picture ? L"The picture of the game"
                                                         : L"The exe of the game");
            ComPtr<IShellItem> folder;
            if (!start.empty() && SUCCEEDED(SHCreateItemFromParsingName(start.c_str(), nullptr,
                                                                        IID_PPV_ARGS(&folder)))) {
                dialog->SetFolder(folder.Get());
            }
            if (SUCCEEDED(dialog->Show(window)) && SUCCEEDED(dialog->GetResults(&items))) {
                items->GetCount(&count);
            }
        }
        for (DWORD i = 0; i < count; ++i) {
            ComPtr<IShellItem> item;
            PWSTR path = nullptr;
            if (SUCCEEDED(items->GetItemAt(i, &item)) &&
                SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                chosen.emplace_back(path);
                CoTaskMemFree(path);
            }
        }
    }
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
    return chosen;
}

}  // namespace gz
