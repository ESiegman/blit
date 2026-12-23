#ifndef AXI_UART16550_H
#define AXI_UART16550_H
/* AMD's AXI UART 16550 (PG143), at 115200 8N1. */
#include "../board.h"

static inline void axi_uart16550_start(uintptr_t base, uint32_t hz) {
    const uint32_t divisor = (hz + 8 * 115200) / (16 * 115200);
    REG32(base + 0x100c) = 0x80;
    REG32(base + 0x1000) = divisor & 0xff;
    REG32(base + 0x1004) = divisor >> 8;
    REG32(base + 0x100c) = 0x03;
    REG32(base + 0x1004) = 0;
    REG32(base + 0x1008) = 0x07;
}
static inline void axi_uart16550_putc(uintptr_t base, char c) {
    while (!(REG32(base + 0x1014) & 0x20)) {
    }
    REG32(base + 0x1000) = (unsigned char)c;
}
static inline int axi_uart16550_getc(uintptr_t base) { return REG32(base + 0x1014) & 1 ? (int)(REG32(base + 0x1000) & 0xff) : -1; }

#endif
