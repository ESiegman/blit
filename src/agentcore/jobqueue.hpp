#pragma once
// One pool of threads for the editor's background work, in place of a
// thread (or two) of each feature's own: the finder's searches and its
// reading of a folder (finder.hpp), the preview beside them (appfind.cpp),
// the language servers' watching of files (applsp.cpp), git's reads and
// actions and the colours of its diffs (git.cpp, appgit.cpp), and an HDL
// design's index (apphdl.cpp).
//
// Work is posted to a lane (JobLane): one feature's line of jobs, run one
// at a time and in the order posted, so that a lane's jobs need not lock
// against each other. A post supersedes what the lane holds (the default):
// the jobs still queued there are dropped, and the one running is told,
// through its CancelToken, that its answer is no longer wanted. Each such
// post gives the lane a new generation, and a token knows the one its job
// was posted in, so what a job hands the main thread can be checked there
// as it is applied (CancelToken::current, if_current) and dropped if the
// lane has been posted to, or cancelled, since.
//
// Jobs are taken by priority (qos.hpp), then in the order posted, and one
// thread of the pool is kept for interactive work: however many slow jobs
// are under way, one a person is waiting for is never queued behind them.
// Background jobs run at a lower priority than the thread that draws: on
// threads of their own where one cannot be raised again (Linux, qos.hpp).
// A job may wait on a program, a file or a connection, but never on
// another job of the pool (a lane's close() from inside one of its own
// jobs does not wait): that is how a fixed pool deadlocks.
#include <atomic>
#include <functional>
#include <memory>
#include <stop_token>
#include <string>

#include "common.hpp"
#include "portable.hpp"
#include "qos.hpp"

namespace blit {

class JobQueue;
namespace detail {
struct LaneState;
}

// What a job is given: whether its answer is still wanted.
class CancelToken {
public:
    CancelToken() = default;  // (one that is never cancelled: for a job's work called directly, as tests do)
    // The lane has been posted to (superseding), or cancelled, or closed,
    // since the job was posted; or the queue is closing.
    bool cancelled() const;
    bool current() const { return !cancelled(); }
    u64 generation() const { return mine_; }
    // For code that checks an epoch of its own (Finder::walk, rank_names):
    // the lane's generation, which differs from generation() once the job
    // is overtaken. Null for a token of no lane.
    const std::atomic<u64>* epoch() const;
    // Asked to stop with the job: for what waits on a std::stop_token
    // (a condition_variable_any, engine_capture, FileSnapshots::seed).
    std::stop_token stop() const { return stop_; }

private:
    friend class JobQueue;
    std::shared_ptr<detail::LaneState> lane_;
    u64 mine_ = 0;
    std::stop_token stop_;
};

// What a job hands the main thread, made to run there only if the job has
// not been overtaken by then.
template <class F>
auto if_current(CancelToken t, F f) {
    return [t = std::move(t), f = std::move(f)]() mutable {
        if (t.current()) f();
    };
}

struct JobOptions {
    Priority priority = Priority::kNormal;
    // True: what the lane holds is dropped, and what runs told to stop.
    // False: queued after it, in the same generation (nothing is told).
    bool supersede = true;
    u64 delay_ms = 0;  // run no sooner than this; jobs posted after it may run before it
};

class JobQueue {
public:
    using Work = MoveOnlyFunction<void(const CancelToken&)>;

    // `workers` 0: as many as the machine has cores, from 4 to 8.
    explicit JobQueue(unsigned workers = 0);
    ~JobQueue();  // shutdown()
    JobQueue(const JobQueue&) = delete;
    JobQueue& operator=(const JobQueue&) = delete;

    // What is queued dropped, what runs told to stop and waited for; posts
    // made later are dropped.
    void shutdown();
    unsigned workers() const { return workers_; }
    bool idle() const;      // nothing queued or running (tests)
    u64 jobs_run() const;   // how many have run (tests)

private:
    friend class JobLane;
    friend class CancelToken;
    struct Impl;
    std::shared_ptr<detail::LaneState> make_lane(std::string name);
    u64 post(const std::shared_ptr<detail::LaneState>& lane, Work w, const JobOptions& o);
    void cancel(const std::shared_ptr<detail::LaneState>& lane, bool close);
    void wait(const std::shared_ptr<detail::LaneState>& lane) const;
    bool busy(const std::shared_ptr<detail::LaneState>& lane) const;
    void work(bool background);  // a worker thread's

    unsigned workers_ = 0;
    std::unique_ptr<Impl> impl_;
};

// The process's queue, which every lane made without one is on. Made at the
// first use, and never ended (its threads go with the process): each
// feature closes its own lanes as it goes.
JobQueue& job_queue();

// A feature's line of jobs on a JobQueue. Closed as it goes: its queued
// jobs dropped, the one running told to stop, and waited for (unless that
// is the thread it goes on), so a lane that is the last member of what its
// jobs use is safe to have them capture `this`.
class JobLane {
public:
    JobLane() = default;  // none: posts are dropped
    explicit JobLane(std::string name);
    JobLane(JobQueue& q, std::string name);
    JobLane(JobLane&& o) noexcept;
    JobLane& operator=(JobLane&& o) noexcept;
    ~JobLane() { close(); }

    // The generation the job was posted in (0: dropped, the lane being
    // closed, or the queue).
    u64 post(JobQueue::Work w, JobOptions o = {});
    // Queued jobs dropped, the running one told to stop; the lane is used
    // again by the next post.
    void cancel();
    // Until nothing is queued or running (not from one of its own jobs:
    // then at once).
    void wait() const;
    // cancel() and wait(), and no post taken after it. (Until it is closed,
    // a lane must not outlive its queue.)
    void close();
    bool busy() const;  // something queued or running
    // No post (superseding) or cancel since the one that gave `generation`.
    bool current(u64 generation) const;
    explicit operator bool() const { return q_ != nullptr; }

private:
    JobQueue* q_ = nullptr;
    std::shared_ptr<detail::LaneState> s_;
};

}  // namespace blit
