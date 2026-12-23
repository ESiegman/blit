#ifndef TIMER_H
#define TIMER_H
#include <stdint.h>

#define TIMER_BASE 0x40000000u
typedef struct {
    volatile uint32_t CTRL, LOAD;
    volatile const uint32_t VALUE;
    volatile uint32_t STATUS;
    volatile uint8_t SCRATCH[4];
} timer_regs;
#define TIMER ((timer_regs*)TIMER_BASE)
#define TIMER_CTRL_EN (1u << 0)
#define TIMER_CTRL_IRQ (1u << 1)
#define TIMER_STATUS_DONE (1u << 0)

void timer_start(uint32_t ticks, int irq);
int timer_poll(void);
void timer_isr(void);
extern volatile uint32_t timer_fired;
#endif
