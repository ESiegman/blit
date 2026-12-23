#ifndef AXI_TIMER_H
#define AXI_TIMER_H
/* AMD's AXI Timer (PG079): its first timer counting up for ever, as the
   board's clock; its second, where it has one, an interrupt every so many
   ticks. */
#include "../board.h"

static inline void axi_timer_start(uintptr_t base) {
    REG32(base + 0x04) = 0;
    REG32(base + 0x00) = 0x20;
    REG32(base + 0x00) = 0x90;
}
static inline uint32_t axi_timer_now(uintptr_t base) { return REG32(base + 0x08); }

static inline void axi_timer_every(uintptr_t base, uint32_t ticks) {
    REG32(base + 0x14) = ticks - 2;
    REG32(base + 0x10) = 0x120;
    REG32(base + 0x10) = 0x1d2;
}
static inline void axi_timer_irq_seen(uintptr_t base) { REG32(base + 0x10) |= 0x100; }

#endif
