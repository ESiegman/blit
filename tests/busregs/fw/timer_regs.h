// The timers' registers, as the firmware names them.
#pragma once
#include <stdint.h>

#define TIMER0_BASE 0x40000000u
#define TIMER1_BASE 0x40001000u

#define TIMER_CTRL_OFFSET 0x0
#define TIMER_LOAD_OFFSET 0x4
#define TIMER_VALUE_OFFSET 0x8
#define TIMER_STATUS_OFFSET 0xc

#define TIMER_CTRL_EN (1u << 0)
#define TIMER_CTRL_IRQ_EN (1u << 1)

#define REG32(addr) (*(volatile uint32_t *)(addr))
#define TIMER0_CTRL REG32(TIMER0_BASE + TIMER_CTRL_OFFSET)
#define TIMER0_STATUS REG32(TIMER0_BASE + TIMER_STATUS_OFFSET)
