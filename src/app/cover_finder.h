#pragma once

#include "core/covers.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace gz {

enum class CoverProblem {
    None,
    BadKey,
    Unreachable,
    NoAnswer,
};

struct CoverAnswer {
    int question = 0;  // As the function that asked it has returned.
    CoverProblem problem = CoverProblem::None;
    // Of these the one that was asked for. Empty if the site has none.
    std::vector<CoverGame> games{};
    CoverList list{};
    std::string bytes{};
};

// Asks steamgriddb.com on threads of its own. Nothing goes online before the first question.
class CoverFinder {
public:
    // `site` is its address, without a slash at the end. `notify` tells that take() has something. It is
    // called on one of those threads.
    CoverFinder(std::string site, std::function<void()> notify);
    ~CoverFinder();
    CoverFinder(const CoverFinder&) = delete;
    CoverFinder& operator=(const CoverFinder&) = delete;

    void setKey(std::string key);
    int findGames(const std::wstring& name);
    int findCovers(int64_t game, int page);
    int getPicture(const std::string& url);  // Without the key.
    // No answer comes any more to what was asked so far.
    void forget();
    std::vector<CoverAnswer> take();

private:
    struct State;
    std::shared_ptr<State> state_;  // Shared with the threads, which may outlive this object.
};

}  // namespace gz
