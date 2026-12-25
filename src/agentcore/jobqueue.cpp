#include "jobqueue.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace blit {

namespace detail {

struct QueuedJob {
    u64 gen = 0;
    u64 seq = 0;     // the order posted, across lanes
    u64 due_ns = 0;  // (now_ns) not before
    Priority prio = Priority::kNormal;
    JobQueue::Work work;
};

struct LaneState {
    std::string name;
    std::atomic<u64> gen{0};  // the latest generation (read by tokens without the lock)
    // (Under the queue's lock.)
    std::deque<QueuedJob> jobs;
    bool listed = false;   // in Impl::lanes (it has jobs queued)
    bool running = false;  // one of its jobs is
    bool closed = false;   // posts are dropped
    std::stop_source stop;  // the running job's
};

}  // namespace detail

using detail::LaneState;
using detail::QueuedJob;

namespace {
// The lane whose job this thread is running (while it runs, and while its
// closure goes): what wait() and close() must not wait for.
thread_local const LaneState* tl_lane = nullptr;
}  // namespace

struct JobQueue::Impl {
    mutable std::mutex mu;
    std::condition_variable cv;               // workers wait on it for work
    std::condition_variable cv_background;    // and the background's own, where it has them (kLoweredForGood)
    mutable std::condition_variable done_cv;  // and wait() for lanes to settle
    std::vector<std::shared_ptr<LaneState>> lanes;    // those with jobs queued
    std::vector<std::shared_ptr<LaneState>> running;  // those with a job running
    std::vector<std::thread> threads;
    u64 next_gen = 0, next_seq = 0, run = 0;
    unsigned slow = 0;  // jobs running that are not interactive
    bool closing = false;

    // One waiting worker told (of each kind: each takes only its own jobs).
    void tell_one() {
        cv.notify_one();
        if (kLoweredForGood) cv_background.notify_one();
    }
};

bool CancelToken::cancelled() const {
    if (!lane_) return false;
    return lane_->gen.load(std::memory_order_acquire) != mine_ || stop_.stop_requested();
}

const std::atomic<u64>* CancelToken::epoch() const { return lane_ ? &lane_->gen : nullptr; }

JobQueue::JobQueue(unsigned workers) : impl_(std::make_unique<Impl>()) {
    if (!workers) workers = std::clamp(std::thread::hardware_concurrency(), 4u, 8u);
    workers_ = workers;
    // (As many again for background jobs where a thread's priority does not
    // come back up; how many jobs run at once is the same, see work().)
    const unsigned background = kLoweredForGood ? std::max(workers - 1, 1u) : 0;
    impl_->threads.reserve(workers + background);
    for (unsigned i = 0; i < workers; ++i) impl_->threads.emplace_back([this] { work(false); });
    for (unsigned i = 0; i < background; ++i) impl_->threads.emplace_back([this] { work(true); });
}

JobQueue::~JobQueue() { shutdown(); }

void JobQueue::shutdown() {
    std::vector<QueuedJob> dropped;
    std::vector<std::stop_source> stops;
    std::vector<std::thread> threads;
    {
        std::lock_guard lock(impl_->mu);
        impl_->closing = true;
        for (const std::shared_ptr<LaneState>& l : impl_->lanes) {
            for (QueuedJob& j : l->jobs) dropped.push_back(std::move(j));
            l->jobs.clear();
            l->listed = false;
            l->gen.store(++impl_->next_gen, std::memory_order_release);
        }
        impl_->lanes.clear();
        for (const std::shared_ptr<LaneState>& l : impl_->running) {
            l->gen.store(++impl_->next_gen, std::memory_order_release);
            stops.push_back(l->stop);
        }
        threads.swap(impl_->threads);
    }
    for (std::stop_source& s : stops) s.request_stop();
    impl_->cv.notify_all();
    impl_->cv_background.notify_all();
    impl_->done_cv.notify_all();
    dropped.clear();  // (their closures go outside the lock)
    for (std::thread& t : threads) {
        if (t.get_id() == std::this_thread::get_id()) t.detach();  // (shut down from one of its own jobs: that one ends by itself)
        else t.join();
    }
}

