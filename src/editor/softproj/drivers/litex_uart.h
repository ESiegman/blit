#ifndef LITEX_UART_H
#define LITEX_UART_H
/* LiteX's UART, by its registers' addresses: its speed is the design's. */
#include "../board.h"

static inline void litex_uart_putc(uintptr_t rxtx, uintptr_t txfull, char c) {
    while (REG32(txfull) & 1) {
    }
    REG32(rxtx) = (unsigned char)c;
}
static inline int litex_uart_getc(uintptr_t rxtx, uintptr_t rxempty, uintptr_t ev_pending) {
    if (REG32(rxempty) & 1) return -1;
    const int c = (int)(REG32(rxtx) & 0xff);
    REG32(ev_pending) = 2; /* (which lets the next one come) */
    return c;
}

#endif
