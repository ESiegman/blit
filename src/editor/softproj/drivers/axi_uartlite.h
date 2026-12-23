#ifndef AXI_UARTLITE_H
#define AXI_UARTLITE_H
/* AMD's AXI UART Lite (PG142), and the UART in a MicroBlaze's debug module:
   its speed is the design's. */
#include "../board.h"

static inline void axi_uartlite_start(uintptr_t base) { REG32(base + 0xc) = 3; /* both FIFOs emptied, no interrupt */ }
static inline void axi_uartlite_putc(uintptr_t base, char c) {
    while (REG32(base + 8) & 8) {
    }
    REG32(base + 4) = (unsigned char)c;
}
static inline int axi_uartlite_getc(uintptr_t base) { return REG32(base + 8) & 1 ? (int)(REG32(base) & 0xff) : -1; }

#endif