bool JobQueue::idle() const {
    std::lock_guard lock(impl_->mu);
    return impl_->lanes.empty() && impl_->running.empty();
}

u64 JobQueue::jobs_run() const {
    std::lock_guard lock(impl_->mu);
    return impl_->run;
}

std::shared_ptr<LaneState> JobQueue::make_lane(std::string name) {
    auto s = std::make_shared<LaneState>();
    s->name = std::move(name);
    std::lock_guard lock(impl_->mu);
    s->gen.store(++impl_->next_gen, std::memory_order_relaxed);
    return s;
}

u64 JobQueue::post(const std::shared_ptr<LaneState>& lane, Work w, const JobOptions& o) {
    std::vector<QueuedJob> dropped;  // (their closures go outside the lock)
    std::stop_source stop;
    bool tell = false;
    u64 g = 0;
    {
        std::lock_guard lock(impl_->mu);
        if (impl_->closing || lane->closed) {
            dropped.push_back(QueuedJob{.work = std::move(w)});
        } else {
            if (o.supersede) {
                g = ++impl_->next_gen;
                lane->gen.store(g, std::memory_order_release);
                for (QueuedJob& j : lane->jobs) dropped.push_back(std::move(j));
                lane->jobs.clear();
                if (lane->running) stop = lane->stop, tell = true;
            } else {
                g = lane->gen.load(std::memory_order_relaxed);
            }
            lane->jobs.push_back(QueuedJob{g, ++impl_->next_seq, o.delay_ms ? now_ns() + o.delay_ms * 1'000'000 : 0, o.priority, std::move(w)});
            if (!lane->listed) {
                lane->listed = true;
                impl_->lanes.push_back(lane);
            }
        }
    }
    if (tell) stop.request_stop();
    impl_->tell_one();
    return g;  // (0 if dropped: a lane's generations start above it)
}

void JobQueue::cancel(const std::shared_ptr<LaneState>& lane, bool close) {
    std::vector<QueuedJob> dropped;
    std::stop_source stop;
    bool tell = false;
    {
        std::lock_guard lock(impl_->mu);
        lane->gen.store(++impl_->next_gen, std::memory_order_release);
        for (QueuedJob& j : lane->jobs) dropped.push_back(std::move(j));
        lane->jobs.clear();
        if (lane->listed) {  // (nothing left to take: off the list now, not at a worker's next look)
            lane->listed = false;
            std::erase(impl_->lanes, lane);
        }
        if (close) lane->closed = true;
        if (lane->running) stop = lane->stop, tell = true;
    }
    if (tell) stop.request_stop();
    impl_->done_cv.notify_all();
}

void JobQueue::wait(const std::shared_ptr<LaneState>& lane) const {
    if (tl_lane == lane.get()) return;  // (its own job: it would wait for itself)
    std::unique_lock lock(impl_->mu);
    impl_->done_cv.wait(lock, [&] { return !lane->running && lane->jobs.empty(); });
}

bool JobQueue::busy(const std::shared_ptr<LaneState>& lane) const {
    std::lock_guard lock(impl_->mu);
    return lane->running || !lane->jobs.empty();
}

