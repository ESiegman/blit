/* Co-simulation (blit writes this file: it is made again at each run).
 *
 * The firmware is built for this machine and its register reads and writes
 * go to the simulated design. A driver needs none of this: its volatile
 * reads and writes are found by the compiler's own instrumentation
 * (blit_cosim.c). These are for what a processor does and C has no word
 * for, and for code no C compiler builds. */
#ifndef BLIT_COSIM_H
#define BLIT_COSIM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The processor's "wait for interrupt": the design runs until one comes. */
void cosim_wait(void);
/* The design's clock run on by so many clocks. */
void cosim_run(uint32_t clocks);
/* Interrupts let in (1, as at the start) or held off (0); what it was. */
int cosim_irq_enable(int on);
/* The interrupt lines now, a bit each; the line whose handler is running
 * (-1: none), for one handler that takes several. */
uint32_t cosim_irq_lines(void);
int cosim_irq_line(void);
/* The design's time, in picoseconds. */
uint64_t cosim_time(void);

/* The bus, for code that is not built with the flags blit gives. */
uint8_t cosim_read8(uintptr_t address);
uint16_t cosim_read16(uintptr_t address);
uint32_t cosim_read32(uintptr_t address);
uint64_t cosim_read64(uintptr_t address);
void cosim_write8(uintptr_t address, uint8_t value);
void cosim_write16(uintptr_t address, uint16_t value);
void cosim_write32(uintptr_t address, uint32_t value);
void cosim_write64(uintptr_t address, uint64_t value);

/* What blit's debugger calls at each stop: what the firmware has done so
 * far brought to the design, the waves written up to there, and the
 * design's time (0: it could not be, in the middle of a transfer). */
uint64_t blit_cosim_sync(void);

/* ---- what blit writes in cosim_config.c ---- */
struct blit_cosim_window {
    uintptr_t base;
    uintptr_t size;
};
struct blit_cosim_handler {
    int line;
    int edge; /* once for each time the line rises, not for as long as it is high */
    void (*run)(void);
    const char* name;
};
extern const struct blit_cosim_window blit_cosim_windows[]; /* (the last: size 0) */
extern const struct blit_cosim_handler blit_cosim_handlers[]; /* (the last: run 0) */
extern const char blit_cosim_folder[]; /* where the two pipes are */
extern const uint32_t blit_cosim_quantum; /* the clocks the firmware runs ahead by, at most */

#ifdef __cplusplus
}
#endif
#endif
