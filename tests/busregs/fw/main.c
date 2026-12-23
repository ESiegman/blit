#include "timer_regs.h"

static void start(uint32_t base, uint32_t cycles) {
    REG32(base + TIMER_LOAD_OFFSET) = cycles;
    REG32(base + TIMER_CTRL_OFFSET) = TIMER_CTRL_EN | TIMER_CTRL_IRQ_EN;
}

void timer_isr(void) {
    TIMER0_STATUS = 1;
}

int main(void) {
    start(TIMER0_BASE, 1000);
    TIMER0_CTRL |= TIMER_CTRL_EN;
    while (REG32(TIMER1_BASE + TIMER_VALUE_OFFSET)) {}
    return 0;
}
