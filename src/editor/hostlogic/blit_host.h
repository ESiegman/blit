/* The logic's side of its calls to the board (blit writes this file: it is
 * made again at each build). blit_calls.c has a function for each of the
 * hardware layer's: its arguments are put in `out`, blit_ask() has the
 * board make the call, and what it gave is read from `in`. */
#ifndef BLIT_HOST_H
#define BLIT_HOST_H

#include "blit_wire.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One call at a time, from whichever thread. */
struct blit_wire* blit_begin(void);
struct blit_wire* blit_ask(uint32_t call, const char* name);
void blit_end(const char* name);

/* ---- what blit writes in blit_calls.c ---- */
extern const uint32_t blit_layer;   /* which hardware layer this was built with */
extern const char blit_folder[];    /* where the file is that says how to reach blit */

#ifdef __cplusplus
}
#endif
#endif
