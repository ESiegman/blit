/* board.h's calls, over the drivers wiring.h names for this design, and
   what the compiler expects to find in any program. */
#include "board.h"

#include <stdarg.h>

#include "wiring.h"

#define WEAK __attribute__((weak))

int main(void);

/* ---- the compiler's */

WEAK void *memcpy(void *to, const void *from, size_t n) {
    unsigned char *t = to;
    const unsigned char *f = from;
    while (n--) *t++ = *f++;
    return to;
}
WEAK void *memmove(void *to, const void *from, size_t n) {
    unsigned char *t = to;
    const unsigned char *f = from;
    if (t < f) return memcpy(to, from, n);
    while (n--) t[n] = f[n];
    return to;
}
WEAK void *memset(void *to, int c, size_t n) {
    unsigned char *t = to;
    while (n--) *t++ = (unsigned char)c;
    return to;
}
WEAK int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (; n--; ++x, ++y)
        if (*x != *y) return *x < *y ? -1 : 1;
    return 0;
}

/* ---- the console */

WEAK void console_putc(char c) {
#ifdef WIRING_PUTC
    WIRING_PUTC(c);
#else
    (void)c;
#endif
}

WEAK int console_getc(void) {
#ifdef WIRING_GETC
    return WIRING_GETC();
#else
    return -1;
#endif
}

static void put(char c) {
    if (c == '\n') console_putc('\r');
    console_putc(c);
}

static void put_number(unsigned long long v, unsigned base, int width, char pad, int negative) {
    char digits[24];
    int n = 0;
    do digits[n++] = "0123456789abcdef"[v % base];
    while (v /= base);
    if (negative && pad == '0') put('-');
    for (int i = n + negative; i < width; ++i) put(pad);
    if (negative && pad != '0') put('-');
    while (n) put(digits[--n]);
}

void print(const char *format, ...) {
    va_list args;
    va_start(args, format);
    for (const char *f = format; *f; ++f) {
        if (*f != '%') {
            put(*f);
            continue;
        }
        char pad = ' ';
        int width = 0, size = 0;
        if (*++f == '0') pad = '0', ++f;
        for (; *f >= '0' && *f <= '9'; ++f) width = width * 10 + *f - '0';
        for (; *f == 'l' || *f == 'z'; ++f) size += *f == 'z' ? (int)(sizeof(size_t) / sizeof(long)) : 1;
        if (*f == 'c') {
            put((char)va_arg(args, int));
        } else if (*f == 's') {
            const char *s = va_arg(args, const char *);
            int n = 0;
            for (s = s ? s : "(null)"; s[n]; ++n) put(s[n]);
            for (; n < width; ++n) put(' ');
        } else if (*f == 'd' || *f == 'i') {
            const long long v = size > 1 ? va_arg(args, long long) : size ? va_arg(args, long) : va_arg(args, int);
            put_number(v < 0 ? 0ull - (unsigned long long)v : (unsigned long long)v, 10, width, pad, v < 0);
        } else if (*f == 'u' || *f == 'x') {
            const unsigned long long v = size > 1 ? va_arg(args, unsigned long long) : size ? va_arg(args, unsigned long) : va_arg(args, unsigned);
            put_number(v, *f == 'x' ? 16 : 10, width, pad, 0);
        } else if (*f == 'p') {
            put('0'), put('x');
            put_number((uintptr_t)va_arg(args, void *), 16, (int)sizeof(void *) * 2, '0', 0);
        } else if (*f == '%') {
            put('%');
        } else {
            break;
        }
    }
    va_end(args);
}

/* ---- the clock */

static uint64_t ticks(void) {
#ifndef WIRING_CLOCK
    static uint64_t passed; /* (no timer in the design: a call is a tick) */
    return ++passed;
#elif WIRING_CLOCK_BITS == 64
    return WIRING_CLOCK();
#else
    static uint32_t last;
    static uint64_t over;
    const uint32_t now = WIRING_CLOCK();
    if (now < last) over += 1ull << 32;
    last = now;
    return over + now;
#endif
}

#ifndef WIRING_CLOCK
#define WIRING_CLOCK_HZ (CPU_HZ / 64)
#endif

/* (Whole seconds apart, so that nothing runs over.) */
uint64_t micros(void) {
    const uint64_t t = ticks();
    return t / WIRING_CLOCK_HZ * 1000000u + t % WIRING_CLOCK_HZ * 1000000u / WIRING_CLOCK_HZ;
}
uint32_t millis(void) { return (uint32_t)(micros() / 1000u); }
void delay_us(uint32_t us) {
    for (const uint64_t from = micros(); micros() - from < us;) {
    }
}
void delay_ms(uint32_t ms) {
    for (const uint64_t from = micros(); micros() - from < ms * 1000ull;) {
    }
}

/* ---- outputs and inputs */

void outputs(uint32_t bits) {
#ifdef WIRING_OUT
    WIRING_OUT(bits);
#else
    (void)bits;
#endif
}
uint32_t inputs(void) {
#ifdef WIRING_IN
    return WIRING_IN();
#else
    return 0;
#endif
}

/* ---- interrupts and faults */

WEAK void board_fault(const char *what, uintptr_t pc, uintptr_t address) {
    print("\nStopped: %s, at %p (address %p)\n", what, (void *)pc, (void *)address);
    for (;;) {
    }
}

#ifdef WIRING_IRQ
static struct {
    void (*handler)(void *);
    void *arg;
} handlers[WIRING_IRQS];

static void irq_call(int number) {
    if (number >= 0 && number < WIRING_IRQS && handlers[number].handler) handlers[number].handler(handlers[number].arg);
    else board_fault("an interrupt with no handler", (uintptr_t)number, 0);
}
#endif

int irq_on(int number, void (*handler)(void *arg), void *arg) {
#ifdef WIRING_IRQ
    if (number < 0 || number >= WIRING_IRQS) return -1;
    handlers[number].handler = handler;
    handlers[number].arg = arg;
    WIRING_IRQ_ON(number);
    return 0;
#else
    (void)number, (void)handler, (void)arg;
    return -1;
#endif
}

/* (Called by the startup code.) */
void board_irq(void) {
#ifdef WIRING_IRQ
    WIRING_IRQ(irq_call);
#else
    board_fault("an interrupt with no handler", 0, 0);
#endif
}

void board_trap(unsigned cause, uintptr_t pc, uintptr_t address) {
    static const char *const names[] = {WIRING_FAULTS};
    const char *what = cause < sizeof names / sizeof *names && names[cause] ? names[cause] : "a fault";
    board_fault(what, pc, address);
}

void board_run(void) {
    extern void (*__init_array_start[])(void), (*__init_array_end[])(void);
    WIRING_START();
    for (void (**f)(void) = __init_array_start; f != __init_array_end; ++f) (*f)();
    (void)main();
    for (;;) {
    }
}
