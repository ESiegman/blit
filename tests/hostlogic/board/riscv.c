/* A SiFive FE310 (HiFive1), as QEMU's sifive_e has it. */
#include "board.h"

#define REG(a) (*(volatile uint32_t*)(a))
#define UART0 0x10013000u
#define MTIME_HZ 32768

__asm__(
    ".section .vectors, \"ax\"\n"
    ".globl start\n"
    "start:\n"
    "    .option push\n"
    "    .option norelax\n"
    "    la gp, __global_pointer$\n"
    "    .option pop\n"
    "    la sp, stack_top\n"
    "    j reset\n"
    ".text\n");

extern uint32_t data_from[], data_at[], data_end[], bss_at[], bss_end[];
int main(void);

__attribute__((used)) void reset(void) {
    uint32_t *to = data_at, *from = data_from;
    while (to < data_end) *to++ = *from++;
    for (to = bss_at; to < bss_end;) *to++ = 0;
    main();
    for (;;) {}
}

void board_start(void) {
    REG(0x10012038) |= 3u << 16; /* (pins 16 and 17 are the UART's) */
    REG(0x1001203C) &= ~(3u << 16);
    REG(UART0 + 0x18) = 138; /* 115200 from 16 MHz */
    REG(UART0 + 0x08) = 1, REG(UART0 + 0x0C) = 1;
}
uint32_t board_ms(void) {
    uint32_t high, low;
    do high = REG(0x0200BFFC), low = REG(0x0200BFF8);
    while (high != REG(0x0200BFFC));
    return (uint32_t)(((uint64_t)high << 32 | low) * 1000 / MTIME_HZ);
}
int uart_get(void) {
    const uint32_t v = REG(UART0 + 4);
    return v >> 31 ? -1 : (int)(v & 255);
}
void uart_put(uint8_t byte) {
    while (REG(UART0) >> 31) {}
    REG(UART0) = byte;
}
