/* What a call to the hardware layer looks like between this machine and the
 * board (blit writes this file: it is made again at each build). The same
 * file is built into both sides.
 *
 * Whole numbers go as as many groups of seven bits as they need, the low
 * ones first, signed ones with their sign in the lowest bit: an int of two
 * bytes there and four here, a long of four there and eight here, are the
 * same number, and one that does not fit where it arrives is noticed. The
 * order of the bytes in either side's memory does not matter. */
#ifndef BLIT_WIRE_H
#define BLIT_WIRE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* What the board says of a call it was asked for. */
enum { BLIT_DONE, BLIT_NO_SUCH_CALL, BLIT_NO_ROOM, BLIT_BROKEN, BLIT_TOO_WIDE };

struct blit_wire {
    uint8_t* at; /* the next byte read or written */
    uint8_t* end;
    uint8_t* room; /* the memory for what a call is given by its address */
    uint8_t* room_end;
    uint8_t wrong; /* (one of the above: the first thing that went wrong) */
};

static inline void blit_wrong(struct blit_wire* w, uint8_t what) {
    if (!w->wrong) w->wrong = what;
}
static inline void blit_put_u8(struct blit_wire* w, uint8_t v) {
    if (w->at < w->end) *w->at++ = v;
    else blit_wrong(w, BLIT_NO_ROOM);
}
static inline uint8_t blit_get_u8(struct blit_wire* w) {
    if (w->at < w->end) return *w->at++;
    blit_wrong(w, BLIT_BROKEN);
    return 0;
}
static inline void blit_put_u(struct blit_wire* w, uint64_t v) {
    while (v > 127) blit_put_u8(w, (uint8_t)(v | 128)), v >>= 7;
    blit_put_u8(w, (uint8_t)v);
}
static inline uint64_t blit_get_u(struct blit_wire* w) {
    uint64_t v = 0;
    unsigned shift = 0;
    for (; shift < 70; shift += 7) {
        const uint8_t b = blit_get_u8(w);
        if (shift < 64) v |= (uint64_t)(b & 127) << shift;
        if (!(b & 128)) return v;
    }
    blit_wrong(w, BLIT_BROKEN);
    return 0;
}
static inline void blit_put_i(struct blit_wire* w, int64_t v) { blit_put_u(w, v < 0 ? ~((uint64_t)v << 1) : (uint64_t)v << 1); }
static inline int64_t blit_get_i(struct blit_wire* w) {
    const uint64_t v = blit_get_u(w);
    return (int64_t)(v & 1 ? ~(v >> 1) : v >> 1);
}
static inline void blit_put_bytes(struct blit_wire* w, const void* p, size_t n) {
    if ((size_t)(w->end - w->at) < n) {
        blit_wrong(w, BLIT_NO_ROOM);
        return;
    }
    if (n) memcpy(w->at, p, n);
    w->at += n;
}
static inline void blit_get_bytes(struct blit_wire* w, void* p, size_t n) {
    if ((size_t)(w->end - w->at) < n) {
        blit_wrong(w, BLIT_BROKEN);
        return;
    }
    if (n) memcpy(p, w->at, n);
    w->at += n;
}
/* (IEEE 754's bits, whatever the order of the bytes.) */
static inline void blit_put_f32(struct blit_wire* w, float v) {
    uint32_t b;
    int i;
    memcpy(&b, &v, 4);
    for (i = 0; i < 4; ++i) blit_put_u8(w, (uint8_t)(b >> (8 * i)));
}
static inline float blit_get_f32(struct blit_wire* w) {
    uint32_t b = 0;
    float v;
    int i;
    for (i = 0; i < 4; ++i) b |= (uint32_t)blit_get_u8(w) << (8 * i);
    memcpy(&v, &b, 4);
    return v;
}
/* (A double of four bytes, an AVR's, is sent as the eight it stands for.) */
static inline void blit_put_f64(struct blit_wire* w, double v) {
    uint64_t b = 0;
    int i;
    if (sizeof v == 8) {
        memcpy(&b, &v, sizeof v);
    } else {
        const float f = (float)v;
        uint32_t s;
        memcpy(&s, &f, 4);
        b = (uint64_t)(s >> 31) << 63;
        if (((s >> 23) & 255) == 255) b |= (uint64_t)2047 << 52 | (uint64_t)(s & 0x7fffffu) << 29;
        else if ((s >> 23) & 255) b |= (uint64_t)(((s >> 23) & 255) + 896) << 52 | (uint64_t)(s & 0x7fffffu) << 29;
    }
    for (i = 0; i < 8; ++i) blit_put_u8(w, (uint8_t)(b >> (8 * i)));
}
static inline double blit_get_f64(struct blit_wire* w) {
    uint64_t b = 0;
    double v = 0;
    int i;
    for (i = 0; i < 8; ++i) b |= (uint64_t)blit_get_u8(w) << (8 * i);
    if (sizeof v == 8) {
        memcpy(&v, &b, sizeof v);
    } else {
        const int e = (int)((b >> 52) & 2047);
        uint32_t s = (uint32_t)(b >> 63) << 31;
        float f;
        if (e == 2047 || e >= 1151) s |= 0x7f800000u | (e == 2047 ? (uint32_t)(b >> 29) & 0x7fffffu : 0u);
        else if (e > 896) s |= (uint32_t)(e - 896) << 23 | ((uint32_t)(b >> 29) & 0x7fffffu);
        memcpy(&f, &s, 4);
        v = (double)f;
    }
    return v;
}
/* Something given by its address: how many there are and one, or 0 for a
 * null pointer. */
static inline void blit_put_count(struct blit_wire* w, const volatile void* p, size_t n) { blit_put_u(w, p ? (uint64_t)n + 1 : 0); }
static inline size_t blit_get_count(struct blit_wire* w) {
    const uint64_t n = blit_get_u(w);
    if ((uint64_t)(size_t)n == n) return (size_t)n;
    blit_wrong(w, BLIT_NO_ROOM);
    return 0;
}
/* Memory for n things of `size` bytes, zeros, for as long as the call is made. */
static inline void* blit_room(struct blit_wire* w, size_t n, size_t size) {
    const size_t left = (size_t)(w->room_end - w->room);
    uint8_t* const p = w->room;
    if (n > left / size || ((n * size + 7) & ~(size_t)7) > left) {
        blit_wrong(w, BLIT_NO_ROOM);
        return 0;
    }
    w->room += (n * size + 7) & ~(size_t)7;
    if (n) memset(p, 0, n * size);
    return p;
}

/* A number read into X, of type T: noticed when it does not fit. */
#define BLIT_GET_U(w, X, T)                                          \
    do {                                                             \
        const uint64_t blit_v = blit_get_u(w);                       \
        (X) = (T)blit_v;                                             \
        if ((uint64_t)(T)blit_v != blit_v) blit_wrong(w, BLIT_TOO_WIDE); \
    } while (0)
#define BLIT_GET_I(w, X, T)                                         \
    do {                                                            \
        const int64_t blit_v = blit_get_i(w);                       \
        (X) = (T)blit_v;                                            \
        if ((int64_t)(T)blit_v != blit_v) blit_wrong(w, BLIT_TOO_WIDE); \
    } while (0)

#endif
