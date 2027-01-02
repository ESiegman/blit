// Work that is no task's, handed to the Recent Runs feed (finishedruns.hpp).
#include "finishedruns.hpp"

#include <ctime>
#include <utility>

namespace blit {

RunHandle FinishedRuns::begin(const std::string& dir, FeedRun run) {
    auto r = std::make_shared<RunUnderWay>();
    r->run = std::move(run), r->dir = dir;
    if (r->run.dir.empty()) r->run.dir = dir;
    r->run.started = static_cast<i64>(std::time(nullptr));
    r->began_ns = now_ns();
    ++under_way_;
    if (on_begin) on_begin(r);
    return r;
}

void FinishedRuns::end(const RunHandle& r) {
    if (!r || !r->began_ns) return;  // (ended already)
    --under_way_;
    r->run.seconds = static_cast<double>(now_ns() - std::exchange(r->began_ns, 0)) / 1e9;
    r->run.ended = static_cast<i64>(std::time(nullptr));
    if (on_end) on_end(r);
}

void FinishedRuns::over(const RunHandle& r) {
    if (on_end) on_end(r);
}

const RunMaker* FinishedRuns::maker(const std::string& id) const {
    const auto it = makers_.find(id);
    return it == makers_.end() ? nullptr : &it->second;
}

FinishedRuns& finished_runs() {
    static FinishedRuns runs;
    return runs;
}

}  // namespace blit
