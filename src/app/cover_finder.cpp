#include "app/cover_finder.h"

#include "core/log.h"
#include "core/web.h"

#include <condition_variable>
#include <deque>
#include <format>
#include <mutex>
#include <thread>
#include <utility>

namespace gz {
namespace {

constexpr int kThreads = 4;
constexpr size_t kMostText = 4 << 20;
constexpr size_t kMostPicture = 24 << 20;

enum class Kind { Games, Covers, Picture };

struct Question {
    int id = 0;
    Kind kind = Kind::Games;
    std::string url;
    std::string key;
};

CoverAnswer answerTo(const Question& question, const std::string& site, const Web& web) {
    CoverAnswer result{.question = question.id};
    const bool isPicture = question.kind == Kind::Picture;
    if (isPicture && !isCoverUrl(question.url, site)) {
        result.problem = CoverProblem::NoAnswer;
        return result;
    }
    WebAnswer answer =
        web.get(question.url, question.key, isPicture ? kMostPicture : kMostText);
    if (answer.error != 0) {
        result.problem =
            answer.error == ERROR_FILE_TOO_LARGE ? CoverProblem::NoAnswer : CoverProblem::Unreachable;
    } else if (answer.status == 401) {
        result.problem = CoverProblem::BadKey;
    } else if (answer.status == 404 && !isPicture) {
    } else if (answer.status != 200) {
        result.problem = CoverProblem::NoAnswer;
    } else if (isPicture) {
        result.bytes = std::move(answer.bytes);
    } else if (question.kind == Kind::Games) {
        auto games = coverGamesFrom(answer.bytes);
        result.problem = games ? CoverProblem::None : CoverProblem::NoAnswer;
        result.games = std::move(games).value_or(std::vector<CoverGame>());
    } else {
        auto list = coversFrom(answer.bytes, site);
        result.problem = list ? CoverProblem::None : CoverProblem::NoAnswer;
        result.list = std::move(list).value_or(CoverList());
    }
    if (result.problem != CoverProblem::None) {
        // Varken nyckeln eller vad man sökte på. Det har ingen jävel med att göra.
        log::warning("covers", [&] {
            return std::format(L"no {} from the site: HTTP {}, {}",
                               isPicture                         ? L"picture"
                               : question.kind == Kind::Games ? L"games"
                                                                 : L"covers",
                               answer.status, log::errorText(answer.error));
        });
    }
    return result;
}

}  // namespace

struct CoverFinder::State {
    std::string site;
    std::function<void()> notify;
    Web web;
    std::mutex mutex;
    std::condition_variable changed;
    std::deque<Question> questions;
    std::vector<CoverAnswer> answers;
    std::string key;
    int last = 0;
    int forgotten = 0;
    bool stop = false;

    int ask(Kind kind, std::string url) {
        const std::scoped_lock lock(mutex);
        questions.push_back({++last, kind, std::move(url), kind == Kind::Picture ? std::string() : key});
        changed.notify_one();
        return last;
    }
};

CoverFinder::CoverFinder(std::string site, std::function<void()> notify)
    : state_(std::make_shared<State>()) {
    state_->site = std::move(site);
    state_->notify = std::move(notify);
    for (int i = 0; i < kThreads; ++i) {
        std::thread([state = state_] {
            std::unique_lock lock(state->mutex);
            while (true) {
                state->changed.wait(lock, [&] { return state->stop || !state->questions.empty(); });
                if (state->stop) {
                    return;
                }
                const Question question = std::move(state->questions.front());
                state->questions.pop_front();
                lock.unlock();
                CoverAnswer answer = answerTo(question, state->site, state->web);
                lock.lock();
                if (!state->stop && question.id > state->forgotten) {
                    state->answers.push_back(std::move(answer));
                    state->notify();  // Under låset, annars anropas den när det här är borta, och då smäller skiten.
                }
            }
        }).detach();
    }
}

CoverFinder::~CoverFinder() {
    const std::scoped_lock lock(state_->mutex);
    state_->stop = true;
    state_->changed.notify_all();
}

void CoverFinder::setKey(std::string key) {
    const std::scoped_lock lock(state_->mutex);
    state_->key = std::move(key);
}

int CoverFinder::findGames(const std::wstring& name) {
    return state_->ask(Kind::Games, state_->site + coverGamesPath(name));
}

int CoverFinder::findCovers(int64_t game, int page) {
    return state_->ask(Kind::Covers, state_->site + coversPath(game, page));
}

int CoverFinder::getPicture(const std::string& url) { return state_->ask(Kind::Picture, url); }

void CoverFinder::forget() {
    const std::scoped_lock lock(state_->mutex);
    state_->forgotten = state_->last;
    state_->questions.clear();
    state_->answers.clear();
}

std::vector<CoverAnswer> CoverFinder::take() {
    const std::scoped_lock lock(state_->mutex);
    return std::exchange(state_->answers, {});
}

}  // namespace gz
