#include "pwm.h"

static void mmio_write32(uintptr_t address, uint32_t value) { *(volatile uint32_t *)address = value; }

static int pwm_start(uint32_t period, uint32_t duty) {
    if (PWM->ID != PWM_ID_RESET) return -1;
    PWM->PERIOD = period;
    PWM->DUTY = duty;
    PWM->CTRL = (PWM->CTRL & ~PWM_CTRL_DIV_MASK) | 4u << PWM_CTRL_DIV_SHIFT;
    PWM->CTRL |= PWM_CTRL_EN;
    mmio_write32(PWM_BASE + PWM_TRIGGER_OFFSET, 0xa5);
    return 0;
}

void pwm_isr(void) {
    const uint32_t status = REG32(PWM_BASE + PWM_STATUS_OFFSET);
    REG32(PWM_BASE + PWM_STATUS_OFFSET) = status;
}

int main(void) {
    pwm_start(2000, 1000);
    PWM->IRQ_SET = 1u << PWM_STATUS_WRAP_BIT;
    while (PWM->COUNT < 10 || REG32(PWM_BASE + PWM_PERIODS_OFFSET) == 0) {}
    return 0;
}
