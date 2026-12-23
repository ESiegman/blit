// The PWM's registers, written by hand.
#pragma once
#include <stdint.h>

#define PWM_BASE 0x40002000u

#define PWM_CTRL_OFFSET     0x00
#define PWM_PERIOD_OFFSET   0x04
#define PWM_DUTY_OFFSET     0x08
#define PWM_COUNT_OFFSET    0x0c
#define PWM_STATUS_OFFSET   0x10
#define PWM_IRQ_SET_OFFSET  0x14
#define PWM_TRIGGER_OFFSET  0x18
#define PWM_PERIODS_OFFSET  0x1c
#define PWM_ID_OFFSET       (PWM_PERIODS_OFFSET + 4)

#define PWM_CTRL_EN         (1u << 0)
#define PWM_CTRL_INVERT     (1u << 1)
#define PWM_CTRL_DIV_SHIFT  8
#define PWM_CTRL_DIV_MASK   (0xffu << PWM_CTRL_DIV_SHIFT)
#define PWM_CTRL_DIV_WIDTH  8
#define PWM_CTRL_RESET      0x1000
#define PWM_PERIOD_RESET    1000
#define PWM_DUTY_RESET      500
#define PWM_ID_RESET        0x50574d31

enum { PWM_STATUS_WRAP_BIT, PWM_STATUS_OVER_BIT };

typedef struct {
    volatile uint32_t CTRL;
    volatile uint32_t PERIOD;
    volatile uint32_t DUTY;
    const volatile uint32_t COUNT;
    volatile uint32_t STATUS;
    union {
        volatile uint32_t IRQ_SET;
        struct {
            uint32_t WRAP : 1;
            uint32_t OVER : 1;
        } IRQ_SET_b;
    };
    volatile uint32_t TRIGGER;
    const volatile uint32_t PERIODS;
    const volatile uint32_t ID;
} pwm_regs_t;

#define PWM ((pwm_regs_t *)PWM_BASE)
#define REG32(address) (*(volatile uint32_t *)(address))
