#pragma once

#include <windows.h>

#include <functional>
#include <memory>
#include <string>

namespace gz {

// The icons of games, read by a thread of its own, as a file can be on a drive that has to wake up.
class Icons {
public:
    // `notify` tells that get() has something new. It is called on that thread.
    explicit Icons(std::function<void()> notify);
    ~Icons();
    Icons(const Icons&) = delete;
    Icons& operator=(const Icons&) = delete;

    // Never waits: until the icon is there it is the general one of Windows. It stays that if the
    // file has none, or cannot be read. Valid as long as this object.
    // `picture` is a file with a picture that is better, or empty. What is behind a question mark in it
    // only tells it from an older one.
    HICON get(const std::wstring& exe, int size, const std::wstring& picture = {});
    // The same, but null while it is read.
    HICON find(const std::wstring& exe, int size, const std::wstring& picture = {});

private:
    struct State;
    std::shared_ptr<State> state_;  // Shared with the thread, which may outlive this object.
};

}  // namespace gz
