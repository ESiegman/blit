#include <stddef.h>
void scale(float *restrict a, const float *restrict b, size_t n) {
    for (size_t i = 0; i < n; ++i)
        a[i] = b[i] * 2.0f;
}
void fixed(float *restrict a, const float *restrict b) {
    for (int i = 0; i < 1024; ++i)
        a[i] = b[i] * 2.0f;
}
_Alignas(64) float ga[1024], gb[1024];
void aligned(void) {
    for (int i = 0; i < 1024; ++i)
        ga[i] = gb[i] * 2.0f;
}
void known_tail(void) {
    for (int i = 0; i < 1021; ++i)
        ga[i] = gb[i] * 2.0f;
}
float chain(const float *a, int n) {
    float s = 0;
    for (int i = 1; i < n; ++i)
        s = s * a[i] + a[i - 1];
    return s;
}
int find(const int *a, int n, int x) {
    for (int i = 0; i < n; ++i)
        if (a[i] == x) return i;
    return -1;
}
void call(int *a, int n, int (*f)(int)) {
    for (int i = 0; i < n; ++i)
        a[i] = f(a[i]);
}
