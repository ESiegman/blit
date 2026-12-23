// A blinking board (tests/drive/registers.py), for QEMU's mps2-an385: its
// timer runs, its two LEDs count, and it was last reset by its watchdog (the
// register that says so is made up, in RAM: QEMU's machine has none).
#include "arm.h"

extern u32 _estack, _sbss, _ebss;
void reset(void);
__attribute__((section(".vectors"), used)) void (*const vectors[])(void) = {(void (*)(void)) & _estack, reset};

volatile u8 rx_buf[64];
volatile u32 last_tick;

static void wait(u32 n) {
    for (volatile u32 i = 0; i < n; ++i) {
    }
}

int main(void) {
    RCC->CSR = RCC_CSR_IWDGRSTF | RCC_CSR_PINRSTF;
    TIMER0->RELOAD = 0xFFFFFF00;
    TIMER0->CTRL = TIMER_CTRL_EN;  // (not UART0->CTRL)
    for (u32 n = 1;; ++n) {
        BOARD_LEDS = n & 3;
        rx_buf[n & 63] = (u8)n;
        last_tick = TIMER0->VALUE;
        if (UART0->STATE & 2) rx_buf[0] = (u8)UART0->DATA;
        wait(20000);
    }
}

void reset(void) {
    for (u32* p = &_sbss; p < &_ebss; ++p) *p = 0;
    main();
}
