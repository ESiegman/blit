/* The board's side of the logic that runs on another machine (blit writes
 * this file; blit_board.h says how it is used). It asks for no interrupt,
 * no clock and no heap.
 *
 * What is asked is a number that goes up by one, then which call (0: what
 * this program is, 1: the same bytes sent back, by which the link's own time
 * is measured, 2 on: the layer's calls), then its arguments; the answer is
 * the same number, how it went, and what the call gave. A number seen just
 * before is one whose answer was lost: it is answered again, and the call
 * not made twice.
 *
 * Over serial each is a frame: a zero byte, the bytes with the zeros in them
 * taken out (consistent overhead byte stuffing), their CRC-16 among them,
 * and a zero byte. Whatever else the port carries is passed over. */
#include "blit_board.h"

enum { MOST = (BLIT_BOARD_ROOM + 15) & ~7 };

struct blit_board_box blit_board_box = {"blit board 1", MOST, 0, {0}, 0, {0}};

static int (*serial_get)(void);
static void (*serial_put)(uint8_t byte);

static uint64_t room[(BLIT_BOARD_ROOM + 7) / 8];

/* The answer to `n` bytes in `ask`, put in `tell`; its length. */
static size_t answer(uint8_t* ask, size_t n, uint8_t* tell) {
    struct blit_wire in, out;
    uint32_t call;
    if (n < 2) return 0;
    in.at = ask + 1, in.end = ask + n, in.wrong = 0;
    in.room = (uint8_t*)room, in.room_end = in.room + sizeof room;
    out.at = tell + 2, out.end = tell + BLIT_BOARD_ROOM, out.wrong = 0;
    out.room = out.room_end = 0;
    call = (uint32_t)blit_get_u(&in);
    if (call == 0) {
        blit_put_u(&out, blit_board_layer);
        blit_put_u(&out, BLIT_BOARD_ROOM);
        blit_put_u(&out, sizeof(void*));
    } else if (call == 1) {
        blit_put_bytes(&out, in.at, (size_t)(in.end - in.at));
    } else {
        blit_board_call(call - 2, &in, &out);
    }
    tell[0] = ask[0];
    tell[1] = in.wrong ? in.wrong : out.wrong;
    return tell[1] ? 2 : (size_t)(out.at - tell);
}

static uint16_t crc(const uint8_t* p, size_t n) {
    uint16_t c = 0xffff;
    int i;
    while (n--) {
        c = (uint16_t)(c ^ (uint16_t)(*p++ << 8));
        for (i = 0; i < 8; ++i) c = (uint16_t)(c & 0x8000 ? (c << 1) ^ 0x1021 : c << 1);
    }
    return c;
}

/* The bytes of a frame with their zeros put back, where they are; how many (0: it is none). */
static size_t unstuffed(uint8_t* p, size_t n) {
    size_t from = 0, to = 0;
    while (from < n) {
        const uint8_t code = p[from++];
        uint8_t i;
        if (!code || from + code - 1 > n) return 0;
        for (i = 1; i < code; ++i) p[to++] = p[from++];
        if (code < 255 && from < n) p[to++] = 0;
    }
    return to;
}

static void send(uint8_t* p, size_t n) {
    const uint16_t c = crc(p, n);
    size_t at = 0;
    p[n++] = (uint8_t)(c >> 8), p[n++] = (uint8_t)c;
    serial_put(0);
    for (;;) {
        size_t run = 0, i;
        while (at + run < n && run < 254 && p[at + run]) ++run;
        serial_put((uint8_t)(run + 1));
        for (i = 0; i < run; ++i) serial_put(p[at + i]);
        at += run;
        if (at >= n) break;
        if (run < 254) {
            ++at; /* (the zero the next one's count stands for) */
            if (at == n) {
                serial_put(1);
                break;
            }
        }
    }
    serial_put(0);
}

/* (With room for the CRC, and for what stuffing adds.) */
static uint8_t coming[MOST + MOST / 254 + 8], going[MOST + 8];
static size_t have, gone;
static int too_long;

static void serial(void) {
    int byte;
    while ((byte = serial_get()) >= 0) {
        size_t n;
        if (byte) {
            if (have < sizeof coming) coming[have++] = (uint8_t)byte;
            else too_long = 1;
            continue;
        }
        n = too_long ? 0 : unstuffed(coming, have);
        have = 0, too_long = 0;
        if (n < 4 || crc(coming, n - 2) != (uint16_t)(coming[n - 2] << 8 | coming[n - 1])) continue;
        n -= 2;
        /* (A question that says what this is begins a new link: its number says nothing of the last one's.) */
        if (!gone || going[0] != coming[0] || coming[1] == 0) gone = answer(coming, n, going);
        if (gone) send(going, gone);
    }
}

void blit_board_serial(int (*get)(void), void (*put)(uint8_t byte)) { serial_get = get, serial_put = put; }

/* (The bytes are in memory before the number that says so. A processor with
 * no instruction for it writes them in order.) */
#if defined(__GCC_HAVE_SYNC_COMPARE_AND_SWAP_4)
#define BARRIER() __sync_synchronize()
#elif defined(__GNUC__)
#define BARRIER() __asm__ volatile("" : : : "memory")
#else
#define BARRIER() ((void)0)
#endif

void blit_board_serve(void) {
    struct blit_board_box* const b = &blit_board_box;
    const uint32_t asked = b->asked;
    if (asked != b->told && (asked >> 16) != (b->told >> 16) && (asked & 0xffff) <= MOST) {
        uint32_t n;
        BARRIER();
        n = (uint32_t)answer(b->ask, asked & 0xffff, b->tell);
        BARRIER();
        b->told = (asked & 0xffff0000u) | n;
    }
    if (serial_get) serial();
}
