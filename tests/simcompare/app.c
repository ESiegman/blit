// A program compared on two machines (tests/simcompare_runs.py), for QEMU's
// mps2-an385 (Arm) and sifive_e (RISC-V): it sets up a peripheral, counts,
// and takes an interrupt or a trap, always at the same instruction: what the
// two hold at a point is the same however long the stops before it took.
typedef unsigned int u32;
#define REG(address) (*(volatile u32*)(address))

volatile u32 count, ticks;
extern u32 _estack, _sbss, _ebss;

__attribute__((noinline)) void step(u32 n) {
    count += n;
#ifdef __arm__
    REG(0x40028000) = n & 3;  // (FPGAIO's LED0)
#else
    REG(0x1001200C) = n << 5;  // (GPIO0's OUTPUT_VAL)
#endif
}

void never(void) { count = 0; }

#ifdef __arm__
void reset(void);
void TIMER0_Handler(void) {
    REG(0x40000000) = 0;  // TIMER0->CTRL: off until the next is wanted
    REG(0x4000000C) = 1;  // (INTSTATUS: cleared)
    ++ticks;
}
void hang(void) {
    for (;;) {
    }
}
__attribute__((section(".vectors"), used)) void (*const vectors[16 + 9])(void) = {
    (void (*)(void)) & _estack, reset, hang, hang, hang, hang, hang, 0, 0, 0, 0, hang, hang, 0, hang, hang, [16 + 8] = TIMER0_Handler,
};
static void set_up(void) {
    REG(0x40004008) = 3;                // UART0->CTRL: both ways
    REG(0x40000008) = 200000;           // TIMER0->RELOAD
    __asm volatile("cpsid i");
    REG(0xE000E408) = 0x60;             // its priority, 3 of 7
    REG(0xE000E100) = 1u << 8;          // and it, enabled
}
static void wait_for_it(void) {
    REG(0x40000004) = 200000;           // TIMER0->VALUE
    REG(0x40000000) = 1u | 1u << 3;     // on, with its interrupt
    __asm volatile("wfi; cpsie i; isb; cpsid i");
}
#else
__attribute__((aligned(4), interrupt)) void trap(void) {
    u32 at;
    __asm volatile("csrr %0, mepc; addi %0, %0, 4; csrw mepc, %0" : "=&r"(at));
    ++ticks;
}
static void set_up(void) {
    REG(0x10012008) = 1u << 5;  // GPIO0's OUTPUT_EN
    __asm volatile("csrw mtvec, %0" : : "r"(trap));
}
static void wait_for_it(void) { __asm volatile(".option push; .option norvc; ecall; .option pop"); }
#endif

int main(void) {
    set_up();
    for (u32 n = 1;; ++n) {
        step(n);
        const u32 was = ticks;
        while (ticks == was) wait_for_it();
    }
}

#ifdef __arm__
void reset(void) {
    for (u32* p = &_sbss; p < &_ebss; ++p) *p = 0;
    main();
}
#else
__attribute__((naked, section(".start"))) void _start(void) { __asm volatile("la sp, _estack; j main"); }
#endif
