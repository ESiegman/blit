/* The board script tests' second program: a thermometer (a TMP108, or the
 * LM75 kind) read over I2C again and again, on an STM32L475 (Renode) and on
 * an LM3S6965 (QEMU, which has an I2C controller there). It says a
 * temperature that is new, a thermometer that does not answer, a bus that
 * stays busy, and, on the STM32, what the register that names the humidity
 * sensor holds. */
typedef __UINT32_TYPE__ uint32_t;
typedef __UINTPTR_TYPE__ uintptr_t;
#define REG(a) (*(volatile uint32_t*)(uintptr_t)(a))
#define THERMOMETER 0x48
#define HUMIDITY 0x5f

#ifdef STM32
/* RM0351: USART1 on PA9, I2C1 on PB6 and PB7. */
#define UART 0x40013800u
#define I2C 0x40005400u
static void init(void) {
    REG(0x4002104c) |= 3;
    REG(0x40021060) |= 1u << 14;
    REG(0x40021058) |= 1u << 21;
    REG(0x48000000) = (REG(0x48000000) & ~0x000c0000u) | 0x00080000u;
    REG(0x48000024) = (REG(0x48000024) & ~0x000000f0u) | 0x00000070u;
    REG(UART + 0x0c) = 694, REG(UART) = 9;
    REG(I2C + 0x10) = 0x10909cec, REG(I2C) = 1;
}
static void put(int c) {
    while (!(REG(UART + 0x1c) & 0x80)) {}
    REG(UART + 0x28) = (uint32_t)c;
}
static int busy(void) { return REG(I2C + 0x18) >> 15 & 1; }
/* Waits for one of the flags of ISR, or a NACK: 0. */
static int flag(uint32_t which) {
    for (int i = 0; i < 100000; ++i) {
        const uint32_t s = REG(I2C + 0x18);
        if (s & 0x10) return REG(I2C + 0x1c) = 0x30, 0;
        if (s & which) return 1;
    }
    return 0;
}
static int set(uint32_t device, uint32_t reg, uint32_t value) {
    REG(I2C + 4) = device << 1 | 2u << 16 | 1u << 25 | 1u << 13;
    if (!flag(2)) return 0;
    REG(I2C + 0x28) = reg;
    if (!flag(2)) return 0;
    REG(I2C + 0x28) = value;
    flag(0x20);
    REG(I2C + 0x1c) = 0x20;
    return 1;
}
static int get(uint32_t device, uint32_t reg, unsigned char* to, uint32_t count) {
    REG(I2C + 4) = device << 1 | 1u << 16 | 1u << 13;
    if (!flag(2)) return 0;
    REG(I2C + 0x28) = reg;
    if (!flag(0x40)) return 0;
    REG(I2C + 4) = device << 1 | count << 16 | 1u << 25 | 1u << 13 | 1u << 10;
    for (uint32_t i = 0; i < count; ++i) {
        if (!flag(4)) return 0;
        to[i] = (unsigned char)REG(I2C + 0x24);
    }
    flag(0x20);
    REG(I2C + 0x1c) = 0x20;
    return 1;
}
#else
/* The LM3S6965's UART0 (a PL011) and I2C1. */
#define UART 0x4000c000u
#define I2C 0x40021000u
static void init(void) {
    REG(0x400fe104) |= 1u | 1u << 14;
    REG(UART + 0x30) = 0x301;
    REG(I2C + 0x20) = 0x10, REG(I2C + 0x0c) = 9;
}
static void put(int c) {
    while (REG(UART + 0x18) & 0x20) {}
    REG(UART) = (uint32_t)c;
}
static int busy(void) { return 0; }
static int go(uint32_t how) {
    REG(I2C + 4) = how;
    while (REG(I2C + 4) & 1) {}
    return !(REG(I2C + 4) & 2);
}
static int set(uint32_t device, uint32_t reg, uint32_t value) {
    REG(I2C) = device << 1, REG(I2C + 8) = reg;
    if (!go(3)) return 0;
    REG(I2C + 8) = value;
    return go(5);
}
static int get(uint32_t device, uint32_t reg, unsigned char* to, uint32_t count) {
    REG(I2C) = device << 1, REG(I2C + 8) = reg;
    if (!go(7)) return 0; /* (QEMU's has no repeated start) */
    REG(I2C) = device << 1 | 1;
    for (uint32_t i = 0; i < count; ++i) {
        if (!go((i ? 1u : 3u) | (i + 1 < count ? 8u : 4u))) return 0;
        to[i] = (unsigned char)REG(I2C + 8);
    }
    return 1;
}
#endif

static void say(const char* s) {
    while (*s) put(*s++);
}
static void number(uint32_t v) {
    if (v > 9) number(v / 10);
    put('0' + (int)(v % 10));
}

__attribute__((used, noreturn)) void start(void) {
    int last = -1000, silent = 0, stuck = 0, named = -1;
    init();
    say("thermometer\r\n");
    set(THERMOMETER, 1, 0x21), set(THERMOMETER, 1, 0x62); /* (stopped, then as often as it can) */
    for (;;) {
        for (volatile int i = 0; i < 2000; ++i) {}
        const int now = busy();
        if (now != stuck) say(now ? "bus stuck\r\n" : "bus free\r\n");
        stuck = now;
        if (now) continue;
        unsigned char b[2] = {0, 0};
        const int there = get(THERMOMETER, 0, b, 2);
        if (there == silent) say(there ? "thermometer answers\r\n" : "thermometer silent\r\n");
        silent = !there;
        const int degrees = (signed char)b[0];
        if (there && degrees != last) {
            last = degrees;
            say("temperature "), say(degrees < 0 ? "-" : ""), number((uint32_t)(degrees < 0 ? -degrees : degrees)), say("\r\n");
        }
#ifdef STM32
        if (get(HUMIDITY, 0x0f, b, 1) && b[0] != named) named = b[0], say("humidity sensor "), number(b[0]), say("\r\n");
#endif
        (void)named;
    }
}

__attribute__((section(".first"), used)) static void* const vectors[] = {(void*)0x20008000, (void*)start, (void*)start, (void*)start};
