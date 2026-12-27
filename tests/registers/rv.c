// A blinking board (tests/drive/registers.py), for QEMU's sifive_e: its LED
// is a GPIO, and software last reset it (the register that says so is made
// up, in RAM: QEMU's machine has none).
#include "rv.h"

extern u32 _estack; volatile u32 turns;
#define LED_PIN 5

static void wait(u32 n) {
    for (volatile u32 i = 0; i < n; ++i) {
    }
}

int main(void) {
    RCU_RSTSCK = RCU_RSTSCK_SWRSTF;
    GPIO_REG(GPIO_OUTPUT_EN) = 1u << LED_PIN;
    for (;;) {
        GPIO_REG(GPIO_OUTPUT_VAL) ^= 1u << LED_PIN;
        wait(20000), ++turns;
    }
}

__attribute__((naked, section(".start"))) void _start(void) { __asm volatile("la sp, _estack; j main"); }
