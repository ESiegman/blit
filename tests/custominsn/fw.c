/* The firmware the tests' programs and simulation are of (make.sh). */
#include "custom_insn.h"

volatile unsigned long ticks;
unsigned long samples[8] = {3, 1, 4, 1, 5, 9, 2, 6};
volatile unsigned long out[8];

#if defined(__riscv)
#define STEP(a, b) fir_step(a, b)
#elif defined(__or1k__)
#define STEP(a, b) l_fir(a, b)
#else
#define STEP(a, b) fir_step(a, b)
#endif

__attribute__((noinline)) unsigned long filter(unsigned long state) {
    for (int i = 0; i < 8; ++i) {
        state = STEP(state, samples[i]);
        out[i] = state;
    }
    return state;
}

__attribute__((used, noinline)) void timer_isr(void) { ticks = ticks + 1; }

int main(void) {
    unsigned long state = 0;
    for (;;) state = filter(state);
}
