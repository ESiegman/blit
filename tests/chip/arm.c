// An Arm board whose interrupts, MPU and DMA ring are set up (tests/drive/
// chip.py), for QEMU's mps2-an385: a Cortex-M3. The Ethernet DMA and its
// registers are made up, in RAM: the firmware takes the DMA's part.
typedef unsigned int u32;

#define REG(a) (*(volatile u32*)(a))
#define AIRCR REG(0xE000ED0C)
#define SHPR2 REG(0xE000ED1C)
#define SHPR3 REG(0xE000ED20)
#define SHCSR REG(0xE000ED24)
#define MPU_CTRL REG(0xE000ED94)
#define MPU_RNR REG(0xE000ED98)
#define MPU_RBAR REG(0xE000ED9C)
#define MPU_RASR REG(0xE000EDA0)
#define ETH_DMABMR REG(0x20100000)
#define ETH_DMARDLAR REG(0x2010000C)
#define ETH_DMACHRDR REG(0x2010004C)
#define OWN (1u << 31)

extern u32 _estack, _sbss, _ebss;
void reset(void);
static void never(void) {
    for (;;) {
    }
}
__attribute__((section(".vectors"), used)) void (*const vectors[48])(void) = {(void (*)(void)) & _estack, reset, never, never, never, never, never};

struct desc {
    volatile u32 status, control, buffer, next;
};
struct desc rx_ring[6] __attribute__((aligned(16)));
unsigned char rx_buf[6][64];

static void irq(u32 n, u32 priority) {  // (the chip has the top three bits of each)
    REG(0xE000E400 + n / 4 * 4) = (REG(0xE000E400 + n / 4 * 4) & ~(0xFFu << (n % 4 * 8))) | priority << 5 << (n % 4 * 8);
    REG(0xE000E100 + n / 32 * 4) = 1u << (n % 32);
}

static void region(u32 n, u32 base, u32 attributes) {
    MPU_RNR = n;
    MPU_RBAR = base;
    MPU_RASR = attributes | 1;
}

static void wait(u32 n) {
    for (volatile u32 i = 0; i < n; ++i) {
    }
}

int main(void) {
    AIRCR = 0x05FA0000 | 5u << 8;  // two bits that preempt, one of order
    SHPR2 = 0xC0u << 24;           // SVCall 6
    SHPR3 = 0xE0E00000;            // PendSV and SysTick 7
    SHCSR |= 1u << 16;             // MemManage
    irq(8, 1);   // TIMER0
    irq(9, 1);   // TIMER1
    irq(0, 2);   // UART0_RX
    irq(1, 3);   // UART0_TX
    irq(13, 4);  // ETHERNET
    irq(5, 7);   // UART2_TX

    region(0, 0x00000000, 21u << 1 | 6u << 24 | 1u << 17);              // 4 MB of code: read only, run
    region(1, 0x20000000, 21u << 1 | 3u << 24 | 1u << 28 | 3u << 16);   // 4 MB of RAM: read and written by all, never run
    region(2, 0x20000000, 14u << 1 | 1u << 24 | 1u << 28 | 0xF0u << 8 | 3u << 16);  // its first 16 KB (of 32): privileged alone
    region(4, 0x40000000, 28u << 1 | 1u << 24 | 1u << 28 | 5u << 16);   // the peripherals: privileged alone
    region(5, 0x40004000, 11u << 1 | 3u << 24 | 1u << 28 | 5u << 16);   // but the UART: all
    region(6, 0x20001000, 7u << 1 | 5u << 24 | 1u << 28);               // 256 bytes that nothing writes
    region(7, 0x203F0000, 4u << 1 | 1u << 28);                          // the stack's guard: 32 bytes, nobody
    MPU_CTRL = 5;  // on, privileged code with the default map
    MPU_RNR = 3;

    for (u32 i = 0; i < 6; ++i) {
        rx_ring[i].status = i < 4 ? OWN : 0x00400300;  // (the last two hold a frame of 64 bytes each)
        rx_ring[i].control = 1u << 14 | 64;
        rx_ring[i].buffer = (u32)rx_buf[i];
        rx_ring[i].next = (u32)&rx_ring[(i + 1) % 6];
    }
    ETH_DMABMR = 0;
    ETH_DMACHRDR = (u32)&rx_ring[0];
    ETH_DMARDLAR = (u32)&rx_ring[0];
    for (u32 at = 0;; at = (at + 1) % 6) {
        wait(400000);  // the DMA fills one, the firmware gives one back
        rx_ring[at].status = 0x00400300;
        rx_ring[(at + 4) % 6].status = OWN;
        ETH_DMACHRDR = (u32)&rx_ring[(at + 1) % 6];
    }
}

void reset(void) {
    for (u32* p = &_sbss; p < &_ebss; ++p) *p = 0;
    main();
}
