/* What clang calls and only a runtime library has, for a clang that came
   without one: whole numbers divided and multiplied where the processor
   cannot, and Arm's names for them. GCC has its own (libgcc). */
#include "board.h"

#define WEAK __attribute__((weak, used))

static uint32_t divide32(uint32_t a, uint32_t b, uint32_t *left) {
    uint32_t q = 0, r = 0;
    for (int i = 31; i >= 0; --i) {
        r = r << 1 | (a >> i & 1);
        if (r >= b) r -= b, q |= 1u << i;
    }
    *left = r;
    return q;
}
static uint64_t divide64(uint64_t a, uint64_t b, uint64_t *left) {
    uint64_t q = 0, r = 0;
    for (int i = 63; i >= 0; --i) {
        r = r << 1 | (a >> i & 1);
        if (r >= b) r -= b, q |= 1ull << i;
    }
    *left = r;
    return q;
}
static uint32_t size32(int32_t v) { return v < 0 ? 0u - (uint32_t)v : (uint32_t)v; }
static uint64_t size64(int64_t v) { return v < 0 ? 0ull - (uint64_t)v : (uint64_t)v; }
__attribute__((unused)) static int32_t signed32(int32_t a, int32_t b, int32_t *left) {
    uint32_t r;
    const uint32_t q = divide32(size32(a), size32(b), &r);
    *left = a < 0 ? (int32_t)(0u - r) : (int32_t)r;
    return (a < 0) != (b < 0) ? (int32_t)(0u - q) : (int32_t)q;
}
static int64_t signed64(int64_t a, int64_t b, int64_t *left) {
    uint64_t r;
    const uint64_t q = divide64(size64(a), size64(b), &r);
    *left = a < 0 ? (int64_t)(0ull - r) : (int64_t)r;
    return (a < 0) != (b < 0) ? (int64_t)(0ull - q) : (int64_t)q;
}

WEAK uint64_t __udivdi3(uint64_t a, uint64_t b) { uint64_t r; return divide64(a, b, &r); }
WEAK uint64_t __umoddi3(uint64_t a, uint64_t b) { uint64_t r; (void)divide64(a, b, &r); return r; }
WEAK int64_t __divdi3(int64_t a, int64_t b) { int64_t r; return signed64(a, b, &r); }
WEAK int64_t __moddi3(int64_t a, int64_t b) { int64_t r; (void)signed64(a, b, &r); return r; }

#if defined(__riscv) && !defined(__riscv_mul)
WEAK uint32_t __mulsi3(uint32_t a, uint32_t b) {
    uint32_t sum = 0;
    for (; b; b >>= 1, a <<= 1)
        if (b & 1) sum += a;
    return sum;
}
WEAK uint64_t __muldi3(uint64_t a, uint64_t b) {
    uint64_t sum = 0;
    for (; b; b >>= 1, a <<= 1)
        if (b & 1) sum += a;
    return sum;
}
WEAK uint32_t __udivsi3(uint32_t a, uint32_t b) { uint32_t r; return divide32(a, b, &r); }
WEAK uint32_t __umodsi3(uint32_t a, uint32_t b) { uint32_t r; (void)divide32(a, b, &r); return r; }
WEAK int32_t __divsi3(int32_t a, int32_t b) { int32_t r; return signed32(a, b, &r); }
WEAK int32_t __modsi3(int32_t a, int32_t b) { int32_t r; (void)signed32(a, b, &r); return r; }
#endif

#if defined(__arm__)
/* (Arm's run-time ABI: a quotient in r0 with the rest in r1, or in r0:r1 with the rest in r2:r3.) */
WEAK uint64_t __aeabi_uidivmod(uint32_t a, uint32_t b) { uint32_t r; const uint32_t q = divide32(a, b, &r); return (uint64_t)r << 32 | q; }
WEAK uint64_t __aeabi_idivmod(int32_t a, int32_t b) { int32_t r; const int32_t q = signed32(a, b, &r); return (uint64_t)(uint32_t)r << 32 | (uint32_t)q; }
WEAK uint32_t __aeabi_uidiv(uint32_t a, uint32_t b) { uint32_t r; return divide32(a, b, &r); }
WEAK int32_t __aeabi_idiv(int32_t a, int32_t b) { int32_t r; return signed32(a, b, &r); }
WEAK uint64_t blit_udiv64(uint64_t a, uint64_t b, uint64_t *left) { return divide64(a, b, left); }
WEAK int64_t blit_div64(int64_t a, int64_t b, int64_t *left) { return signed64(a, b, left); }
__asm__(".syntax unified\n.text\n"
        ".macro divide name to\n.weak \\name\n.type \\name, %function\n\\name:\n"
        "    push {r4, lr}\n    sub sp, sp, #16\n    add r4, sp, #8\n    str r4, [sp]\n    bl \\to\n    ldr r2, [sp, #8]\n    ldr r3, [sp, #12]\n    add sp, sp, #16\n    pop {r4, pc}\n.endm\n"
        "divide __aeabi_uldivmod blit_udiv64\ndivide __aeabi_ldivmod blit_div64\n");
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
WEAK void __aeabi_memcpy(void *to, const void *from, size_t n) { memcpy(to, from, n); }
WEAK void __aeabi_memcpy4(void *to, const void *from, size_t n) { memcpy(to, from, n); }
WEAK void __aeabi_memcpy8(void *to, const void *from, size_t n) { memcpy(to, from, n); }
WEAK void __aeabi_memmove(void *to, const void *from, size_t n) { memmove(to, from, n); }
WEAK void __aeabi_memset(void *to, size_t n, int c) { memset(to, c, n); }
WEAK void __aeabi_memclr(void *to, size_t n) { memset(to, 0, n); }
WEAK void __aeabi_memclr4(void *to, size_t n) { memset(to, 0, n); }
WEAK void __aeabi_memclr8(void *to, size_t n) { memset(to, 0, n); }
#endif
