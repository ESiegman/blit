/* Vectors to look at in the debugger's lanes: a and b in the first two
   vector registers as grow is called (x86-64's and Arm's both pass them
   there), a new value each time round. */
#include <stdio.h>
typedef float v4f __attribute__((vector_size(16)));
__attribute__((noinline)) v4f grow(v4f a, v4f b) {
    return a * b + a;
}
int main(void) {
    v4f a = {1, 2, 3, 4}, b = {0.5f, 0.25f, 2, 8};
    float total = 0;
    for (int i = 0; i < 20; ++i) {
        total += (float)(i * i);
        if (i < 3) a = grow(a, b);
    }
    printf("%g %g\n", a[0], total);
    return 0;
}
