#include "livelook.hpp"
#include "threadstart.hpp"

#include <condition_variable>
#include <mutex>
#include <thread>

namespace blit {

struct TimedLook::Shared {
    std::mutex mu;
    std::condition_variable_any cv;
    bool on_show = true;  // (just opened, in front)
    bool turned = false;  // shown again since the last look
    std::stop_source stop;
};

TimedLook::TimedLook() : s_(std::make_shared<Shared>()) {}

TimedLook::~TimedLook() { s_->stop.request_stop(); }  // (which wakes it, waiting)

void TimedLook::start(std::chrono::milliseconds every, bool now, std::function<void(std::stop_token)> look) {
    thread_start([s = s_, every, now, look = std::move(look)] {
        const std::stop_token stop = s->stop.get_token();
        for (bool first = now;; first = false) {
            {
                std::unique_lock lock(s->mu);
                if (!first) s->cv.wait_for(lock, stop, every, [&] { return s->turned; });
                if (!s->on_show) s->cv.wait(lock, stop, [&] { return s->on_show; });
                s->turned = false;
            }
            if (stop.stop_requested()) return;
            look(stop);
        }
    }).detach();
}

void TimedLook::show(bool on) {
    {
        std::lock_guard lock(s_->mu);
        if (s_->on_show == on) return;
        s_->on_show = on;
        s_->turned = on;
    }
    if (on) s_->cv.notify_all();
}

}  // namespace blit
