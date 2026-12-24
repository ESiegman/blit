#pragma once
#include <atomic>

namespace net {

struct Ring {
    unsigned long head = 0;
    unsigned long tail = 0;
    char name[40] = {};
    unsigned long capacity = 0;
    void pop() { tail = tail + 1; }
};

// (Its first fields are named as Ring's, and lie as they do.)
struct Queue {
    unsigned long head = 0;
    unsigned long tail = 0;
};

struct Slot {
    std::atomic<unsigned long> sent;
    unsigned long lost;
};
struct Stats {
    unsigned long total;
    Slot each[3];
};

// Two that nothing tells apart where only `value` is seen.
struct Left {
    unsigned long value, other;
};
struct Right {
    unsigned long value, another;
};

}  // namespace net
