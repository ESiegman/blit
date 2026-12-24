// Structs that several threads use at once: some whose fields share a cache
// line between them, some whose do not.
#include "threads.hpp"

constexpr unsigned kSize = 256, kMask = kSize - 1;

// One thread puts in, one takes out: head and tail are on one line.
struct Ring {
    std::atomic<unsigned> head;
    std::atomic<unsigned> tail;
    int slots[kSize];

    Ring() { head.store(0), tail.store(0); }
    bool push(int x) {
        const unsigned at = tail.load();
        if (at - head.load() == kSize) return false;
        slots[at & kMask] = x;
        tail.store(at + 1);
        return true;
    }
    bool pop(int* x) {
        const unsigned at = head.load();
        if (at == tail.load()) return false;
        *x = slots[at & kMask];
        head.store(at + 1);
        return true;
    }
};

// Apart, where a line is 64 bytes; not where it is 128.
struct Padded {
    alignas(64) std::atomic<unsigned> head;
    alignas(64) std::atomic<unsigned> tail;
};

// Each thread counts in its own element: they are all on one line.
struct Counts {
    long hits[8];
    long limit;
};
struct Slot {
    long done;
    int id;
};

// Always under its lock, so that only one thread has the line at a time.
struct Bank {
    std::mutex lock;
    long in, out;
    void put(long n) {
        std::lock_guard<std::mutex> held(lock);
        in += n;
    }
    long take() {
        std::lock_guard<std::mutex> held(lock);
        out += 1;
        return out;
    }
};

// A flag that is set once, beside what the thread counts.
struct Worker {
    std::atomic<bool> stop;
    long rounds;
    void run() {
        while (!stop.load()) ++rounds;
    }
    void end() { stop.store(true); }
};

void put_all(Ring* r, Padded& p, Bank& b) {
    for (int i = 0; i < 100000; ++i) {
        while (!r->push(i)) {}
        p.tail.fetch_add(1);
        b.put(i);
    }
}
void take_all(Ring* r, Padded& p, Bank& b) {
    for (int i = 0, x; i < 100000; ++i) {
        while (!r->pop(&x)) {}
        p.head.fetch_add(1);
        b.take();
    }
}
void count(Counts* c, int me) {
    for (long i = 0; i < c->limit; ++i) c->hits[me]++;
}
void work(Slot& s) {
    for (int i = 0; i < 1000; ++i) s.done += s.id;
}

void run_all(Ring* r, Padded& p, Bank& b, Counts* c, Worker& w) {
    std::thread a(put_all, r, p, b), z(take_all, r, p, b);
    std::thread rounds(&Worker::run, &w);
    Slot slots[4] = {};
    for (int i = 0; i < 4; ++i) {
        std::thread one(count, c, i);
        std::thread two([&, i] { work(slots[i]); });
        one.join(), two.join();
    }
    w.end();
    a.join(), z.join(), rounds.join();
}
