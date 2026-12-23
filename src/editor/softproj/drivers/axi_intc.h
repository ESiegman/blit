#ifndef AXI_INTC_H
#define AXI_INTC_H
/* AMD's AXI Interrupt Controller (PG099), and the processor it is wired to. */
#include "../board.h"

static inline void axi_intc_start(uintptr_t base) {
    REG32(base + 0x1c) = 0;
    REG32(base + 0x08) = 0;
    REG32(base + 0x0c) = 0xffffffffu;
    REG32(base + 0x1c) = 3;
}
static inline void axi_intc_on(uintptr_t base, int number) {
    REG32(base + 0x10) = 1u << number;
#if defined(__riscv)
    __asm__ volatile("csrs mie, %0" : : "r"(1u << 11));
    __asm__ volatile("csrsi mstatus, 8");
#elif defined(__MICROBLAZE__)
    uint32_t msr;
    __asm__ volatile("mfs %0, rmsr\n\tori %0, %0, 2\n\tmts rmsr, %0\n\tnop" : "=r"(msr));
#endif
}
static inline void axi_intc_irq(uintptr_t base, void (*call)(int number)) {
    for (uint32_t left; (left = REG32(base + 0x04)) != 0;) {
        int number = 0;
        while (!(left >> number & 1)) ++number;
        call(number);
        REG32(base + 0x0c) = 1u << number; /* (a level stays until its handler has seen to it) */
    }
}

#endif
