// The job queue (jobqueue.hpp): priorities and the thread kept for
// interactive work, lanes run one job at a time and in order, a post that
// supersedes (queued jobs dropped, the running one told), what a job hands
// the main thread dropped once it is overtaken, delays, cancel, close and
// shutdown; and the generations of buffer snapshots (buffer.hpp). Run under
// ThreadSanitizer too (BLIT_TSAN), as CI's sanitizer builds do.
#if defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "buffer.hpp"
#include "jobqueue.hpp"

using namespace blit;
using namespace std::chrono_literals;

static int failed = 0;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            ++failed;                                                     \
        }                                                                 \
    } while (0)

// A latch a test opens: jobs wait on it to hold a worker.
struct Gate {
    std::mutex mu;
    std::condition_variable cv;
    bool open = false;
    void wait() {
        std::unique_lock l(mu);
        cv.wait(l, [&] { return open; });
    }
    void release() {
        {
            std::lock_guard l(mu);
            open = true;
        }
        cv.notify_all();
    }
};

// What ran, in order, from any thread.
struct Log {
    std::mutex mu;
    std::vector<std::string> seen;
    void add(std::string s) {
        std::lock_guard l(mu);
        seen.push_back(std::move(s));
    }
    std::vector<std::string> get() {
        std::lock_guard l(mu);
        return seen;
    }
    std::string joined() {
        std::string out;
        for (const std::string& s : get()) out += (out.empty() ? "" : " ") + s;
        return out;
    }
};

static bool until(const std::function<bool()>& f, int ms = 5000) {
    for (int i = 0; i < ms; ++i) {
        if (f()) return true;
        std::this_thread::sleep_for(1ms);
    }
    return f();
}

// The worker held, then jobs of each priority on lanes of their own: the
// interactive run first, then the normal, then the background, each kind in
// the order posted.
static void priorities() {
    JobQueue q(1);
    JobLane hold(q, "hold"), a(q, "a"), b(q, "b"), c(q, "c"), d(q, "d"), e(q, "e");
    Gate gate;
    Log log;
    std::atomic<bool> held{false};
    hold.post([&](const CancelToken&) {
        held = true;
        gate.wait();
    });
    CHECK(until([&] { return held.load(); }));
    a.post([&](const CancelToken&) { log.add("bg1"); }, {.priority = Priority::kBackground});
    b.post([&](const CancelToken&) { log.add("normal1"); }, {.priority = Priority::kNormal});
    c.post([&](const CancelToken&) { log.add("ia1"); }, {.priority = Priority::kInteractive});
    d.post([&](const CancelToken&) { log.add("bg2"); }, {.priority = Priority::kBackground});
    e.post([&](const CancelToken&) { log.add("ia2"); }, {.priority = Priority::kInteractive});
    gate.release();
    CHECK(until([&] { return q.idle(); }));
    CHECK(log.joined() == "ia1 ia2 normal1 bg1 bg2");
    if (log.joined() != "ia1 ia2 normal1 bg1 bg2") std::printf("    ran: %s\n", log.joined().c_str());
}

#if defined(__linux__)
// Background jobs run at a lower priority than everything else, and the
// threads that ran them do nothing else after: the next jobs are not slowed.
static void background_lowered() {
    const auto nice = [] { return ::getpriority(PRIO_PROCESS, static_cast<id_t>(::syscall(SYS_gettid))); };
    const int here = nice();
    JobQueue q(2);
    JobLane bg(q, "bg"), normal(q, "normal"), ia(q, "ia");
    for (int round = 0; round < 3; ++round) {
        std::atomic<int> low{-99}, mid{-99}, high{-99};
        bg.post([&](const CancelToken&) { low = nice(); }, {.priority = Priority::kBackground});
        bg.wait();
        normal.post([&](const CancelToken&) { mid = nice(); }, {.priority = Priority::kNormal});
        ia.post([&](const CancelToken&) { high = nice(); }, {.priority = Priority::kInteractive});
        normal.wait();
        ia.wait();
        CHECK(low == std::max(here, 10));
        CHECK(mid == here && high == here);
    }
}
#endif

// Of two workers, one is kept for interactive work: with a background job
// holding one, a second background job waits, and an interactive one runs.
static void kept_for_interactive() {
    JobQueue q(2);
    JobLane slow1(q, "slow1"), slow2(q, "slow2"), quick(q, "quick");
    Gate gate;
    std::atomic<bool> s1{false}, s2{false}, ia{false};
    slow1.post([&](const CancelToken&) {
        s1 = true;
        gate.wait();
    }, {.priority = Priority::kBackground});
    CHECK(until([&] { return s1.load(); }));
    slow2.post([&](const CancelToken&) { s2 = true; }, {.priority = Priority::kBackground});
    quick.post([&](const CancelToken&) { ia = true; }, {.priority = Priority::kInteractive});
    CHECK(until([&] { return ia.load(); }));
    std::this_thread::sleep_for(20ms);
    CHECK(!s2.load());  // (not on the thread kept)
    gate.release();
    CHECK(until([&] { return s2.load(); }));
}

