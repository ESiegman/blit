#ifndef CADENCE_UART_H
#define CADENCE_UART_H
/* The UART of a Zynq's processor system (UG585 chapter 19, UG1085 chapter
   21), at 115200 8N1. */
#include "../board.h"

static inline void cadence_uart_start(uintptr_t base, uint32_t hz) {
    /* (Of the dividers it can have, the pair nearest to the speed.) */
    uint32_t best = ~0u, generator = 1, divider = 4;
    for (uint32_t d = 4; d < 256; ++d) {
        const uint32_t g = (hz + 115200 * (d + 1) / 2) / (115200 * (d + 1));
        if (g < 1 || g > 65535) continue;
        const uint32_t got = hz / (g * (d + 1)), off = got > 115200 ? got - 115200 : 115200 - got;
        if (off < best) best = off, generator = g, divider = d;
    }
    REG32(base + 0x00) = 0x28;
    REG32(base + 0x0c) = 0x1fff;
    REG32(base + 0x04) = 0x20;
    REG32(base + 0x18) = generator;
    REG32(base + 0x34) = divider;
    REG32(base + 0x00) = 0x17;
}
static inline void cadence_uart_putc(uintptr_t base, char c) {
    while (REG32(base + 0x2c) & 0x10) {
    }
    REG32(base + 0x30) = (unsigned char)c;
}
static inline int cadence_uart_getc(uintptr_t base) { return REG32(base + 0x2c) & 2 ? -1 : (int)(REG32(base + 0x30) & 0xff); }

#endif
