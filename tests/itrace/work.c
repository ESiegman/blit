// What the instruction trace tests run (tests/itrace_test.cpp,
// tests/drive/itrace.py): steps called through a table, a recursion, a
// loop, a switch, and a call into a handler and back. README.md says how
// arm.s and rv.s are made of it.
#ifdef __riscv
#define ASK() __asm volatile("ecall")
#else
#define ASK() __asm volatile("svc 0")
#endif

int samples[6];
volatile int asked;

__attribute__((noinline)) static int scale(int x) { return x * 3; }

__attribute__((noinline)) static int limit(int x) {
    if (x > 20)
        return 20;
    if (x < -20)
        return -20;
    return x;
}

__attribute__((noinline)) static int fold(int n) {
    if (n < 2)
        return n;
    return fold(n - 1) + fold(n - 2);
}

__attribute__((noinline)) static int kind(int x) {
    switch (x & 7) {
    case 0: return 3;
    case 1: return 14;
    case 2: return 15;
    case 3: return 92;
    case 4: return 65;
    case 5: return 35;
    default: break;
    }
    if (x > 1000)
        return -1;
    return 0;
}

static int (*const steps[])(int) = {scale, limit, fold, kind};

#ifdef __riscv
__attribute__((interrupt, aligned(4))) void handler(void) {
    ++asked;
    __asm volatile("csrr t0, mepc; addi t0, t0, 4; csrw mepc, t0" ::: "t0");
}
#else
void handler(void) {
    ++asked;
}
#endif

int work(void) {
    int sum = 0;
    for (int i = 0; i < 4; ++i) {
        samples[i] = steps[i](4 + i);
        sum += samples[i];
    }
    ASK();
    return sum + asked;
}

void fill(void);  // (unit.c)
extern unsigned _estack;

int main(void) {
    samples[5] = work();
    fill();
    for (;;)
        ++asked;  // (stopped here)
}

#ifdef __riscv
__attribute__((naked, section(".start"))) void _start(void) { __asm volatile("la sp, _estack; la t0, handler; csrw mtvec, t0; j main"); }
#else
void reset(void) { main(); }
__attribute__((section(".vectors"), used)) void (*const vectors[16])(void) = {(void (*)(void)) & _estack, reset, [11] = handler};
#endif
