// A kernel that ends by itself: once it is seen to have ended, that is
// among what it has said (kernel.hpp), so that who polls it and then looks
// cannot miss it.
#include <cstdio>
#include <string>

#include "kernel.hpp"

using namespace blit;

int main() {
    int missed = 0;
    constexpr int kTimes = 60;
    for (int i = 0; i < kTimes; ++i) {
        Kernel k;
        std::string err;
        if (!k.start("true", "/", "/", [] {}, &err)) {
            std::printf("FAIL: not started: %s\n", err.c_str());
            return 1;
        }
        while (!k.ended()) {
        }
        bool said = false;
        for (const Kernel::Event& e : k.poll()) said |= e.kind == Kernel::Event::kEnded;
        missed += !said;
    }
    if (missed) std::printf("FAIL: %d of %d ends were not said yet when they were seen\n", missed, kTimes);
    else std::printf("kernelend: all passed\n");
    return missed ? 1 : 0;
}
