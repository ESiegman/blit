// What tests/irgraph_test.cpp's dumps are of: a switch, a try, a goto and a call that does not come back.
#include <cstdlib>
struct Lock { Lock(); ~Lock(); };
int work(int);
void other();
int pick(int k, int (*f)(int)) {
    switch (k) {
        case 1: return work(10);
        case 2: case 3: other(); break;
        case 4: return f(k);
        case 7: return work(3) * 2;
        case 9: other(); return 5;
        default: abort();
    }
    return 0;
}
int guard(int n) {
    try {
        Lock l;
        if (n < 0) throw n;
        work(n);
    } catch (int e) {
        return e;
    } catch (...) {
        other();
    }
    return work(1);
}
int early(int n) {
again:
    if (n > 5) { n -= work(n); goto again; }
    while (n--) if (work(n) == 3) break;
    return n;
}
