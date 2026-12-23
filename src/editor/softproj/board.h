#ifndef BOARD_H
#define BOARD_H
/* What the board can do, whichever processor and peripherals it has. The
   hardware's own addresses, interrupts and registers are in platform.h. */
#include <stddef.h>
#if __has_include(<stdint.h>)
#include <stdint.h>
#else /* (a GCC packaged with no C library has none) */
typedef __INT8_TYPE__ int8_t;
typedef __INT16_TYPE__ int16_t;
typedef __INT32_TYPE__ int32_t;
typedef __INT64_TYPE__ int64_t;
typedef __UINT8_TYPE__ uint8_t;
typedef __UINT16_TYPE__ uint16_t;
typedef __UINT32_TYPE__ uint32_t;
typedef __UINT64_TYPE__ uint64_t;
typedef __INTPTR_TYPE__ intptr_t;
typedef __UINTPTR_TYPE__ uintptr_t;
#endif

#include "platform.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A register, by its address in platform.h: REG32(AXI_GPIO_0_BASE + 4) = 0. */
#define REG32(address) (*(volatile uint32_t *)(uintptr_t)(address))

/* The first UART. console_getc() is -1 while nothing has come. */
void console_putc(char c);
int console_getc(void);
/* printf's %c %s %d %i %u %x %p and %%, with l, ll, z, 0 and a width. */
void print(const char *format, ...) __attribute__((format(printf, 1, 2)));

/* A clock counted by a timer, from 0 at the start. A 32-bit timer goes round
   (every 43 s at 100 MHz): it is right as long as it is read that often. */
uint64_t micros(void);
uint32_t millis(void);
void delay_us(uint32_t us);
void delay_ms(uint32_t ms);

/* The first outputs (LEDs) and inputs (switches, buttons) of the design, a bit each. */
void outputs(uint32_t bits);
uint32_t inputs(void);

/* `handler` called, with `arg`, at each interrupt `number` (AXI_GPIO_0_IRQ):
   0, or -1 if there is no such interrupt here. What sent it must be told so
   in the handler, at the peripheral. */
int irq_on(int number, void (*handler)(void *arg), void *arg);

/* A fault, or an interrupt nobody handles: said on the console, and the
   program stops. Write one of your own to do something else. */
void board_fault(const char *what, uintptr_t pc, uintptr_t address);

#ifdef __cplusplus
}
#endif
#endif
