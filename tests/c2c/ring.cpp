// What tests/c2c has samples of (make.sh): threads that take cache lines from
// each other. It is compiled, never run.
#include "ring.hpp"

net::Stats stats;

void produce(net::Ring* ring, long n) {
    for (long i = 0; i < n; ++i) {
        ring->head = ring->head + 1;
        stats.each[0].sent.fetch_add(1);
    }
}

void consume(net::Ring* ring, long n) {
    for (long i = 0; i < n; ++i) {
        ring->pop();
        stats.each[1].sent.fetch_add(1);
    }
}

void drain(net::Queue* queue) {
    queue->tail = queue->tail + 1;
}

long either(void* left, void* right) {
    return static_cast<net::Left*>(left)->value + static_cast<net::Right*>(right)->value;
}

extern "C" void _start() {
    net::Ring ring;
    net::Queue queue;
    produce(&ring, 1), consume(&ring, 1), drain(&queue);
    either(&ring, &queue);
    for (;;) {}
}
