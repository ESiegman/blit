#ifndef ARM_GIC_H
#define ARM_GIC_H
/* Arm's Generic Interrupt Controller, versions 1 and 2: the distributor,
   and the processor's own side of it. */
#include "../board.h"

static inline void arm_gic_start(uintptr_t distributor, uintptr_t processor) {
    REG32(distributor) = 0;
    for (int i = 0; i < 6; ++i) REG32(distributor + 0x180 + i * 4) = 0xffffffffu; /* all of them off */
    REG32(processor + 4) = 0xff; /* every priority is let through */
    REG32(processor) = 1;
    REG32(distributor) = 1;
}
static inline void arm_gic_on(uintptr_t distributor, int number) {
    *(volatile uint8_t *)(distributor + 0x400 + number) = 0xa0;
    *(volatile uint8_t *)(distributor + 0x800 + number) = 1; /* to the first core */
    REG32(distributor + 0x100 + number / 32 * 4) = 1u << (number % 32);
#ifdef __aarch64__
    __asm__ volatile("msr daifclr, #2");
#else
    __asm__ volatile("cpsie i");
#endif
}
static inline void arm_gic_irq(uintptr_t processor, void (*call)(int number)) {
    for (;;) {
        const uint32_t which = REG32(processor + 0xc);
        if ((which & 0x3ff) >= 1020) return; /* (none left) */
        call((int)(which & 0x3ff));
        REG32(processor + 0x10) = which;
    }
}

#endif
