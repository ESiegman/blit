// Two threads taking two mutexes in opposite orders: each holds one and
// waits for the other (the threads view's deadlock).
#include <chrono>
#include <mutex>
#include <thread>

std::mutex a, b;

void worker_ab() {
    std::lock_guard<std::mutex> first(a);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    std::lock_guard<std::mutex> second(b);
}

void worker_ba() {
    std::lock_guard<std::mutex> first(b);
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    std::lock_guard<std::mutex> second(a);
}

int main() {
    std::thread t1(worker_ab), t2(worker_ba);
    t1.join();
    t2.join();
    return 0;
}
