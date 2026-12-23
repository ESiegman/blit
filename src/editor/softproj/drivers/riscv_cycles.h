#ifndef RISCV_CYCLES_H
#define RISCV_CYCLES_H
/* A RISC-V core's own count of its cycles, for a design with no timer. */
#include "../board.h"

static inline uint32_t riscv_cycles_now(void) {
    uint32_t now;
    __asm__ volatile("csrr %0, mcycle" : "=r"(now));
    return now;
}

#endif
