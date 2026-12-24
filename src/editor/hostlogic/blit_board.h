/* The board's side of the logic that runs on another machine (blit writes
 * this file; build it, blit_board.c and blit_board_calls.c into the board's
 * program with the hardware layer's own sources).
 *
 * The board's program is its usual start and a loop:
 *
 *     int main(void) {
 *         board_init();                               (clocks, pins, the UART)
 *         blit_board_serial(uart_get, uart_put);      (over serial alone)
 *         for (;;) blit_board_serve();
 *     }
 *
 * Over a debug probe nothing more is needed: blit reads and writes
 * blit_board_box in the board's memory as the program runs. (On a processor
 * with a data cache, put it in memory that is not cached.) Over serial the
 * program gives the two functions that take and send a byte. */
#ifndef BLIT_BOARD_H
#define BLIT_BOARD_H

#include "blit_wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The most bytes a call and what it gives may take, and the memory for what
 * is given by its address: another number may be given on the compiler's
 * command line. */
#ifndef BLIT_BOARD_ROOM
#define BLIT_BOARD_ROOM 512
#endif

/* A byte from the port, or -1 while there is none; a byte sent (it waits
 * until there is room for it). */
void blit_board_serial(int (*get)(void), void (*put)(uint8_t byte));
/* What has come looked at, and a call made and answered once it is all
 * there. It waits for nothing. */
void blit_board_serve(void);

struct blit_board_box {
    char is[16];             /* "blit board 1" */
    uint32_t room;           /* the bytes in ask, and in tell */
    volatile uint32_t asked; /* a new number (the high half) and a length (the low): there is something in ask */
    uint8_t ask[(BLIT_BOARD_ROOM + 15) & ~7];
    volatile uint32_t told; /* the same number, and the length of the answer in tell */
    uint8_t tell[(BLIT_BOARD_ROOM + 15) & ~7];
};
extern struct blit_board_box blit_board_box;

/* ---- what blit writes in blit_board_calls.c ---- */
extern const uint32_t blit_board_layer; /* which hardware layer it was built with */
/* A call made: its arguments read from `in`, what it gives put in `out`. */
void blit_board_call(uint32_t call, struct blit_wire* in, struct blit_wire* out);

#ifdef __cplusplus
}
#endif
#endif