// A lane's jobs run one at a time, in the order posted (not superseding).
static void lanes_in_order() {
    JobQueue q(4);
    JobLane lane(q, "lane");
    std::atomic<int> inside{0}, most{0};
    Log log;
    for (int i = 0; i < 50; ++i)
        lane.post([&, i](const CancelToken& t) {
            const int now = ++inside;
            int m = most.load();
            while (now > m && !most.compare_exchange_weak(m, now)) {
            }
            CHECK(t.current());
            log.add(std::to_string(i));
            std::this_thread::yield();
            --inside;
        }, {.supersede = false});
    lane.wait();
    CHECK(most.load() == 1);
    std::string want;
    for (int i = 0; i < 50; ++i) want += (want.empty() ? "" : " ") + std::to_string(i);
    CHECK(log.joined() == want);
}

// A post supersedes: what is queued in the lane is dropped, and the job
// running is told, by its generation and its stop token.
static void supersede() {
    JobQueue q(2);
    JobLane lane(q, "find");
    Log log;
    std::atomic<bool> started{false};
    std::atomic<bool> saw_stop{false};
    Gate posted;  // (the first, overtaken, ends only once all three are posted)
    const u64 g1 = lane.post([&](const CancelToken& t) {
        started = true;
        while (!t.cancelled()) std::this_thread::sleep_for(1ms);
        posted.wait();
        saw_stop = t.stop().stop_requested();
        log.add("first, overtaken");
    });
    CHECK(g1 != 0);
    CHECK(until([&] { return started.load(); }));
    // (Three more while the first still runs: only the last is wanted.)
    const u64 g2 = lane.post([&](const CancelToken&) { log.add("second"); });
    const u64 g3 = lane.post([&](const CancelToken&) { log.add("third"); });
    const u64 g4 = lane.post([&](const CancelToken& t) { log.add(t.current() ? "fourth" : "fourth, overtaken"); });
    CHECK(g1 < g2 && g2 < g3 && g3 < g4);
    CHECK(!lane.current(g1) && !lane.current(g3) && lane.current(g4));
    posted.release();
    lane.wait();
    CHECK(saw_stop.load());
    CHECK(log.joined() == "first, overtaken fourth");
    if (log.joined() != "first, overtaken fourth") std::printf("    ran: %s\n", log.joined().c_str());
}

// Posts that do not supersede share their generation, and none is told to
// stop; a superseding post after them overtakes them all.
static void appended() {
    JobQueue q(1);
    JobLane hold(q, "hold"), lane(q, "lsp:files");
    Gate gate;
    std::atomic<bool> held{false};
    hold.post([&](const CancelToken&) {
        held = true;
        gate.wait();
    });
    CHECK(until([&] { return held.load(); }));
    Log log;
    const u64 a = lane.post([&](const CancelToken&) { log.add("a"); }, {.supersede = false});
    const u64 b = lane.post([&](const CancelToken&) { log.add("b"); }, {.supersede = false});
    CHECK(a == b && lane.current(a));
    gate.release();
    lane.wait();
    CHECK(log.joined() == "a b");
}

// What a job hands the main thread (if_current) runs there only if the lane
// has not been posted to (superseding) or cancelled since the job's post.
static void stale_results_dropped() {
    JobQueue q(2);
    JobLane lane(q, "lsp:file:///a.cpp");
    std::mutex mu;
    std::vector<std::function<void()>> main;  // (the main thread's queue, as MainQueue)
    Log applied;
    auto post_main = [&](std::function<void()> f) {
        std::lock_guard l(mu);
        main.push_back(std::move(f));
    };
    auto run_main = [&] {
        std::vector<std::function<void()>> now;
        {
            std::lock_guard l(mu);
            now.swap(main);
        }
        for (auto& f : now) f();
    };
    // (An answer handed over, then the lane posted to before the main
    // thread takes it: dropped. The newer one's is applied.)
    lane.post([&](const CancelToken& t) { post_main(if_current(t, [&] { applied.add("old"); })); });
    lane.wait();
    lane.post([&](const CancelToken& t) { post_main(if_current(t, [&] { applied.add("new"); })); });
    lane.wait();
    run_main();
    CHECK(applied.joined() == "new");
    // (Cancelled after the answer is handed over: dropped too.)
    lane.post([&](const CancelToken& t) { post_main(if_current(t, [&] { applied.add("cancelled"); })); });
    lane.wait();
    lane.cancel();
    run_main();
    CHECK(applied.joined() == "new");
    // (A job posted after the cancel: the lane is used again.)
    lane.post([&](const CancelToken& t) { post_main(if_current(t, [&] { applied.add("again"); })); });
    lane.wait();
    run_main();
    CHECK(applied.joined() == "new again");
    // (A token of no lane is never cancelled: a job's work called directly.)
    CancelToken none;
    CHECK(none.current() && none.epoch() == nullptr);
}

