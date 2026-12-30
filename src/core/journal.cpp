#include "core/journal.h"

#include "core/data_file.h"
#include "core/json_shape.h"
#include "core/log.h"

#include <format>
#include <system_error>
#include <utility>

namespace gz {
namespace {

constexpr uint64_t kVersion = 1;

json toJson(const RECT& r) {
    return json::array({r.left, r.top, r.right, r.bottom});
}

json toJson(const JournalWindow& window) {
    const WINDOWPLACEMENT& placement = window.original.placement;
    return {{"exePath", toUtf8(window.exePath)},
            {"pid", window.process.pid},
            {"startTime", window.process.startTime},
            {"hwnd", window.hwnd},
            {"style", window.original.style},
            {"exStyle", window.original.exStyle},
            {"bounds", toJson(window.original.bounds)},
            {"flags", placement.flags},
            {"show", placement.showCmd},
            {"minimized", json::array({placement.ptMinPosition.x, placement.ptMinPosition.y})},
            {"maximized", json::array({placement.ptMaxPosition.x, placement.ptMaxPosition.y})},
            {"normal", toJson(placement.rcNormalPosition)}};
}

template <typename T>
T signedFrom(const json& value) {
    if (!value.is_number_integer()) {
        throw WrongShape{};
    }
    // What does not fit into int64_t is an unsigned number to nlohmann.
    if (value.is_number_unsigned() &&
        value.get_ref<const json::number_unsigned_t&>() >
            static_cast<uint64_t>(std::numeric_limits<T>::max())) {
        throw WrongShape{};
    }
    const int64_t number = value.get<int64_t>();
    if (number < std::numeric_limits<T>::min() || number > std::numeric_limits<T>::max()) {
        throw WrongShape{};
    }
    return static_cast<T>(number);
}

LONG longAt(const json& object, const char* key, size_t index) {
    return signedFrom<LONG>(object.at(key).at(index));
}

RECT rectAt(const json& object, const char* key) {
    return {longAt(object, key, 0), longAt(object, key, 1), longAt(object, key, 2),
            longAt(object, key, 3)};
}

JournalWindow windowFromJson(const json& object) {
    JournalWindow window;
    window.exePath = toWide(stringAt(object, "exePath"));
    window.process.pid = unsignedAt<DWORD>(object, "pid");
    window.process.startTime = unsignedAt<uint64_t>(object, "startTime");
    window.hwnd = unsignedAt<uint64_t>(object, "hwnd");
    window.original.style = signedFrom<LONG_PTR>(object.at("style"));
    window.original.exStyle = signedFrom<LONG_PTR>(object.at("exStyle"));
    window.original.bounds = rectAt(object, "bounds");
    WINDOWPLACEMENT& placement = window.original.placement;
    placement.length = sizeof(placement);
    placement.flags = unsignedAt<UINT>(object, "flags");
    placement.showCmd = unsignedAt<UINT>(object, "show");
    placement.ptMinPosition = {longAt(object, "minimized", 0), longAt(object, "minimized", 1)};
    placement.ptMaxPosition = {longAt(object, "maximized", 0), longAt(object, "maximized", 1)};
    placement.rcNormalPosition = rectAt(object, "normal");
    return window;
}

std::string textOf(const JournalData& data) {
    json sound = json::array();
    for (const JournalSound& game : data.sound) {
        json muted = json::array();
        for (const std::wstring& output : game.muted) {
            muted.push_back(toUtf8(output));
        }
        sound.push_back({{"exePath", toUtf8(game.exePath)},
                         {"output", toUtf8(game.output)},
                         {"muted", std::move(muted)}});
    }
    json windows = json::array();
    for (const JournalWindow& window : data.windows) {
        windows.push_back(toJson(window));
    }
    return toText({{"version", kVersion},
                   {"controller", data.controller},
                   {"mouse", data.mouse},
                   {"sound", std::move(sound)},
                   {"windows", std::move(windows)}});
}

}  // namespace

JournalData Journal::load() {
    std::string bytes;
    if (readDataFile(path_, bytes) != FileStatus::Ok) {
        return {};
    }
    try {
        const json document = json::parse(bytes);
        if (unsignedAt<uint64_t>(document, "version") != kVersion) {
            throw WrongShape{};
        }
        JournalData data;
        data.controller = boolAt(document, "controller");
        data.mouse = boolAt(document, "mouse");
        for (const json& window : document.at("windows").get_ref<const json::array_t&>()) {
            data.windows.push_back(windowFromJson(window));
        }
        if (document.contains("sound")) {
            for (const json& game : document.at("sound").get_ref<const json::array_t&>()) {
                JournalSound& read = data.sound.emplace_back(
                    toWide(stringAt(game, "exePath")), toWide(stringAt(game, "output")));
                const json& muted = game.at("muted");
                if (muted.is_boolean()) {
                    // From before it was kept for each output. The likely one, if it is known.
                    if (muted.get<bool>() && !read.output.empty()) {
                        read.muted.push_back(read.output);
                    }
                    continue;
                }
                for (const json& output : muted.get_ref<const json::array_t&>()) {
                    read.muted.push_back(toWide(output.get_ref<const std::string&>()));
                }
            }
        }
        saved_ = std::move(bytes);
        return data;
    } catch (const json::exception&) {
    } catch (const WrongShape&) {
    }
    log::warning("undo", [&] { return std::format(L"\"{}\" is damaged", path_.native()); });
    setAside(path_);
    return {};
}

bool Journal::save(const JournalData& data) {
    if (data.empty()) {
        std::error_code error;
        std::filesystem::remove(path_, error);
        if (error) {
            return false;
        }
        saved_.reset();
        return true;
    }
    std::string bytes = textOf(data);
    if (bytes == saved_) {
        return true;
    }
    if (!writeDataFile(path_, bytes)) {
        return false;
    }
    saved_ = std::move(bytes);
    return true;
}

}  // namespace gz
