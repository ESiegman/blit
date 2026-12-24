// Coroutines, a virtual table and exceptions, for tests/cxxlayout_test.cpp
// (make.sh compiles it, and runs it with rest.cpp).
#include "sample.hpp"

namespace net {
struct Server {
    int port = 80;
    Task serve(const Wait& first, int count) {
        char buffer[64];
        int asked = count * 3;
        use(&asked);
        for (int i = 0; i < count; ++i) {
            use(buffer);
            long got = co_await Wait{i};
            co_yield buffer[i] + static_cast<int>(got);
        }
        use(&first);
    }
};
}  // namespace net
Task serving(const Wait& first) {
    net::Server s;
    return s.serve(first, 2);
}
Task once(int n) {
    double kept = n;
    use(&kept);
    co_await Wait{n};
    use(&kept);
}

void ui::Dot::save() {}

struct Err { int code; };
struct Lock { Lock(); ~Lock(); };
void note(const char*) noexcept;
int plain(int a) { return a * 3; }
int locked(int a) {
    Lock l;
    return risky(a);
}
int caught(int a) {
    try {
        Lock l;
        return risky(a);
    } catch (const Err& e) {
        note("err");
        return e.code;
    } catch (...) {
        note("other");
        throw;
    }
}
void check(int a) {
    if (a < 0) throw Err{a};
}
int quiet(int a) noexcept { return risky(a) + 1; }
