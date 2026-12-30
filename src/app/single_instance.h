#pragma once

#include <windows.h>

#include <string>

namespace gz {

// Held for as long as this app uses its data folder, so that no second instance in this user
// session does. Also works between an instance run as administrator and a normal one.
class SingleInstance {
public:
    // `name` is from instanceName().
    explicit SingleInstance(const std::wstring& name);
    ~SingleInstance();
    SingleInstance(const SingleInstance&) = delete;
    SingleInstance& operator=(const SingleInstance&) = delete;

    // The Windows error if it cannot be told whether there is another instance, else 0. acquire()
    // then returns false without waiting.
    DWORD error() const { return error_; }

    // False if another instance, or another thread, still holds it when the time is up.
    bool acquire(DWORD milliseconds);

private:
    HANDLE mutex_ = nullptr;
    DWORD error_ = 0;
    bool owned_ = false;
};

// Whether an instance with this name runs, or is just starting.
bool isInstanceThere(const std::wstring& name);

}  // namespace gz
