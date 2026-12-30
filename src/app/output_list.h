#pragma once

#include "core/sound.h"

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace gz {

// The outputs of Windows, looked for on a thread of its own, as that takes a while. At once, and when
// something has changed. A TV can take a moment to tell what it is, so it looks some more after that.
class OutputList {
public:
    // `notify` tells that outputs() has something new. It is called on that thread, must not ask for them there, and must return
    // quickly.
    explicit OutputList(std::function<void()> notify,
                        std::unique_ptr<Sound> sound = std::make_unique<Sound>(),
                        std::chrono::milliseconds look = std::chrono::seconds(2),
                        std::chrono::milliseconds settle = std::chrono::seconds(10));
    // Never notifies once this has begun. A look that is stuck is left behind.
    ~OutputList();
    OutputList(const OutputList&) = delete;
    OutputList& operator=(const OutputList&) = delete;

    // Empty before the first look is done.
    std::optional<std::vector<SoundOutput>> outputs() const;

private:
    struct State;
    static void run(const std::shared_ptr<State>& state);

    std::shared_ptr<State> state_;  // Shared with the thread, which may outlive this object.
};

}  // namespace gz
