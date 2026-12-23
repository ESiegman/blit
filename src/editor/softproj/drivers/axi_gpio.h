#ifndef AXI_GPIO_H
#define AXI_GPIO_H
/* AMD's AXI GPIO (PG144): channel 1, and channel 2 where the block has it. */
#include "../board.h"

static inline void axi_gpio_direction(uintptr_t base, int channel, uint32_t inputs) { REG32(base + (channel == 2 ? 0xc : 4)) = inputs; }
static inline void axi_gpio_write(uintptr_t base, int channel, uint32_t bits) { REG32(base + (channel == 2 ? 8 : 0)) = bits; }
static inline uint32_t axi_gpio_read(uintptr_t base, int channel) { return REG32(base + (channel == 2 ? 8 : 0)); }

/* Its interrupt at a change of an input (the block made with "Enable
   Interrupt"): asked for, and in the handler told that it was seen. */
static inline void axi_gpio_irq_start(uintptr_t base, uint32_t channels) {
    REG32(base + 0x128) = channels;
    REG32(base + 0x11c) = 0x80000000u;
}
static inline uint32_t axi_gpio_irq_seen(uintptr_t base) {
    const uint32_t which = REG32(base + 0x120);
    REG32(base + 0x120) = which;
    return which;
}

#endif
