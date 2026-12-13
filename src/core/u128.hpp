#pragma once
// u128: an unsigned 128-bit integer, for the sums that do not fit in 64
// bits (a time scaled by a ratio, a wide value written in decimal). GCC's
// unsigned __int128 where the target has it (every 64-bit one); on a 32-bit
// one (blit's agent for armv7) a pair of words with the operations those
// sums use. (BLIT_PORTABLE_U128 asks for the pair anywhere, to test it.)
#include "common.hpp"

namespace blit {

#if defined(__SIZEOF_INT128__) && !defined(BLIT_PORTABLE_U128)

using u128 = unsigned __int128;

#else

struct u128 {
    u64 lo = 0, hi = 0;

    constexpr u128() = default;
    constexpr u128(u64 v) : lo(v) {}  // NOLINT: as unsigned __int128 converts
    explicit constexpr operator u64() const { return lo; }
    explicit constexpr operator bool() const { return (lo | hi) != 0; }

    static constexpr u128 of(u64 high, u64 low) {
        u128 r;
        r.hi = high, r.lo = low;
        return r;
    }

    friend constexpr bool operator==(u128 a, u128 b) { return a.lo == b.lo && a.hi == b.hi; }
    friend constexpr bool operator<(u128 a, u128 b) { return a.hi != b.hi ? a.hi < b.hi : a.lo < b.lo; }
    friend constexpr bool operator>=(u128 a, u128 b) { return !(a < b); }

    friend constexpr u128 operator+(u128 a, u128 b) {
        const u64 lo = a.lo + b.lo;
        return of(a.hi + b.hi + (lo < a.lo), lo);
    }
    friend constexpr u128 operator-(u128 a, u128 b) { return of(a.hi - b.hi - (a.lo < b.lo), a.lo - b.lo); }
    friend constexpr u128 operator|(u128 a, u128 b) { return of(a.hi | b.hi, a.lo | b.lo); }
    friend constexpr u128 operator<<(u128 a, int n) {
        if (n <= 0) return a;
        if (n >= 128) return {};
        if (n >= 64) return of(a.lo << (n - 64), 0);
        return of(a.hi << n | a.lo >> (64 - n), a.lo << n);
    }
    friend constexpr u128 operator>>(u128 a, int n) {
        if (n <= 0) return a;
        if (n >= 128) return {};
        if (n >= 64) return of(0, a.hi >> (n - 64));
        return of(a.hi >> n, a.lo >> n | a.hi << (64 - n));
    }
    friend constexpr u128 operator*(u128 a, u128 b) {
        // (The low words' whole product, from their 32-bit halves; the high words' only as far as 128 bits go.)
        const u64 a0 = a.lo & 0xffffffffu, a1 = a.lo >> 32, b0 = b.lo & 0xffffffffu, b1 = b.lo >> 32;
        const u64 p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
        const u64 mid = (p00 >> 32) + (p01 & 0xffffffffu) + (p10 & 0xffffffffu);
        const u64 lo = (mid << 32) | (p00 & 0xffffffffu);
        const u64 hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
        return of(hi + a.lo * b.hi + a.hi * b.lo, lo);
    }
    // Long division, a bit at a time (only a 32-bit target's agent comes here).
    static constexpr u128 divmod(u128 n, u128 d, u128* rem) {
        u128 q, r;
        if (!d) return *rem = {}, q;  // (as the hardware would not: no trap, 0)
        for (int i = 127; i >= 0; --i) {
            r = r << 1;
            r.lo |= (i >= 64 ? n.hi >> (i - 64) : n.lo >> i) & 1;
            if (r >= d) {
                r = r - d;
                if (i >= 64) q.hi |= 1ull << (i - 64);
                else q.lo |= 1ull << i;
            }
        }
        return *rem = r, q;
    }
    friend constexpr u128 operator/(u128 a, u128 b) {
        u128 r;
        return divmod(a, b, &r);
    }
    friend constexpr u128 operator%(u128 a, u128 b) {
        u128 r;
        divmod(a, b, &r);
        return r;
    }
    constexpr u128& operator*=(u128 b) { return *this = *this * b; }
};

#endif

}  // namespace blit
