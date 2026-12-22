#include "clip.hpp"

static int flip(int x) {
    return x ^ 5;
}

int dot(const int* a, volatile int* out) {
    int s = 0;
#pragma GCC unroll 4
    for (int i = 0; i < 4; ++i)
        *out = s += flip(a[i]);
    return s;
}

int both(int a, int b) {
    return flip(a) - clip(b);
}
