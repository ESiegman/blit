#include <stdio.h>

#include "timer.h"

int main(void) {
    int polls = 0;
    TIMER->SCRATCH[2] = 0xab;
    TIMER->SCRATCH[1] = 0xcd;
    printf("scratch %08x byte %02x\n", *(volatile uint32_t*)(TIMER_BASE + 0x10), TIMER->SCRATCH[2]);
    timer_start(20, 0);
    while (!timer_poll()) polls++;
    printf("polled %s\n", polls ? "until done" : "once");
    timer_start(500, 1);
    while (!timer_fired) {
    }
    printf("interrupts %u, value %u, ctrl %u\n", timer_fired, TIMER->VALUE, TIMER->CTRL);
    return 0;
}
