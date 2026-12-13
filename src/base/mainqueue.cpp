#include "mainqueue.hpp"

#include <mutex>
#include <utility>
#include <vector>

namespace blit {

struct MainQueueState {
    std::mutex mu;
    std::vector<MainQueue::Work> work;  // (mu)
    std::function<void()> wake;
    bool closed = false;  // (mu) the queue has gone: nothing more is taken

    bool post(MainQueue::Work w) {
        std::lock_guard l(mu);
        if (closed) return false;
        work.push_back(std::move(w));
        if (wake) wake();
        return true;
    }
};

MainQueue::MainQueue(std::function<void()> wake) : s_(std::make_shared<MainQueueState>()) { s_->wake = std::move(wake); }

MainQueue::~MainQueue() {
    std::vector<Work> dropped;
    {
        std::lock_guard l(s_->mu);
        s_->closed = true;
        dropped.swap(s_->work);
    }
    // (Destroyed here, outside the lock: a closure's captures may post.)
}

void MainQueue::post(Work w) { s_->post(std::move(w)); }

size_t MainQueue::run() {
    std::vector<Work> now;
    {
        std::lock_guard l(s_->mu);
        now.swap(s_->work);
    }
    for (Work& w : now) w();
    return now.size();
}

bool MainQueue::Handle::post(Work w) const {
    const std::shared_ptr<MainQueueState> s = s_.lock();
    return s && s->post(std::move(w));
}

}  // namespace blit
