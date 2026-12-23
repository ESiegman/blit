/* One arm64 load or store carried out by hand, for a register no memory can
 * be put at (blit_cosim.c: a Mac's lowest 4 GB). Pure: the instruction, the
 * registers and where a register address's bytes are kept.
 * (tests/cosim_test.cpp checks it against real encodings.) */
#ifndef BLIT_COSIM_ARM64_H
#define BLIT_COSIM_ARM64_H

#include <stdint.h>
#include <string.h>

struct blit_arm64 {
    uint64_t x[31];
    uint64_t sp;
};
/* The bytes kept for a register's address (0: it is none of the design's). */
typedef unsigned char* (*blit_shadow_of)(uint64_t address, unsigned size);

static uint64_t blit_arm64_reg(const struct blit_arm64* r, unsigned n, int is_sp) {
    return n < 31 ? r->x[n] : is_sp ? r->sp : 0;
}
static void blit_arm64_put(struct blit_arm64* r, unsigned n, int is_sp, uint64_t v) {
    if (n < 31) r->x[n] = v;
    else if (is_sp) r->sp = v;
}

static int blit_arm64_one(struct blit_arm64* r, uint64_t at, unsigned t, unsigned size, unsigned opc, blit_shadow_of shadow) {
    unsigned char* const m = shadow(at, size);
    uint64_t v = 0;
    if (!m) return 0;
    if (opc == 0) { /* (a store) */
        v = blit_arm64_reg(r, t, 0);
        memcpy(m, &v, size);
        return 1;
    }
    memcpy(&v, m, size);
    if (opc >= 2 && size < 8) { /* (sign extended: into 64 bits, or into 32) */
        const unsigned up = 64 - size * 8;
        v = (uint64_t)((int64_t)(v << up) >> up);
        if (opc == 3) v &= 0xffffffffu;
    }
    blit_arm64_put(r, t, 0, v);
    return 1;
}

/* 1: done (the program counter goes on by 4); 0: not a load or store of a
 * general register at one of the design's registers. */
static int blit_arm64_access(uint32_t w, struct blit_arm64* r, blit_shadow_of shadow) {
    const unsigned t = w & 31, n = w >> 5 & 31;
    if ((w & 0x3a000000u) == 0x28000000u && !(w >> 26 & 1)) { /* a pair: ldp, stp, ldnp, stnp, ldpsw */
        const unsigned kind = w >> 23 & 3, opc = w >> 30, load = w >> 22 & 1, t2 = w >> 10 & 31;
        const unsigned size = opc == 2 ? 8 : 4;
        const int64_t by = ((int64_t)(int32_t)(w << 10) >> 25) * (int64_t)size;
        const uint64_t base = blit_arm64_reg(r, n, 1), at = kind == 1 ? base : base + (uint64_t)by;
        const unsigned how = !load ? 0 : opc == 1 ? 2 : 1;
        if (opc == 3 || !shadow(at, size) || !shadow(at + size, size)) return 0;
        blit_arm64_one(r, at, t, size, how, shadow);
        blit_arm64_one(r, at + size, t2, size, how, shadow);
        if (kind == 1 || kind == 3) blit_arm64_put(r, n, 1, base + (uint64_t)by);
        return 1;
    }
    if ((w & 0x3f000000u) == 0x08000000u && (w >> 23 & 1) && !(w >> 21 & 1)) /* ldar, stlr */
        return blit_arm64_one(r, blit_arm64_reg(r, n, 1), t, 1u << (w >> 30), w >> 22 & 1, shadow);
    if ((w & 0x3a000000u) == 0x38000000u && !(w >> 26 & 1)) { /* one general register */
        const unsigned size = 1u << (w >> 30), opc = w >> 22 & 3;
        const uint64_t base = blit_arm64_reg(r, n, 1);
        const int64_t by = (int64_t)(int32_t)(w << 11) >> 23; /* (its 9 bits) */
        uint64_t at = base;
        if (size == 8 && opc >= 2) return 0; /* (a prefetch) */
        if (w >> 24 & 1) at = base + ((uint64_t)(w >> 10 & 0xfff) * size);
        else if (w >> 21 & 1) { /* with a register: lsl, or 32 bits of it extended */
            const unsigned ext = w >> 13 & 7, by_size = w >> 12 & 1;
            uint64_t m = blit_arm64_reg(r, w >> 16 & 31, 0);
            unsigned k = 0;
            if ((w >> 10 & 3) != 2) return 0; /* (an atomic) */
            if (ext == 2) m = (uint32_t)m;
            else if (ext == 6) m = (uint64_t)(int64_t)(int32_t)m;
            while (by_size && (1u << k) < size) ++k;
            at = base + (m << k);
        } else if ((w >> 10 & 3) != 1) at = base + (uint64_t)by; /* (ldur, ldtr, before) */
        if (!blit_arm64_one(r, at, t, size, opc, shadow)) return 0;
        if (!(w >> 24 & 1) && !(w >> 21 & 1) && (w >> 10 & 1)) blit_arm64_put(r, n, 1, base + (uint64_t)by);
        return 1;
    }
    return 0;
}

#endif
