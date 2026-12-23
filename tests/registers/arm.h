// The board's registers as a vendor's header has them (tests/drive/registers.py):
// structs at their bases (CMSIS's way), one more by its address.
typedef unsigned int u32;
typedef unsigned char u8;

typedef struct {
    volatile u32 CTRL, VALUE, RELOAD, INTSTATUS;
} TIMER_TypeDef;
typedef struct {
    volatile u32 DATA, STATE, CTRL;
} UART_TypeDef;
typedef struct {
    volatile u32 CR, UNUSED[28], CSR;
} RCC_TypeDef;

#define TIMER0 ((TIMER_TypeDef*)0x40000000)
#define UART0 ((UART_TypeDef*)0x40004000)
#define RCC ((RCC_TypeDef*)0x20100000)

#define TIMER_CTRL_EN (1u << 0)
#define TIMER_CTRL_IRQEN (1u << 3)
#define RCC_CSR_PINRSTF (1u << 26)
#define RCC_CSR_IWDGRSTF (1u << 29)

#define FPGAIO_BASE 0x40028000u
#define BOARD_LEDS (*(volatile u32*)(FPGAIO_BASE + 0x00u))
