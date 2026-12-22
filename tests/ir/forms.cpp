// Forms of C++ that tests/syntaxtree_test.cpp's dumps are of, besides sum.cpp's.
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define EXPORT inline
template <class T> struct Box {
    T v;
    T get() const { return v; }
};
enum Kind { kOne, kFour = 4 };
namespace n {
int pick(Kind k) {
    switch (k) {
        case kOne: return 1;
        default: return MAX(k, 3) + 1;
    }
}
}  // namespace n
EXPORT int call(int x = 3) {
    auto add = [x](int y) { return x + y; };
    Box<int> b{x};
    return b.get() + add(2);
}
int loops(const char* s, int* p) {
    int a[3] = {1, 2, 3};
    double d = 1.5e3;
    do { a[0]++; } while (*s++);
    while (d > 0) d -= 1;
    int (*f)(int) = &call;
    return !a[1] ? f(a[2] << 3) : p == nullptr || *p < 3 ? -(int)d : ~a[0];
}