// The epoch a token gives (for code that checks one itself) moves on when
// the job is overtaken.
static void epochs() {
    JobQueue q(1);
    JobLane lane(q, "index");
    std::atomic<bool> started{false}, overtaken{false};
    lane.post([&](const CancelToken& t) {
        started = true;
        const std::atomic<u64>* e = t.epoch();
        CHECK(e && e->load() == t.generation());
        while (e->load() == t.generation()) std::this_thread::sleep_for(1ms);
        overtaken = true;
    });
    CHECK(until([&] { return started.load(); }));
    lane.post([](const CancelToken&) {});
    lane.wait();
    CHECK(overtaken.load());
}

// cancel(): what is queued dropped, what runs told; the lane settles.
static void cancel_lane() {
    JobQueue q(1);
    JobLane lane(q, "git:reads"), other(q, "other");
    std::atomic<bool> started{false}, told{false}, second{false}, other_ran{false};
    lane.post([&](const CancelToken& t) {
        started = true;
        while (!t.cancelled()) std::this_thread::sleep_for(1ms);
        told = true;
    }, {.supersede = false});
    lane.post([&](const CancelToken&) { second = true; }, {.supersede = false});
    other.post([&](const CancelToken&) { other_ran = true; });
    CHECK(until([&] { return started.load(); }));
    lane.cancel();
    lane.wait();
    CHECK(told.load() && !second.load());
    other.wait();
    CHECK(other_ran.load());  // (another lane's job is not touched)
    CHECK(!lane.busy());
}

// A delayed job runs no sooner than asked, and does not hold back the
// jobs posted after it in its lane.
static void delays() {
    JobQueue q(2);
    JobLane lane(q, "git:reads");
    Log log;
    const auto t0 = std::chrono::steady_clock::now();
    std::atomic<long long> at_ms{0};
    lane.post([&](const CancelToken&) {
        at_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        log.add("late");
    }, {.supersede = false, .delay_ms = 60});
    lane.post([&](const CancelToken&) { log.add("now"); }, {.supersede = false});
    lane.wait();
    CHECK(log.joined() == "now late");
    CHECK(at_ms.load() >= 60);
}

// close() from inside one of its own jobs (the job holds the last owner of
// what has the lane) does not wait for itself; and a closed lane takes no
// posts.
static void close_from_own_job() {
    JobQueue q(2);
    struct Owner {
        JobLane lane;
        explicit Owner(JobQueue& q) : lane(q, "hdl:index") {}
    };
    auto owner = std::make_shared<Owner>(q);
    std::atomic<bool> ran{false};
    owner->lane.post([keep = owner, &ran](const CancelToken&) mutable { ran = true; });
    owner.reset();  // (the job's closure is the last to hold it: it goes on the worker, closing the lane there)
    CHECK(until([&] { return ran.load() && q.idle(); }));
    JobLane closed(q, "closed");
    closed.close();
    std::atomic<bool> after{false};
    CHECK(closed.post([&](const CancelToken&) { after = true; }) == 0);
    std::this_thread::sleep_for(10ms);
    CHECK(!after.load());
}

// Shutdown: queued jobs dropped (their closures freed), the running one
// told and waited for, later posts dropped, lanes closed after it at once.
static void shutdown() {
    auto q = std::make_unique<JobQueue>(2);
    JobLane run(*q, "run"), queued(*q, "queued");
    std::atomic<bool> started{false}, told{false}, queued_ran{false};
    auto freed = std::make_shared<int>(0);
    std::weak_ptr<int> watch = freed;
    run.post([&](const CancelToken& t) {
        started = true;
        while (!t.cancelled()) std::this_thread::sleep_for(1ms);
        told = true;
    }, {.priority = Priority::kBackground});
    CHECK(until([&] { return started.load(); }));
    // (Background, with the one other worker kept for interactive work: queued.)
    queued.post([&, keep = std::move(freed)](const CancelToken&) { queued_ran = true; }, {.priority = Priority::kBackground});
    q->shutdown();
    CHECK(told.load() && !queued_ran.load());
    CHECK(watch.expired());
    CHECK(run.post([](const CancelToken&) {}) == 0);
    run.close();
    queued.close();
    q.reset();
}

