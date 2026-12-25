#pragma once
// Threads that may not start. A machine at its limit of threads or
// processes (a shared login node has one for each user) starts no more, and
// a std::thread ends the whole program then; these say so instead, for
// blit's agent, which has other programs to keep running.
#include <pthread.h>

#include <memory>
#include <stop_token>
#include <type_traits>
#include <utility>
#include <vector>

namespace blit {

// `f` run on a thread of its own, which nobody waits for: false, with
// nothing run, if it could not be started.
template <class F>
bool thread_started(F f) {
    auto held = std::make_unique<F>(std::move(f));
    pthread_t t;
    if (::pthread_create(&t, nullptr, [](void* p) -> void* {
            const std::unique_ptr<F> run(static_cast<F*>(p));
            (*run)();
            return nullptr;
        }, held.get()) != 0) return false;
    held.release();
    ::pthread_detach(t);
    return true;
}

// As a std::jthread: asked to stop, and waited for, as it goes. `f` is given
// the stop token if it takes one.
class MayThread {
public:
    MayThread() = default;
    ~MayThread() { end(); }
    MayThread(MayThread&& o) noexcept : t_(o.t_), on_(std::exchange(o.on_, false)), stop_(std::move(o.stop_)) {}
    MayThread& operator=(MayThread&& o) noexcept {
        if (this != &o) end(), t_ = o.t_, on_ = std::exchange(o.on_, false), stop_ = std::move(o.stop_);
        return *this;
    }

    // False: not started, and nothing run.
    template <class F>
    bool start(F f) {
        end();
        stop_ = {};
        auto run = [f = std::move(f), token = stop_.get_token()]() mutable {
            if constexpr (std::is_invocable_v<F&, std::stop_token>) f(std::move(token));
            else f();
        };
        using Run = decltype(run);
        auto held = std::make_unique<Run>(std::move(run));
        on_ = ::pthread_create(&t_, nullptr, [](void* p) -> void* {
            const std::unique_ptr<Run> r(static_cast<Run*>(p));
            (*r)();
            return nullptr;
        }, held.get()) == 0;
        if (on_) held.release();
        return on_;
    }
    bool joinable() const { return on_; }
    void request_stop() { stop_.request_stop(); }
    void join() {
        if (std::exchange(on_, false)) ::pthread_join(t_, nullptr);
    }

private:
    void end() {
        if (on_) request_stop(), join();
    }
    pthread_t t_{};
    bool on_ = false;
    std::stop_source stop_;
};

// Up to `n` threads more that run `f` (a copy each), to help with work that
// gets done without them: how many were started.
template <class F>
unsigned threads_add(std::vector<MayThread>& to, unsigned n, const F& f) {
    for (unsigned k = 0; k < n; ++k) {
        MayThread t;
        if (!t.start(f)) return k;
        to.push_back(std::move(t));
    }
    return n;
}

}  // namespace blit
