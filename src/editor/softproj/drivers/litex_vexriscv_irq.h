#ifndef LITEX_VEXRISCV_IRQ_H
#define LITEX_VEXRISCV_IRQ_H
/* The interrupts of a VexRiscv in a LiteX SoC: which are let in, and which
   wait, are registers of the core's own. */
#include "../board.h"

static inline void litex_vexriscv_irq_start(void) { __asm__ volatile("csrw 0xbc0, zero"); }
static inline void litex_vexriscv_irq_on(int number) {
    __asm__ volatile("csrs 0xbc0, %0" : : "r"(1u << number));
    __asm__ volatile("csrs mie, %0" : : "r"(1u << 11));
    __asm__ volatile("csrsi mstatus, 8");
}
static inline void litex_vexriscv_irq(void (*call)(int number)) {
    for (;;) {
        uint32_t waiting, let_in;
        __asm__ volatile("csrr %0, 0xfc0" : "=r"(waiting));
        __asm__ volatile("csrr %0, 0xbc0" : "=r"(let_in));
        waiting &= let_in;
        if (!waiting) return;
        int number = 0;
        while (!(waiting >> number & 1)) ++number;
        call(number);
    }
}

#endif