// Many lanes, posted to from several threads at once, superseding and not:
// the latest of each lane's superseding posts always runs, and the queue
// settles (TSan's test).
static void stress() {
    JobQueue q(6);
    constexpr int kLanes = 12, kThreads = 4, kPosts = 400;
    std::vector<std::unique_ptr<JobLane>> lanes;
    for (int i = 0; i < kLanes; ++i) lanes.push_back(std::make_unique<JobLane>(q, "lane" + std::to_string(i)));
    std::vector<std::atomic<int>> last(kLanes);
    std::vector<std::atomic<int>> inside(kLanes);
    std::atomic<bool> overlap{false};
    std::vector<std::thread> ts;
    for (int k = 0; k < kThreads; ++k)
        ts.emplace_back([&, k] {
            for (int i = 0; i < kPosts; ++i) {
                const int l = (i * 7 + k) % kLanes;
                const bool sup = (i % 3) != 0;
                const Priority p = static_cast<Priority>(i % 3);
                lanes[l]->post([&, l, i](const CancelToken& t) {
                    if (++inside[l] != 1) overlap = true;
                    if (!t.cancelled()) last[l] = i;
                    --inside[l];
                }, {.priority = p, .supersede = sup});
                if (i % 97 == 0) lanes[l]->cancel();
            }
        });
    for (std::thread& t : ts) t.join();
    // (One more on each lane, superseding: it is what runs last.)
    for (int l = 0; l < kLanes; ++l) lanes[l]->post([&, l](const CancelToken&) { last[l] = -1; });
    for (auto& l : lanes) l->wait();
    CHECK(!overlap.load());
    for (int l = 0; l < kLanes; ++l) CHECK(last[l].load() == -1);
    CHECK(q.idle());
}

// The process's queue: made once, and lanes made without one are on it.
static void shared_queue() {
    JobQueue& q = job_queue();
    CHECK(&q == &job_queue());
    CHECK(q.workers() >= 4);
    JobLane lane("shared");
    std::atomic<bool> ran{false};
    lane.post([&](const CancelToken&) { ran = true; });
    lane.wait();
    CHECK(ran.load());
}

// Buffer snapshots carry the generation the buffer was at; every edit and
// load gives a new one, never another buffer's.
static void snapshot_generations() {
    Buffer a, b;
    CHECK(a.generation() != b.generation());
    const u64 g0 = a.generation();
    a.insert(0, "hello\n");
    const u64 g1 = a.generation();
    CHECK(g1 != g0);
    BufferSnapshot s = a.snapshot();
    CHECK(s.generation == g1 && a.current(s) && a.current(g1));
    CHECK(s.size() == 6);
    a.insert(6, "world\n");  // (typed on the end: the piece grown in place, the snapshot's left as it was)
    CHECK(!a.current(s) && s.size() == 6);
    std::string was;
    for (const Piece& p : s.pieces) was.append(p.p, p.len);
    CHECK(was == "hello\n");
    const u64 g2 = a.generation();
    a.erase(0, 0);  // (nothing erased: the same text, the same generation)
    CHECK(a.generation() == g2);
    a.erase(0, 1);
    CHECK(a.generation() != g2);
    const u64 g3 = a.generation();
    std::vector<Piece> ps;
    CHECK(a.snapshot(&ps) == g3);
    a.insert_pieces(0, ps);
    CHECK(a.generation() != g3);
    const u64 g4 = a.generation();
    a.load_bytes("again");
    CHECK(a.generation() != g4 && a.text(0, a.size()) == "again");
    b.load_bytes("again");
    CHECK(a.generation() != b.generation());  // (the same text, but another buffer's state)
    // (A worker's answer from the snapshot, checked on "the main thread"
    // against the live buffer before it is applied.)
    JobQueue q(2);
    JobLane lane(q, "git:hunks");
    BufferSnapshot snap = a.snapshot();
    std::atomic<u64> answered{0};
    lane.post([&, snap](const CancelToken&) { answered = snap.generation; });
    lane.wait();
    CHECK(a.current(answered.load()));
    a.insert(0, "x");
    CHECK(!a.current(answered.load()));
}

int main() {
    priorities();
    kept_for_interactive();
#if defined(__linux__)
    background_lowered();
#endif
    lanes_in_order();
    supersede();
    appended();
    stale_results_dropped();
    epochs();
    cancel_lane();
    delays();
    close_from_own_job();
    shutdown();
    stress();
    shared_queue();
    snapshot_generations();
    if (failed) {
        std::printf("%d failed\n", failed);
        return 1;
    }
    std::printf("jobqueue: all passed\n");
    return 0;
}
