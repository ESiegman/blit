// What tests/ir_test.cpp's dumps are of.
#include "clip.hpp"
extern "C" int printf(const char* format, ...);
struct Point {
    int x, y;
};
static int calls = 0;
__attribute__((noinline)) int norm(const Point& p) {
    ++calls;
    return p.x * p.x + p.y * p.y;
}
int total(const Point* p, int n) {
    int s = 0;
    for (int i = 0; i < n; ++i) {
        if (p[i].x > 0) s += clip(norm(p[i]));
    }
    printf("sum; %d {\n", s);
    return s;
}
