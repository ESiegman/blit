/* The firmware of the board script tests, the same on an Arm and a RISC-V
 * board, with nothing under it. It says what it sees on its console: how it
 * started and whether its RAM was kept, a button pressed and let go, a
 * modem on the second serial port that answers "AT" or does not, and a
 * word in RAM that reads back other than it was written. */
typedef __UINT32_TYPE__ uint32_t;
typedef __UINTPTR_TYPE__ uintptr_t;
#define REG(a) (*(volatile uint32_t*)(uintptr_t)(a))

#ifdef __arm__
/* STM32L475 (RM0351): USART1 on PA9 and PA10, UART4 on PA0 and PA1, the button on PC13. */
#define CONSOLE 0x40013800u
#define MODEM 0x40004c00u
static void init(void) {
    REG(0x4002104c) |= 5;        /* RCC: GPIOA, GPIOC */
    REG(0x40021060) |= 1u << 14; /* USART1 */
    REG(0x40021058) |= 1u << 19; /* UART4 */
    REG(0x48000000) = (REG(0x48000000) & ~0x003c000fu) | 0x0028000au;
    REG(0x48000024) = (REG(0x48000024) & ~0x00000ff0u) | 0x00000770u;
    REG(0x48000020) = (REG(0x48000020) & ~0x000000ffu) | 0x00000088u;
    REG(0x48000800) &= ~(3u << 26);
    REG(CONSOLE + 0x0c) = 35, REG(CONSOLE) = 0xd;
    REG(MODEM + 0x0c) = 35, REG(MODEM) = 0xd;
}
static void put(uint32_t uart, int c) {
    while (!(REG(uart + 0x1c) & 0x80)) {}
    REG(uart + 0x28) = (uint32_t)c;
}
static int get(uint32_t uart) { return REG(uart + 0x1c) & 0x20 ? (int)(REG(uart + 0x24) & 0xff) : -1; }
static int pressed(void) { return !(REG(0x48000810) >> 13 & 1); }
#else
/* SiFive FE310-G002: UART0 on pins 16 and 17, UART1 on 23 and 18's other use, the button on 18. */
#define CONSOLE 0x10013000u
#define MODEM 0x10023000u
static void init(void) {
    REG(0x10012004) |= 1u << 18; /* GPIO: input_en */
    REG(0x10012038) |= 3u << 16; /* iof_en */
    REG(CONSOLE + 0x18) = 138, REG(CONSOLE + 8) = 1, REG(CONSOLE + 0xc) = 1;
    REG(MODEM + 0x18) = 138, REG(MODEM + 8) = 1, REG(MODEM + 0xc) = 1;
}
static void put(uint32_t uart, int c) {
    while (REG(uart) & 0x80000000u) {}
    REG(uart) = (uint32_t)c;
}
static int get(uint32_t uart) {
    const uint32_t v = REG(uart + 4);
    return v & 0x80000000u ? -1 : (int)(v & 0xff);
}
static int pressed(void) { return !(REG(0x10012000) >> 18 & 1); }
#endif

extern uint32_t data_start, data_end, data_from, bss_start, bss_end;

__attribute__((section(".noinit"))) volatile uint32_t kept; /* (what a restart leaves, and a brown-out does not) */
volatile uint32_t mode;                                     /* (a bit of it is stuck in the script) */

static void say(uint32_t uart, const char* s) {
    while (*s) put(uart, *s++);
}

/* One "AT", and whether "OK" came in the time given for it. */
static int modem_answers(int* was) {
    int ok = 0;
    while (get(MODEM) >= 0) {}
    say(MODEM, "AT\r");
    for (volatile int i = 0; i < 20000; ++i) {
        if (get(MODEM) == 'K') ok = 1;
        const int now = pressed();
        if (now != *was) say(CONSOLE, now ? "button pressed\r\n" : "button released\r\n");
        *was = now;
    }
    return ok;
}

static void run(void) {
    init();
    say(CONSOLE, kept == 0x600df00d ? "boot, memory kept\r\n" : "boot, memory lost\r\n");
    kept = 0x600df00d;
    int was = 0, lost = 0, there = 0, bad = 0;
    for (;;) {
        if (modem_answers(&was)) {
            if (!there) say(CONSOLE, "modem ready\r\n");
            there = 1, lost = 0;
        } else if (++lost == 3) {
            say(CONSOLE, "modem lost\r\n");
            there = 0;
        }
        mode = 1;
        const int odd = mode != 1;
        if (odd != bad) say(CONSOLE, odd ? "memory fault\r\n" : "memory good\r\n");
        bad = odd;
    }
}

__attribute__((used)) void start(void) {
    const uint32_t* from = &data_from;
    for (uint32_t* p = &data_start; p < &data_end;) *p++ = *from++;
    for (uint32_t* p = &bss_start; p < &bss_end;) *p++ = 0;
    run();
}

#ifdef __arm__
__attribute__((section(".first"), used)) static void* const vectors[] = {(void*)0x20010000, (void*)start, (void*)start, (void*)start};
#else
__attribute__((section(".first"), naked, used)) void reset(void) { __asm__("la sp, 0x80004000\n j start"); }
#endif
