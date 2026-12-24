// What keeps a live tab up to date (livelook.hpp): it looks at once and
// then every so often, not while the tab is not on show, again as soon as
// it is, and closing the tab does not wait for a look under way.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <thread>

#include "livelook.hpp"

using namespace blit;
using namespace std::chrono_literals;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static std::string yes(bool b) { return b ? "yes" : "no"; }

static bool until(const std::function<bool()>& done) {
    for (int i = 0; i < 2000 && !done(); ++i) std::this_thread::sleep_for(5ms);
    return done();
}

int main() {
    auto looks = std::make_shared<std::atomic<int>>(0);
    auto look = [looks](std::stop_token) { ++*looks; };
    {
        TimedLook l;
        l.start(1h, true, look);
        check("looked at once", yes(until([&] { return *looks == 1; })), "yes");
        l.show(false);
        l.show(true);
        check("shown again: looked at without waiting for its turn", yes(until([&] { return *looks == 2; })), "yes");
    }
    *looks = 0;
    {
        TimedLook l;
        l.start(5ms, false, look);
        check("every so often", yes(until([&] { return *looks >= 3; })), "yes");
        l.show(false);
        std::this_thread::sleep_for(50ms);  // (one under way ends)
        const int then = *looks;
        std::this_thread::sleep_for(100ms);
        check("not on show: not looked at", std::to_string(*looks - then), "0");
    }
    // A look that is waiting for something that does not come.
    struct Slow {
        std::atomic<bool> in{false}, told{false}, go{false}, done{false};
    };
    auto slow = std::make_shared<Slow>();
    auto l = std::make_unique<TimedLook>();
    l->start(1h, true, [slow](std::stop_token stop) {
        slow->in = true;
        while (!slow->go) std::this_thread::sleep_for(1ms);
        slow->told = stop.stop_requested();
        slow->done = true;
    });
    check("a look under way", yes(until([&] { return slow->in.load(); })), "yes");
    l.reset();  // (would not return before `go` if it waited for the look)
    check("the tab closed while it is", yes(slow->done), "no");
    slow->go = true;
    check("and the look was asked to stop", yes(until([&] { return slow->done.load(); }) && slow->told), "yes");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("livelook: all passed\n");
    return failed ? 1 : 0;
}
