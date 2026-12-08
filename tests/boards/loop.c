// A loop measured with DWT's cycle counter (tests/drive/boards.py's
// test_cycles_from_a_for_line): built at -O1, the for line has two places,
// the loop's start and its back edge, as in the H743 firmware this was
// found on.
typedef unsigned int u32;
extern u32 _estack, _sbss, _ebss;
void reset(void);
__attribute__((section(".vectors"), used)) void (*const vectors[])(void) = {(void (*)(void))&_estack, reset};

volatile u32 total;

__attribute__((noinline)) u32 measured(void) {
    const u32 t0 = total;
    for (int i = 0; i < 50; i++) {  // from here
        __asm volatile("nop\n nop\n nop\n nop");
    }
    const u32 t1 = total;  // to here
    return t1 - t0;
}

int main(void) {
    for (;;) total = measured();
}

void reset(void) {
    for (u32* p = &_sbss; p < &_ebss; ++p) *p = 0;
    main();
}
