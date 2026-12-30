#pragma once

#include "core/game_window.h"
#include "core/process.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace gz {

struct JournalWindow {
    std::wstring exePath;
    ProcessId process;
    uint64_t hwnd = 0;
    WindowState original;
};

// Windows remembers these for each program, also after it has ended.
struct JournalSound {
    std::wstring exePath;
    std::wstring output;  // Where unpauz0r has sent its sound. Empty if it has not.
    std::vector<std::wstring> muted;  // Outputs on which unpauz0r has muted it.

    bool empty() const { return output.empty() && muted.empty(); }
    bool operator==(const JournalSound&) const = default;
};

struct JournalData {
    std::vector<JournalWindow> windows;
    bool controller = false;
    bool mouse = false;
    std::vector<JournalSound> sound;

    bool empty() const { return windows.empty() && !controller && !mouse && sound.empty(); }
};

// What is to be undone if unpauz0r ends without doing it itself, in `restore.json` in the data
// folder. Save it before each change. There is no file when there is nothing to undo.
class Journal {
public:
    explicit Journal(const std::filesystem::path& dataDir) : path_(dataDir / L"restore.json") {}

    // Empty if there is no file. A damaged one is set aside.
    JournalData load();

    // False if it could not be written. Then the file is as before.
    bool save(const JournalData& data);

private:
    std::filesystem::path path_;
    std::optional<std::string> saved_;  // Spares writing the same again.
};

}  // namespace gz
