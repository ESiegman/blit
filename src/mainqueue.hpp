#pragma once
// Work for the main thread, posted from any thread: the one way a worker
// hands something to the main loop that is not a feature's own inbox
// (App::main_, drained on Wake::kMain).
//
// A worker that must post after it has been handed off holds a Handle, not
// the App: once the queue is gone (the App is going), a Handle's post is
// dropped, and what was queued is dropped without being run, so that no
// closure runs against an App that has ended. The work itself still runs
// on the main thread, where it may use the App as it likes.
#include <cstddef>
#include <functional>
#include <memory>

namespace blit {

class MainQueue {
public:
    using Work = std::move_only_function<void()>;
    // `wake`: told after each post, with the queue's lock held (App:
    // post_wake(Wake::kMain)); it must not post.
    explicit MainQueue(std::function<void()> wake);
    ~MainQueue();
    MainQueue(const MainQueue&) = delete;
    MainQueue& operator=(const MainQueue&) = delete;

    void post(Work w);
    // (The main thread) what was posted, in order; what that posts runs at
    // the next call. How many ran.
    size_t run();

    class Handle {
    public:
        Handle() = default;
        bool post(Work w) const;  // false, w dropped: the queue has gone
    private:
        friend class MainQueue;
        explicit Handle(std::weak_ptr<struct MainQueueState> s) : s_(std::move(s)) {}
        std::weak_ptr<struct MainQueueState> s_;
    };
    Handle handle() const { return Handle(s_); }

private:
    std::shared_ptr<struct MainQueueState> s_;
};

}  // namespace blit
