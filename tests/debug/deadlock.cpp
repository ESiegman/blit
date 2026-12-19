// Two threads taking two mutexes in opposite orders: each holds one and
// waits for the other (the threads view's deadlock). Each takes its second
// only once both hold their first, so that it deadlocks every time; then
// DEADLOCK_READY, if set, names a file made for the test to wait for.
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

std::mutex a, b;
std::atomic<int> holding{0};

void both_hold() {
    if (++holding == 2)
        if (const char* f = std::getenv("DEADLOCK_READY"))
            if (FILE* o = std::fopen(f, "w")) std::fclose(o);
    while (holding < 2) std::this_thread::yield();
}

void worker_ab() {
    std::lock_guard<std::mutex> first(a);
    both_hold();
    std::lock_guard<std::mutex> second(b);
}

void worker_ba() {
    std::lock_guard<std::mutex> first(b);
    both_hold();
    std::lock_guard<std::mutex> second(a);
}

int main() {
    std::thread t1(worker_ab), t2(worker_ba);
    t1.join();
    t2.join();
    return 0;
}
