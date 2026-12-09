// A paused program's threads (hungstacks.hpp): grouped by the stacks they
// share, the lock each waits in and what to ask of it, a deadlock found.
#include <cstdio>
#include <string>

#include "hungstacks.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static HungFrame F(const char* name, u32 line = 0, const char* path = "") { return {name, path, line, 0}; }

int main() {
    // Two workers deadlocked on two mutexes, a third idle in a condition
    // wait, main joining.
    std::vector<HungThread> t(4);
    t[0].id = 1, t[0].lwp = 100, t[0].name = "app";
    t[0].frames = {F("__futex_abstimed_wait_common"), F("__pthread_clockjoin_ex"), F("std::thread::join()"), F("main", 30, "/p/main.cpp")};
    t[1].id = 2, t[1].lwp = 101;
    t[1].frames = {F("futex_wait"), F("__lll_lock_wait"), F("___pthread_mutex_lock"), F("__gthread_mutex_lock", 749, "/usr/include/x86_64-linux-gnu/c++/14/bits/gthr-default.h"),
                   F("std::mutex::lock", 113, "/usr/include/c++/14/bits/std_mutex.h"), F("transfer", 12, "/p/main.cpp"), F("worker_a", 18, "/p/main.cpp"), F("start_thread")};
    t[1].mutex = "0x5555555580a0", t[1].owner_lwp = 102;
    t[2].id = 3, t[2].lwp = 102;
    t[2].frames = {F("futex_wait"), F("__lll_lock_wait"), F("___pthread_mutex_lock"), F("__gthread_mutex_lock", 749, "/usr/include/x86_64-linux-gnu/c++/14/bits/gthr-default.h"),
                   F("std::mutex::lock", 113, "/usr/include/c++/14/bits/std_mutex.h"), F("transfer", 12, "/p/main.cpp"), F("worker_b", 22, "/p/main.cpp"), F("start_thread")};
    t[2].mutex = "0x5555555580e0", t[2].owner_lwp = 101;
    t[3].id = 4, t[3].lwp = 103;
    t[3].frames = {F("__futex_abstimed_wait_common"), F("pthread_cond_wait"), F("idle", 40, "/p/main.cpp"), F("start_thread")};

    const auto ask = hung_lock_ask(t[1].frames);
    check("asked of libstdc++'s frame", ask ? std::to_string(ask->frame) + " " + ask->address + " " + ask->owner : "none", "3 __mutex __mutex->__data.__owner");
    check("std::mutex::lock alone", hung_lock_ask({F("std::mutex::lock"), F("f")}) ? hung_lock_ask({F("std::mutex::lock"), F("f")})->owner : "none", "_M_mutex.__data.__owner");
    check("not waiting", std::to_string(hung_waits(t[3].frames)) + std::to_string(hung_lock_ask(t[3].frames).has_value()), "00");
    check("macOS's wait", std::to_string(hung_waits({F("__psynch_mutexwait"), F("_pthread_mutex_firstfit_lock_wait"), F("f")})), "1");

    const auto boxes = hung_group(t);
    std::string got;
    for (const HungBox& b : boxes) {
        got += std::to_string(b.threads.size()) + ":" + b.frames.front().name + "(" + std::to_string(b.frames.size()) + ")[";
        for (const HungBox& k : b.kids) got += std::to_string(k.threads.size()) + ":" + k.frames.front().name + "(" + std::to_string(k.frames.size()) + ")";
        got += "] ";
    }
    check("grouped: the three started threads part at their second frame", got, "3:start_thread(1)[1:worker_a(7)1:worker_b(7)1:idle(3)] 1:main(4)[] ");
    const auto cycles = hung_cycles(t);
    check("the deadlock", cycles.size() == 1 ? std::to_string(cycles[0][0]) + "," + std::to_string(cycles[0][1]) : std::to_string(cycles.size()), "2,3");

    const std::string md = hung_markdown(t, "/p");
    check("summary", md.substr(0, md.find("\n\n", 10)), "# Threads\n\n4 threads, 2 waiting for a mutex.");
    check("deadlock said", std::to_string(md.find("**Deadlock:** thread 2 waits for 0x5555555580a0, held by thread 3; thread 3 waits for 0x5555555580e0, held by thread 2. None of them can go on.") != std::string::npos), "1");
    check("where it locks: the program's own frame", std::to_string(md.find("- Thread 2 waits for the mutex 0x5555555580a0, held by thread 3, at [main.cpp:12](/p/main.cpp#L12)") != std::string::npos), "1");
    check("a long box cut", std::to_string(md.find("\xE2\x80\xA6 2 frames") != std::string::npos), "1");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("hungstacks: all passed\n");
    return failed ? 1 : 0;
}
