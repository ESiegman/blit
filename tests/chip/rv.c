// A RISC-V board whose interrupts, PMP and DMA list are set up (tests/drive/
// chip.py), for QEMU's sifive_e: an E31. The GDMA and its registers are
// made up, in RAM: the firmware takes the DMA's part.
typedef unsigned int u32;

#define REG(a) (*(volatile u32*)(a))
#define PLIC 0x0C000000
#define DMA_OUT_LINK REG(0x80002000)  // (channel 0 of the SVD's DMA)
#define DMA_OUT_DSCR REG(0x80002010)
#define OWN (1u << 31)
#define EOF (1u << 30)
#define csrw(name, v) __asm volatile("csrw " #name ", %0" ::"r"(v))

struct desc {
    volatile u32 status, buffer, next;
};
struct desc tx_list[3], spare[2];
unsigned char tx_buf[3][32];

static void irq(u32 n, u32 priority) {
    REG(PLIC + 4 * n) = priority;
    REG(PLIC + 0x2000 + n / 32 * 4) |= 1u << (n % 32);
}

static void wait(u32 n) {
    for (volatile u32 i = 0; i < n; ++i) {
    }
}

int main(void) {
    irq(3, 5);   // UART0
    irq(4, 2);   // UART1
    irq(8, 5);   // GPIO0
    irq(40, 7);  // PWM0
    irq(52, 1);  // I2C0
    irq(6, 0);   // SPI1: enabled, but never taken
    REG(PLIC + 0x200000) = 1;
    csrw(mie, 1u << 11);

    csrw(pmpaddr0, 0x20400000 >> 2);              // up to there, nothing: the first region is empty of rights
    csrw(pmpaddr1, 0x20800000 >> 2);              // code, to here
    csrw(pmpaddr2, 0x80000000 >> 2 | 0x7FF);      // 16 KB of RAM
    csrw(pmpaddr3, 0x80000000 >> 2 | 0x1F);       // its first 256 bytes, decided by the region before
    csrw(pmpaddr4, 0x10013000 >> 2 | 0x1FF);      // UART0's 4 KB
    csrw(pmpaddr5, 0x80003F00 >> 2);              // four bytes
    csrw(pmpcfg0, 0x991B0D08);  // 3: NAPOT, read, locked; 2: NAPOT, read and written; 1: TOR, read and run; 0: TOR, nothing
    csrw(pmpcfg1, 0x0000101B);  // 5: NA4, nothing; 4: NAPOT, read and written

    for (u32 i = 0; i < 3; ++i) {
        tx_list[i].status = (i ? OWN : 0) | (i == 2 ? EOF : 0) | (20 + i) << 12 | 32;
        tx_list[i].buffer = (u32)tx_buf[i];
        tx_list[i].next = i < 2 ? (u32)&tx_list[i + 1] : 0;
    }
    spare[0].status = OWN | 32, spare[0].buffer = (u32)tx_buf[0], spare[0].next = (u32)&spare[1];
    spare[1].status = 32, spare[1].buffer = (u32)tx_buf[1], spare[1].next = (u32)&spare[0];
    DMA_OUT_DSCR = (u32)&tx_list[1];
    DMA_OUT_LINK = ((u32)&tx_list[0] & 0xFFFFF) | 1u << 21;
    for (;;) {
        wait(400000);
        tx_list[1].status ^= OWN;
    }
}

__attribute__((naked, section(".start"))) void _start(void) { __asm volatile("la sp, _estack; j main"); }
