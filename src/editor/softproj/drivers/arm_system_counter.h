#ifndef ARM_SYSTEM_COUNTER_H
#define ARM_SYSTEM_COUNTER_H
/* An Armv8-A core's own counter, which the system's counter feeds: that is
   turned on here, as AMD's first stage boot loader does when there is one. */
#include "../board.h"

static inline uint64_t arm_system_counter_hz(void) {
    uint64_t hz;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(hz));
    return hz;
}
static inline void arm_system_counter_start(uintptr_t base, uint32_t hz) {
    uint64_t level;
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(level));
    if (level != 0xc || arm_system_counter_hz()) return; /* (set up already, or not ours to) */
    REG32(base + 0x20) = hz;
    REG32(base) = 1;
    __asm__ volatile("msr cntfrq_el0, %0" : : "r"((uint64_t)hz));
}
static inline uint64_t arm_system_counter_now(void) {
    uint64_t now;
    __asm__ volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(now));
    return now;
}

#endif
