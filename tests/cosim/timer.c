/* A driver as it is built for the chip: nothing here knows of a
 * simulation, or of which bus the timer is on. */
#include "timer.h"

volatile uint32_t timer_fired;

void timer_start(uint32_t ticks, int irq) {
    TIMER->LOAD = ticks;
    TIMER->CTRL = TIMER_CTRL_EN;
    if (irq) TIMER->CTRL |= TIMER_CTRL_IRQ;
}

int timer_poll(void) {
    if (!(TIMER->STATUS & TIMER_STATUS_DONE)) return 0;
    TIMER->STATUS = TIMER_STATUS_DONE;
    return 1;
}

void timer_isr(void) {
    TIMER->STATUS = TIMER_STATUS_DONE;
    timer_fired++;
}
