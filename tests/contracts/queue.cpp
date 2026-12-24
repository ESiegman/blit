#include "queue.hpp"

#include <thread>

constexpr int kTooMany = 65;

namespace app {

void Queue::push(int n) {
    std::lock_guard<std::mutex> lock(mu_);
    push_locked(n);
}
void Queue::push_locked(int n) {
    items_.push_back(n);
    grow();
}
// (Its rule is in no words: everyone who calls it has the lock.)
void Queue::grow() { items_.reserve(items_.size() * 2); }

bool Queue::pop(int* to) {
    std::unique_lock lock(mu_);
    if (empty_now()) {
        lock.unlock();
        return false;
    }
    *to = items_.back();
    items_.pop_back();
    return true;
}
int Queue::size() const {
    return static_cast<int>(items_.size());  // BROKEN lock: items_ is guarded by mu_, which isn't held here
}
void Queue::clear() {
    {
        const std::scoped_lock lock(mu_);
        items_.clear();
    }
    push_locked(0);  // BROKEN lock: Queue::push_locked() needs mu_ held, and it isn't here
}
void Queue::refill(int count) {
    std::lock_guard lock(mu_);
    for (int i = 0; i < count; ++i) push_locked(i);
    push(1);  // BROKEN lock: Queue::push() must not be called with mu_ held, and it is held here
}

void Log::write(const char* text, int level) {
    mu_.lock();
    if (level > 3) {
        mu_.unlock();
        return;
    }
    ++lines_;
    if (lines_ > 100) rotate();
    mu_.unlock();
    (void)text;
}
void Log::rotate() { lines_ = 0; }
void Log::draw() {
    rotate();  // BROKEN lock: Log::rotate() needs mu_ held, and it isn't here
}
void Log::flush() {}

namespace {

Log the_log;

void show_all() { the_log.draw(); }  // BROKEN thread: Log::draw() is only for the main thread, and this runs on another thread (started at queue.cpp:82; worker > show_all)

void worker(Queue* queue) {
    int n = 0;
    while (queue->pop(&n)) show_all();
    queue->pop(&n);  // BROKEN error: Queue::pop()'s result must be used, and it is dropped here
}
void quiet() noexcept {
    the_log.write("bye", 0);  // BROKEN error: Log::write() can throw, and quiet() is noexcept: that would end the program
}

}  // namespace

void run() {
    Queue queue;
    std::thread thread(worker, &queue);
    queue.refill(0);  // BROKEN condition: Queue::refill() asks for count > 0, and count is 0 here
    queue.refill(kTooMany);  // BROKEN condition: Queue::refill() asks for count <= kMost, and count is kTooMany here
    queue.refill(8);
    the_log.write(nullptr, 1);  // BROKEN condition: Log::write() asks for text != nullptr, and text is nullptr here
    the_log.write("x", -1);  // BROKEN condition: Log::write() asks for level >= 0, and level is -1 here
    the_log.write(nullptr, 1);  // NOLINT(contracts)
    the_log.draw();
    quiet();
    thread.join();
}

}  // namespace app
