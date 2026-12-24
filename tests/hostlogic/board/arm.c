/* A Stellaris LM3S6965 (Cortex-M3), as QEMU's lm3s6965evb has it. */
#include "board.h"

#define REG(a) (*(volatile uint32_t*)(a))
#define UART0 0x4000C000u

extern uint32_t data_from[], data_at[], data_end[], bss_at[], bss_end[], stack_top[];
int main(void);

static volatile uint32_t ms;

void reset(void) {
    uint32_t *to = data_at, *from = data_from;
    while (to < data_end) *to++ = *from++;
    for (to = bss_at; to < bss_end;) *to++ = 0;
    main();
    for (;;) {}
}
static void tick(void) { ++ms; }
static void stuck(void) {
    for (;;) {}
}
__attribute__((section(".vectors"), used)) static void (*const vectors[16])(void) = {
    (void (*)(void))stack_top, reset, stuck, stuck, stuck, stuck, stuck, 0, 0, 0, 0, stuck, stuck, 0, stuck, tick};

void board_start(void) {
    REG(0x400FE104) |= 1; /* (UART0's clock) */
    REG(UART0 + 0x24) = 6, REG(UART0 + 0x28) = 33; /* 115200 from 12 MHz */
    REG(UART0 + 0x2C) = 0x70;
    REG(UART0 + 0x30) = 0x301;
    REG(0xE000E014) = 12000 - 1, REG(0xE000E018) = 0, REG(0xE000E010) = 7;
}
uint32_t board_ms(void) { return ms; }
int uart_get(void) { return REG(UART0 + 0x18) & 0x10 ? -1 : (int)(REG(UART0) & 255); }
void uart_put(uint8_t byte) {
    while (REG(UART0 + 0x18) & 0x20) {}
    REG(UART0) = byte;
}
