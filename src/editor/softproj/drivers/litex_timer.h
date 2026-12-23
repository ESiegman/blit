#ifndef LITEX_TIMER_H
#define LITEX_TIMER_H
/* LiteX's timer, by its registers' addresses: counting down for ever, as
   the board's clock. */
#include "../board.h"

static inline void litex_timer_start(uintptr_t en, uintptr_t load, uintptr_t reload) {
    REG32(en) = 0;
    REG32(load) = 0xffffffffu;
    REG32(reload) = 0xffffffffu;
    REG32(en) = 1;
}
static inline uint32_t litex_timer_now(uintptr_t update_value, uintptr_t value) {
    REG32(update_value) = 1;
    return ~REG32(value);
}

#endif
