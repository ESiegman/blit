#ifndef ARM_GLOBAL_TIMER_H
#define ARM_GLOBAL_TIMER_H
/* The Cortex-A9's global timer: 64 bits, at half the processor's clock. */
#include "../board.h"

static inline void arm_global_timer_start(uintptr_t base) {
    REG32(base + 8) = 0;
    REG32(base + 0) = 0;
    REG32(base + 4) = 0;
    REG32(base + 8) = 1;
}
static inline uint64_t arm_global_timer_now(uintptr_t base) {
    for (;;) {
        const uint32_t high = REG32(base + 4), low = REG32(base);
        if (REG32(base + 4) == high) return (uint64_t)high << 32 | low;
    }
}

#endif