void JobQueue::work(bool background) {
    Impl& m = *impl_;
    std::condition_variable& cv = background ? m.cv_background : m.cv;
    std::optional<Priority> told;  // (what the scheduler was last told of this thread)
    std::unique_lock lock(m.mu);
    for (;;) {
        if (m.closing) return;
        // The job to run: the best by priority, then the oldest, of the
        // first job due in each lane not already running one. One thread
        // is kept for interactive jobs.
        const u64 now = now_ns();
        const bool slow_ok = workers_ <= 1 ? !kLoweredForGood || m.running.empty() : m.slow < workers_ - 1;
        unsigned ahead = 0;  // (a background thread's: jobs the others are about to take, which have a place first)
        LaneState* best = nullptr;
        std::shared_ptr<LaneState> best_ref;
        size_t best_at = 0;
        u64 soonest = 0;  // (the earliest due of a job not yet due)
        for (size_t i = 0; i < m.lanes.size();) {
            LaneState& s = *m.lanes[i];
            if (s.jobs.empty()) {  // (all it had were dropped, or taken)
                s.listed = false;
                m.lanes[i] = std::move(m.lanes.back());
                m.lanes.pop_back();
                continue;
            }
            if (!s.running) {
                for (size_t k = 0; k < s.jobs.size(); ++k) {
                    const QueuedJob& j = s.jobs[k];
                    const bool mine = !kLoweredForGood || (j.prio == Priority::kBackground) == background;
                    if (j.due_ns > now) {
                        if (mine && (!soonest || j.due_ns < soonest)) soonest = j.due_ns;
                        continue;
                    }
                    if (background && !mine && (workers_ <= 1 || j.prio == Priority::kNormal)) ++ahead;
                    if (!mine || (j.prio != Priority::kInteractive && !slow_ok)) break;
                    if (!best || j.prio < best->jobs[best_at].prio || (j.prio == best->jobs[best_at].prio && j.seq < best->jobs[best_at].seq)) {
                        best = &s;
                        best_ref = m.lanes[i];
                        best_at = k;
                    }
                    break;  // (a lane's jobs run in order: only its first due is a candidate)
                }
            }
            ++i;
        }
        if (ahead && (workers_ <= 1 || m.slow + ahead >= workers_ - 1)) best = nullptr;
        if (!best) {
            if (soonest) cv.wait_for(lock, std::chrono::nanoseconds(soonest - now));
            else cv.wait(lock);
            continue;
        }
        QueuedJob job = std::move(best->jobs[best_at]);
        best->jobs.erase(best->jobs.begin() + static_cast<std::ptrdiff_t>(best_at));
        best->running = true;
        best->stop = std::stop_source();
        m.running.push_back(best_ref);
        const bool slow = job.prio != Priority::kInteractive;
        if (slow) ++m.slow;
        CancelToken token;
        token.lane_ = best_ref;
        token.mine_ = job.gen;
        token.stop_ = best->stop.get_token();
        lock.unlock();
        if (told != job.prio) {
            thread_priority(job.prio);
            told = job.prio;
        }
        tl_lane = best;
        job.work(token);
        job.work = nullptr;  // (what it held goes now, while this is still its lane's thread)
        token = CancelToken();
        tl_lane = nullptr;
        lock.lock();
        best->running = false;
        if (slow) --m.slow;
        ++m.run;
        std::erase(m.running, best_ref);
        best_ref.reset();
        m.done_cv.notify_all();
        if (!m.lanes.empty()) m.tell_one();  // (another worker may take what this one's ending let run)
    }
}

JobQueue& job_queue() {
    static JobQueue* const q = new JobQueue();  // (never deleted: see the header)
    return *q;
}

// ---------------------------------------------------------------- lanes

JobLane::JobLane(std::string name) : JobLane(job_queue(), std::move(name)) {}

JobLane::JobLane(JobQueue& q, std::string name) : q_(&q), s_(q.make_lane(std::move(name))) {}

JobLane::JobLane(JobLane&& o) noexcept : q_(o.q_), s_(std::move(o.s_)) { o.q_ = nullptr; }

JobLane& JobLane::operator=(JobLane&& o) noexcept {
    if (this != &o) {
        close();
        q_ = o.q_;
        s_ = std::move(o.s_);
        o.q_ = nullptr;
    }
    return *this;
}

u64 JobLane::post(JobQueue::Work w, JobOptions o) { return q_ ? q_->post(s_, std::move(w), o) : 0; }

void JobLane::cancel() {
    if (q_) q_->cancel(s_, false);
}

void JobLane::wait() const {
    if (q_) q_->wait(s_);
}

void JobLane::close() {
    if (!q_) return;
    q_->cancel(s_, true);
    q_->wait(s_);
    q_ = nullptr;  // (done with the queue: it may go before the lane does)
}

bool JobLane::busy() const { return q_ && q_->busy(s_); }

bool JobLane::current(u64 generation) const { return s_ && s_->gen.load(std::memory_order_acquire) == generation; }

}  // namespace blit
