#pragma once
// What a live tab (the Machine tab's figures, the containers') is kept up
// to date by: a thread that looks again every so often while the tab is on
// show, and nothing while it is not. Closed, the tab waits for nothing: a
// look under way (another machine may take half a minute to answer) is
// asked to stop, and its thread is let go of. So a look holds on to what it
// uses itself (shared pointers, copies), nothing of the tab's.
#include <chrono>
#include <functional>
#include <memory>
#include <stop_token>

namespace blit {

class TimedLook {
public:
    TimedLook();
    ~TimedLook();
    TimedLook(const TimedLook&) = delete;
    TimedLook& operator=(const TimedLook&) = delete;

    // Begins (once): `look` is called on its thread each `every`, the first
    // time at once (`now`) or after as long.
    void start(std::chrono::milliseconds every, bool now, std::function<void(std::stop_token)> look);
    // Whether the tab is on show (each frame says so); shown again, it is
    // looked at without waiting for the next turn.
    void show(bool on);

private:
    struct Shared;
    std::shared_ptr<Shared> s_;
};

}  // namespace blit
