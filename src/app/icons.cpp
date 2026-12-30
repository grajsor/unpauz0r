#include "app/icons.h"

#include "core/discovery.h"
#include "ui/picture.h"

#include <condition_variable>
#include <map>
#include <mutex>
#include <queue>
#include <thread>
#include <utility>

namespace gz {

struct Icons::State {
    ~State() {
        for (const auto& [key, icon] : icons) {
            if (icon.handle != nullptr) {
                DestroyIcon(icon.handle);
            }
        }
    }

    struct Key {
        std::wstring exe;
        int size = 0;
        std::wstring picture;
        bool operator<(const Key& other) const {
            if (size != other.size) {
                return size < other.size;
            }
            const int same = picture.compare(other.picture);
            return same != 0 ? same < 0 : PathLess{}(exe, other.exe);
        }
    };

    std::mutex mutex;
    std::condition_variable changed;
    struct Icon {
        HICON handle = nullptr;
        bool isRead = false;
    };
    std::map<Key, Icon> icons;
    std::queue<Key> wanted;
    bool stop = false;
    std::function<void()> notify;
};

Icons::Icons(std::function<void()> notify) : state_(std::make_shared<State>()) {
    state_->notify = std::move(notify);
    std::thread([state = state_] {
        std::unique_lock lock(state->mutex);
        while (true) {
            state->changed.wait(lock, [&] { return state->stop || !state->wanted.empty(); });
            if (state->stop) {
                return;
            }
            const State::Key key = std::move(state->wanted.front());
            state->wanted.pop();
            lock.unlock();
            const std::wstring picture = key.picture.substr(0, key.picture.find(L'?'));
            HICON icon = picture.empty() ? nullptr : iconFromPicture(picture, key.size);
            if (icon == nullptr) {
                icon = iconFromProgram(key.exe, key.size);
            }
            lock.lock();
            state->icons[key] = {icon, true};
            if (!state->stop) {
                state->notify();  // Under låset, annars anropas den när allt är borta, och då går det åt helvete.
            }
        }
    }).detach();
}

Icons::~Icons() {
    const std::scoped_lock lock(state_->mutex);
    state_->stop = true;
    state_->changed.notify_all();
}

HICON Icons::find(const std::wstring& exe, int size, const std::wstring& picture) {
    const std::scoped_lock lock(state_->mutex);
    const auto [entry, isNew] = state_->icons.try_emplace({exe, size, picture});
    if (isNew) {
        state_->wanted.push(entry->first);
        state_->changed.notify_all();
    }
    const State::Icon& icon = entry->second;
    return icon.handle == nullptr && icon.isRead ? LoadIconW(nullptr, IDI_APPLICATION) : icon.handle;
}

HICON Icons::get(const std::wstring& exe, int size, const std::wstring& picture) {
    const HICON icon = find(exe, size, picture);
    return icon != nullptr ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

}  // namespace gz
