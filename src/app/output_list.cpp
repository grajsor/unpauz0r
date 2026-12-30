#include "app/output_list.h"

#include <windows.h>

#include <objbase.h>

#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace gz {

struct OutputList::State {
    std::function<void()> notify;
    std::unique_ptr<Sound> sound;
    std::chrono::milliseconds look{};
    std::chrono::milliseconds settle{};

    std::mutex mutex;
    std::condition_variable changed;
    std::optional<std::vector<SoundOutput>> outputs;
    bool stopping = false;
    bool ended = false;
};

OutputList::OutputList(std::function<void()> notify, std::unique_ptr<Sound> sound,
                       std::chrono::milliseconds look, std::chrono::milliseconds settle)
    : state_(std::make_shared<State>()) {
    state_->notify = std::move(notify);
    state_->sound = std::move(sound);
    state_->look = look;
    state_->settle = settle;
    std::thread(&OutputList::run, state_).detach();
}

OutputList::~OutputList() {
    std::unique_lock lock(state_->mutex);
    state_->stopping = true;
    state_->changed.notify_all();
    // Ljudtjänsten i Windows kan hänga sig, och den jäveln väntar vi inte på för evigt.
    state_->changed.wait_for(lock, std::chrono::seconds(2), [&] { return state_->ended; });
}

std::optional<std::vector<SoundOutput>> OutputList::outputs() const {
    const std::scoped_lock lock(state_->mutex);
    return state_->outputs;
}

void OutputList::run(const std::shared_ptr<State>& state) {
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    using Clock = std::chrono::steady_clock;
    Clock::time_point settled{};
    std::unique_lock lock(state->mutex);
    while (!state->stopping) {
        lock.unlock();
        std::optional<std::vector<SoundOutput>> now;
        const bool changed = state->sound->outputsChanged();
        if (changed) {
            settled = Clock::now() + state->settle;
        }
        if (changed || Clock::now() < settled) {
            now = state->sound->outputs();
        }
        lock.lock();
        if (now && now != state->outputs && !state->stopping) {
            state->outputs = std::move(now);
            state->notify();  // Under the lock, so that it is not called once the owner is gone.
        }
        state->changed.wait_for(lock, state->look, [&] { return state->stopping; });
    }
    lock.unlock();
    state->sound->stopWatching();
    state->sound.reset();
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
    lock.lock();
    state->ended = true;
    state->changed.notify_all();
}

}  // namespace gz
