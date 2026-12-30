#pragma once

#include <windows.h>

#include <string>

namespace gz {

struct WebAnswer {
    DWORD error = 0;  // Of Windows, if there is no answer. Also if it is too large.
    int status = 0;
    std::string bytes;
};

// Can be used on several threads at once.
class Web {
public:
    Web();
    ~Web();
    Web(const Web&) = delete;
    Web& operator=(const Web&) = delete;

    // Gets what is at `url`, and waits for it, so not on the thread of a window. Only encrypted, but for
    // this PC itself. Follows no redirection, or the key could get to another site. `key` may be empty.
    WebAnswer get(const std::string& url, const std::string& key, size_t mostBytes) const;

private:
    void* session_ = nullptr;  // Keeps connections for what comes next.
};

}  // namespace gz
