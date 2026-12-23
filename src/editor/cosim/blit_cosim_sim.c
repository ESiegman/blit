/* The simulator's side of a co-simulation (blit writes this file: it is
 * made again at each run): what the firmware asks is read from one pipe and
 * given to blit_cosim.sv, and what came of it is written to the other.
 * Called through DPI, or through VPI ($blit_cosim_next) where
 * BLIT_COSIM_VPI is defined, for a simulator with no DPI. Verilator's is
 * built with BLIT_COSIM_VERILATOR. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifdef BLIT_COSIM_VPI
#include <vpi_user.h>
#endif
#ifdef BLIT_COSIM_VERILATOR /* (which compiles this as C++) */
#include <verilated.h>
#endif

/* (the same in blit_cosim.c) */
enum { QUIT, READ, WRITE, RUN, SYNC };
struct ask {
    uint32_t op, bytes, clocks, strobes;
    uint64_t at, value;
};
struct told {
    uint32_t width, lines, rose, status;
    uint64_t now, got;
};

static int asks = -1, tells = -1;

static void pipe_path(char* path, size_t n, const char* name) {
    const char* dir = getenv("BLIT_COSIM_DIR");
    snprintf(path, n, "%s/%s", dir && *dir ? dir : ".", name);
}

static int pipe_open(const char* name, int how) {
    char path[4096];
    int fd;
    pipe_path(path, sizeof path, name);
    while ((fd = open(path, how)) < 0 && errno == EINTR) {}
    if (fd < 0) fprintf(stderr, "cosim: %s: %s\n", path, strerror(errno));
    return fd;
}

static int whole(int fd, void* p, size_t n, int out) {
    char* at = (char*)p;
    while (n) {
        const ssize_t k = out ? write(fd, at, n) : read(fd, at, n);
        if (k > 0) at += k, n -= (size_t)k;
        else if (k == 0 || errno != EINTR) return 0;
    }
    return 1;
}

/* What came of the last thing asked told, and the next waited for (op 0,
 * quit, once the firmware has ended). */
static struct ask next(const struct told* t) {
    struct ask a;
    memset(&a, 0, sizeof a);
    if (asks < 0) {
        char path[4096];
        fflush(stdout);
        signal(SIGPIPE, SIG_IGN);
        if ((asks = pipe_open("ask", O_RDONLY)) < 0 || (tells = pipe_open("told", O_WRONLY)) < 0) return a;
        /* (Both sides are there: the names go, so that run.sh knows.) */
        pipe_path(path, sizeof path, "ask"), unlink(path);
        pipe_path(path, sizeof path, "told"), unlink(path);
    } else if (!whole(tells, (void*)(uintptr_t)t, sizeof *t, 1)) {
        return a;
    }
    fflush(stdout); /* (what the design said, before what the firmware does next) */
    if (!whole(asks, &a, sizeof a, 0)) memset(&a, 0, sizeof a);
#ifdef BLIT_COSIM_VERILATOR
    if (a.op == SYNC) Verilated::runFlushCallbacks(); /* (it takes no $dumpflush) */
#endif
    return a;
}

#ifndef BLIT_COSIM_VPI

#ifdef __cplusplus
extern "C"
#endif
int blit_cosim_next(int width, int lines, int rose, int status, long long now, long long got, int* bytes, int* clocks, int* strobes, long long* at, long long* value) {
    const struct told t = {(uint32_t)width, (uint32_t)lines, (uint32_t)rose, (uint32_t)status, (uint64_t)now, (uint64_t)got};
    const struct ask a = next(&t);
    *bytes = (int)a.bytes, *clocks = (int)a.clocks, *strobes = (int)a.strobes;
    *at = (long long)a.at, *value = (long long)a.value;
    return (int)a.op;
}

#else

/* $blit_cosim_next(op, bytes, clocks, strobes, at, value,
 *                  width, lines, rose, status, now, got) */
static uint64_t number(vpiHandle arg) {
    s_vpi_value v;
    uint64_t n;
    v.format = vpiVectorVal;
    vpi_get_value(arg, &v);
    n = (uint32_t)(v.value.vector[0].aval & ~v.value.vector[0].bval);
    if (vpi_get(vpiSize, arg) > 32) n |= (uint64_t)(uint32_t)(v.value.vector[1].aval & ~v.value.vector[1].bval) << 32;
    return n;
}

static void put(vpiHandle arg, uint64_t n) {
    s_vpi_value v;
    s_vpi_vecval w[2];
    w[0].aval = (PLI_INT32)(uint32_t)n, w[1].aval = (PLI_INT32)(uint32_t)(n >> 32);
    w[0].bval = w[1].bval = 0;
    v.format = vpiVectorVal;
    v.value.vector = w;
    vpi_put_value(arg, &v, 0, vpiNoDelay);
}

static PLI_INT32 called(PLI_BYTE8* unused) {
    vpiHandle args = vpi_iterate(vpiArgument, vpi_handle(vpiSysTfCall, 0)), arg[12];
    struct told t;
    struct ask a;
    int i;
    (void)unused;
    for (i = 0; i < 12; ++i)
        if (!args || !(arg[i] = vpi_scan(args))) return 0;
    vpi_free_object(args);
    t.width = (uint32_t)number(arg[6]), t.lines = (uint32_t)number(arg[7]), t.rose = (uint32_t)number(arg[8]), t.status = (uint32_t)number(arg[9]);
    t.now = number(arg[10]), t.got = number(arg[11]);
    a = next(&t);
    put(arg[0], a.op), put(arg[1], a.bytes), put(arg[2], a.clocks), put(arg[3], a.strobes), put(arg[4], a.at), put(arg[5], a.value);
    return 0;
}

static void enter(void) {
    static char name[] = "$blit_cosim_next";
    s_vpi_systf_data d;
    memset(&d, 0, sizeof d);
    d.type = vpiSysTask;
    d.tfname = name;
    d.calltf = called;
    vpi_register_systf(&d);
}

void (*vlog_startup_routines[])(void) = {enter, 0};

#endif
