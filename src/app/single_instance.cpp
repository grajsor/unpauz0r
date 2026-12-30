#include "app/single_instance.h"

#include <sddl.h>

namespace gz {
namespace {

// Waiting is all that anyone needs to do, and all that others may do. Without this, a mutex made by
// an instance run as administrator is out of reach for a normal one.
constexpr wchar_t kSecurity[] = L"D:(A;;GA;;;SY)(A;;GA;;;OW)(A;;0x00100000;;;AU)";

}  // namespace

SingleInstance::SingleInstance(const std::wstring& name) {
    SECURITY_ATTRIBUTES security{sizeof(security)};
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(
            kSecurity, SDDL_REVISION_1, &security.lpSecurityDescriptor, nullptr)) {
        error_ = GetLastError();
        return;
    }
    // Asks for no more than SYNCHRONIZE, which is also enough to release it.
    mutex_ = CreateMutexExW(&security, (L"Local\\" + name).c_str(), 0, SYNCHRONIZE);
    if (mutex_ == nullptr) {
        error_ = GetLastError();
    }
    LocalFree(security.lpSecurityDescriptor);
}

SingleInstance::~SingleInstance() {
    if (owned_) {
        ReleaseMutex(mutex_);
    }
    if (mutex_ != nullptr) {
        CloseHandle(mutex_);
    }
}

bool SingleInstance::acquire(DWORD milliseconds) {
    if (mutex_ == nullptr) {
        return false;
    }
    const DWORD result = WaitForSingleObject(mutex_, milliseconds);
    owned_ = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    return owned_;
}

bool isInstanceThere(const std::wstring& name) {
    const HANDLE mutex = OpenMutexW(SYNCHRONIZE, FALSE, (L"Local\\" + name).c_str());
    if (mutex != nullptr) {
        CloseHandle(mutex);
    }
    return mutex != nullptr || GetLastError() == ERROR_ACCESS_DENIED;
}

}  // namespace gz
