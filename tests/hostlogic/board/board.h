/* What differs between the two boards (arm.c, riscv.c). */
#include <stdint.h>
void board_start(void);
uint32_t board_ms(void);
int uart_get(void);
void uart_put(uint8_t byte);
