// Two threads taking two mutexes in opposite orders: each holds one and
// waits for the other (the threads view's deadlock). Each takes its second
// only once both hold their first, so that it deadlocks every time; then
// DEADLOCK_READY, if set, names a file made for the test to wait for: once
// both threads sleep in the lock of their second.
#include <sys/syscall.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>

std::mutex a, b;
std::atomic<int> holding{0}, locking[2];  // (locking: a thread's id, as it is about to take its second)

void both_hold(int me) {
    ++holding;
    while (holding < 2) std::this_thread::yield();
    locking[me] = static_cast<int>(syscall(SYS_gettid));
}

void worker_ab() {
    std::lock_guard<std::mutex> first(a);
    both_hold(0);
    std::lock_guard<std::mutex> second(b);
}

void worker_ba() {
    std::lock_guard<std::mutex> first(b);
    both_hold(1);
    std::lock_guard<std::mutex> second(a);
}

// Whether the thread sleeps: past both_hold there is only the lock for it to sleep in.
bool sleeps(int tid) {
    char line[512] = "";
    if (FILE* f = tid ? std::fopen(("/proc/self/task/" + std::to_string(tid) + "/stat").c_str(), "r") : nullptr) {
        (void)!std::fgets(line, sizeof line, f);
        std::fclose(f);
    }
    const std::string s = line;
    const size_t name_ends = s.rfind(") ");
    return name_ends != std::string::npos && s[name_ends + 2] == 'S';
}

int main() {
    std::thread t1(worker_ab), t2(worker_ba);
    if (const char* f = std::getenv("DEADLOCK_READY")) {
        while (!sleeps(locking[0]) || !sleeps(locking[1])) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (FILE* o = std::fopen(f, "w")) std::fclose(o);
    }
    t1.join();
    t2.join();
    return 0;
}
