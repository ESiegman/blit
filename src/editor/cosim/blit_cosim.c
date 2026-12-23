/* The firmware's side of a co-simulation (blit writes this file: it is made
 * again at each run). The firmware is built for this machine by its own
 * compiler with the flags blit gives (cosim.hpp, cosim_flags), which put a
 * call before each volatile read and write (ThreadSanitizer's hooks, none
 * of its library) and at each branch. These are those calls. One at an
 * address of the design's registers is a transfer on the design's bus,
 * asked of the simulator over a pair of pipes and waited for
 * (blit_cosim_sim.c, blit_cosim.sv); any other lets the design's clock run
 * on by one, a hundred of those at a time, so that a loop that waits for
 * something is waited for. Interrupts are taken between them.
 *
 * A write's call comes before it, so its value is not known yet: the
 * registers' addresses have memory put at them, and the value is taken
 * from there at the next call, whatever that is. A Mac has no memory below
 * 4 GB for anyone: there the read or write itself is carried out by hand,
 * as the fault it makes is delivered (blit_cosim_arm64.h). */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "blit_cosim.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

/* What is asked, and what is told (the same in blit_cosim_sim.c). */
enum { QUIT, READ, WRITE, RUN, SYNC };
enum { ERROR = 1, HUNG = 2, STOPPED = 4, UNKNOWN = 8 };
struct ask {
    uint32_t op, bytes, clocks, strobes;
    uint64_t at, value;
};
struct told {
    uint32_t width, lines, rose, status;
    uint64_t now, got;
};

enum { MOST = 64 };
static struct {
    uintptr_t base, size;
    unsigned char* memory; /* where its bytes are kept: at `base` itself, but on a Mac */
} windows[MOST];
static unsigned window_count;
static uintptr_t lowest = UINTPTR_MAX, highest;

static int to_design = -1, from_design = -1;
static struct told last;
static uint32_t edges;                /* lines that rose, their handlers not run yet */
static uint32_t debt;                 /* clocks the firmware is ahead by */
static int irq_on = 1, irq_line = -1; /* (the handler running) */
static volatile int busy;             /* a transfer under way: not one for the debugger to ask in */
static int debugged, over;
static __thread int main_thread;

/* A write whose value is still to come (its call came first). */
static uintptr_t late_at;
static size_t late_size;
static uint32_t late_mark; /* what was put there, for the debugger's question alone: still there, not written */

static void say(const char* text) { fprintf(stderr, "cosim: %s\n", text); }

static void when(char* out, size_t n) {
    const double ns = (double)last.now / 1000.0;
    if (ns < 1e4) snprintf(out, n, "%.3f ns", ns);
    else if (ns < 1e7) snprintf(out, n, "%.3f us", ns / 1e3);
    else snprintf(out, n, "%.3f ms", ns / 1e6);
}

/* The debugger given the firmware here, where there is one. */
static void stop_here(void) {
    if (debugged) raise(SIGTRAP);
}

static void ended(void) {
    char t[64], text[128];
    if (over) return;
    over = 1;
    when(t, sizeof t);
    snprintf(text, sizeof text, "the simulation ended, at %s", t);
    say(text);
    stop_here();
    fflush(NULL);
    _exit(3);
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

static void ask_design(struct ask a) {
    struct told t;
    if (over || to_design < 0) return;
    busy = 1;
    if (!whole(to_design, &a, sizeof a, 1) || !whole(from_design, &t, sizeof t, 0)) {
        busy = 0;
        if (a.op != QUIT) ended();
        return;
    }
    last = t;
    edges |= t.rose;
    busy = 0;
    if (t.status & STOPPED) {
        char w[64], text[128];
        when(w, sizeof w);
        snprintf(text, sizeof text, "the design's stop condition came, at %s", w);
        say(text);
        stop_here();
        last = t; /* (what the debugger asked meanwhile is not this transfer's answer) */
    }
}

static struct ask an(uint32_t op) {
    struct ask a;
    memset(&a, 0, sizeof a);
    a.op = op;
    return a;
}

static void run_clocks(uint32_t n) {
    struct ask a = an(RUN);
    a.clocks = n;
    ask_design(a);
}

static unsigned char* memory_of(uint64_t address, unsigned size) {
    unsigned i;
    if (address < lowest || address >= highest) return 0;
    for (i = 0; i < window_count; ++i)
        if (address >= windows[i].base && address - windows[i].base + size <= windows[i].size) return windows[i].memory + (address - windows[i].base);
    return 0;
}

/* A transfer, in as many as the bus is wide (the low bytes first). */
static void transfer(uint32_t op, uintptr_t address, unsigned char* bytes, size_t n) {
    const uint32_t width = last.width ? last.width / 8 : 4;
    while (n) {
        struct ask a = an(op);
        uint32_t size = width, lane;
        while (size > n || address % size) size /= 2;
        lane = (uint32_t)(address % width);
        a.bytes = size;
        a.at = address;
        a.strobes = ((1u << size) - 1) << lane;
        a.clocks = debt;
        debt = 0;
        if (op == WRITE) {
            memcpy(&a.value, bytes, size);
            a.value <<= lane * 8;
        }
        ask_design(a);
        if (op == READ) {
            const uint64_t v = last.got >> (lane * 8);
            memcpy(bytes, &v, size);
        }
        if (last.status & (ERROR | HUNG | UNKNOWN)) {
            char t[64], text[200];
            when(t, sizeof t);
            snprintf(text, sizeof text, "%s 0x%08llx, at %s: %s", op == WRITE ? "write to" : "read of", (unsigned long long)address, t,
                     last.status & HUNG    ? "the bus never answered"
                     : last.status & ERROR ? "the bus answered with an error"
                                           : "some of its bits are unknown (x), taken as 0");
            say(text);
            if (last.status & HUNG) {
                stop_here();
                fflush(NULL);
                if (!debugged) _exit(4);
            }
            last.status = 0;
        }
        address += size, bytes += size, n -= size;
    }
}

/* The write whose call came last, made now that its value is there. */
static void settle(void) {
    if (late_size) {
        const size_t n = late_size;
        late_size = 0;
        transfer(WRITE, late_at, memory_of(late_at, 1), n);
    }
}

static int waiting(const struct blit_cosim_handler* h) {
    const uint32_t bit = 1u << (h->line & 31);
    return ((h->edge ? edges : last.lines) & bit) != 0;
}

static void interrupts(void) {
    static uint32_t again;
    const struct blit_cosim_handler* h;
    int any = 0;
    if (!irq_on || irq_line >= 0 || !(last.lines | edges)) return;
    for (h = blit_cosim_handlers; h->run; ++h) {
        if (!waiting(h)) continue;
        any = 1;
        edges &= ~(1u << (h->line & 31));
        irq_line = h->line;
        h->run();
        settle();
        irq_line = -1;
        if (!h->edge && waiting(h) && ++again == 1000) {
            char text[200];
            snprintf(text, sizeof text, "interrupt %d is still high after %s has run 1000 times in a row: nothing it does clears it", h->line, h->name);
            say(text);
        }
    }
    if (!any) again = 0;
}

/* What each call does first. */
static void arrive(uint32_t clocks) {
    settle();
    debt += clocks;
    if (debt >= blit_cosim_quantum) {
        const uint32_t n = debt;
        debt = 0;
        run_clocks(n);
    }
    interrupts();
}

static void other_thread(uintptr_t address) {
    if (!memory_of(address, 1)) return;
    say("a register is used on a second thread: only the one that starts main can");
    abort();
}

static void hook_read(const volatile void* p, size_t n, uint32_t clocks) {
    const uintptr_t at = (uintptr_t)p;
    unsigned char* m;
    if (!main_thread) return other_thread(at);
    arrive(clocks);
    m = memory_of(at, (unsigned)n);
    if (m) transfer(READ, at, m, n);
}

static void hook_write(const volatile void* p, size_t n, uint32_t clocks) {
    const uintptr_t at = (uintptr_t)p;
    unsigned char* m;
    if (!main_thread) return other_thread(at);
    arrive(clocks);
    m = memory_of(at, (unsigned)n);
    if (!m) return;
    /* (Marked, so that the debugger's question, asked with the program
     * stopped between here and the write, sees that it has not been made.) */
    late_mark = late_mark * 1664525u + 1013904223u;
    memcpy(m, &late_mark, n < 4 ? n : 4);
    late_at = at, late_size = n;
}

static void pass(uint32_t clocks) {
    if (main_thread) arrive(clocks);
}

/* ---- a Mac's registers below 4 GB ---- */
#if defined(__APPLE__) && defined(__aarch64__)
#include <mach/mach.h>
#include <pthread.h>

#include "blit_cosim_arm64.h"

/* The fault comes to a port of this thread's own, ahead of the debugger's
 * (which is the whole task's) and of any signal: the debugger steps over
 * the instruction as over any other. Another process hears that port, a
 * copy of this one that does nothing else: a thread of this one's is held
 * still while the debugger steps, and the step would wait for it for ever.
 * (With no such process to be had, a thread it is.) */
#pragma pack(push, 4)
struct fault_ask {
    mach_msg_header_t head;
    NDR_record_t ndr;
    exception_type_t exception;
    mach_msg_type_number_t code_count;
    int64_t code[2];
    int flavor;
    mach_msg_type_number_t state_count;
    natural_t state[ARM_THREAD_STATE64_COUNT];
    mach_msg_max_trailer_t room;
};
struct fault_answer {
    mach_msg_header_t head;
    NDR_record_t ndr;
    kern_return_t result;
    int flavor;
    mach_msg_type_number_t state_count;
    natural_t state[ARM_THREAD_STATE64_COUNT];
};
struct port_given {
    mach_msg_header_t head;
    mach_msg_body_t body;
    mach_msg_port_descriptor_t port;
    mach_msg_max_trailer_t room; /* (received with it, not sent) */
};
#pragma pack(pop)

static void fault_answered(mach_port_t port, int timeout_ms) {
    struct fault_ask q;
    struct fault_answer r;
    arm_thread_state64_t s;
    struct blit_arm64 regs;
    memset(&q, 0, sizeof q);
    if (mach_msg(&q.head, MACH_RCV_MSG | (timeout_ms ? MACH_RCV_TIMEOUT : 0), 0, sizeof q, port, (mach_msg_timeout_t)timeout_ms, MACH_PORT_NULL) != KERN_SUCCESS) return;
    memcpy(&s, q.state, sizeof s);
    memcpy(regs.x, s.__x, sizeof s.__x);
    regs.x[29] = s.__fp, regs.x[30] = s.__lr, regs.sp = s.__sp;
    memset(&r, 0, sizeof r);
    r.head.msgh_bits = MACH_MSGH_BITS(MACH_MSGH_BITS_REMOTE(q.head.msgh_bits), 0);
    r.head.msgh_size = sizeof r;
    r.head.msgh_remote_port = q.head.msgh_remote_port;
    r.head.msgh_id = q.head.msgh_id + 100;
    r.ndr = NDR_record;
    r.flavor = q.flavor;
    r.result = KERN_FAILURE; /* (not a register's: the debugger's, or a signal) */
    if (memory_of((uint64_t)q.code[1], 1) && blit_arm64_access(*(const uint32_t*)(uintptr_t)s.__pc, &regs, memory_of)) {
        memcpy(s.__x, regs.x, sizeof s.__x);
        s.__fp = regs.x[29], s.__lr = regs.x[30], s.__sp = regs.sp;
        s.__pc += 4;
        r.result = KERN_SUCCESS;
    }
    r.state_count = ARM_THREAD_STATE64_COUNT;
    memcpy(r.state, &s, sizeof s);
    mach_msg(&r.head, MACH_SEND_MSG, sizeof r, 0, MACH_PORT_NULL, MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
}

static void* fault_loop(void* port) {
    for (;;) fault_answered(*(mach_port_t*)port, 0);
    return 0;
}

static mach_port_t new_port(void) {
    mach_port_t p = MACH_PORT_NULL;
    if (mach_port_allocate(mach_task_self(), MACH_PORT_RIGHT_RECEIVE, &p) != KERN_SUCCESS) return MACH_PORT_NULL;
    if (mach_port_insert_right(mach_task_self(), p, p, MACH_MSG_TYPE_MAKE_SEND) != KERN_SUCCESS) return MACH_PORT_NULL;
    return p;
}

/* The process that hears the faults: its port, given to this one over one
 * that it has from its start (the bootstrap port is what a fork keeps). */
static mach_port_t helper(void) {
    const mach_port_t hear = new_port();
    const pid_t parent = getpid();
    mach_port_t was = MACH_PORT_NULL;
    struct port_given m;
    pid_t child;
    if (hear == MACH_PORT_NULL || task_get_bootstrap_port(mach_task_self(), &was) != KERN_SUCCESS) return MACH_PORT_NULL;
    if (task_set_bootstrap_port(mach_task_self(), hear) != KERN_SUCCESS) return MACH_PORT_NULL;
    child = fork();
    if (child == 0) {
        mach_port_t to = MACH_PORT_NULL;
        const mach_port_t faults = new_port();
        int fd;
        for (fd = 0; fd < 64; ++fd) close(fd); /* (whoever reads what the firmware says is not kept waiting by this one) */
        if (faults == MACH_PORT_NULL || task_get_bootstrap_port(mach_task_self(), &to) != KERN_SUCCESS) _exit(1);
        memset(&m, 0, sizeof m);
        m.head.msgh_bits = MACH_MSGH_BITS_COMPLEX | MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0);
        m.head.msgh_size = offsetof(struct port_given, room);
        m.head.msgh_remote_port = to;
        m.body.msgh_descriptor_count = 1;
        m.port.name = faults;
        m.port.disposition = MACH_MSG_TYPE_COPY_SEND;
        m.port.type = MACH_MSG_PORT_DESCRIPTOR;
        if (mach_msg(&m.head, MACH_SEND_MSG, offsetof(struct port_given, room), 0, MACH_PORT_NULL, MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL) != KERN_SUCCESS) _exit(1);
        while (getppid() == parent) fault_answered(faults, 200);
        _exit(0);
    }
    task_set_bootstrap_port(mach_task_self(), was);
    memset(&m, 0, sizeof m);
    if (child < 0 || mach_msg(&m.head, MACH_RCV_MSG | MACH_RCV_TIMEOUT, 0, sizeof m, hear, 5000, MACH_PORT_NULL) != KERN_SUCCESS) return MACH_PORT_NULL;
    return m.port.name;
}

static int by_hand(void) {
    static mach_port_t port;
    pthread_t t;
    if ((port = helper()) == MACH_PORT_NULL) {
        port = new_port();
        if (port == MACH_PORT_NULL || pthread_create(&t, 0, fault_loop, &port) != 0) return 0;
        pthread_detach(t);
    }
    return thread_set_exception_ports(mach_thread_self(), EXC_MASK_BAD_ACCESS, port, (exception_behavior_t)(EXCEPTION_STATE | MACH_EXCEPTION_CODES),
                                      ARM_THREAD_STATE64) == KERN_SUCCESS;
}
#else
static int by_hand(void) { return 0; }
#endif

/* ---- the start and the end ---- */

static void put_memory(void) {
    const uintptr_t page = (uintptr_t)sysconf(_SC_PAGESIZE);
    const struct blit_cosim_window* w;
    uintptr_t elsewhere = 0;
    for (w = blit_cosim_windows; w->size && window_count < MOST; ++w) {
        const uintptr_t from = w->base & ~(page - 1);
        const uintptr_t to = (w->base + w->size + page - 1) & ~(page - 1);
        void* m;
        /* (two registers' windows in one page: the page is there already) */
        if (window_count && from >= windows[window_count - 1].base && to <= windows[window_count - 1].base + windows[window_count - 1].size) continue;
        /* (asked for there, not forced: what is there already stays) */
        m = mmap((void*)from, to - from, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
        if (m == MAP_FAILED) m = 0;
        if (m != (void*)from) elsewhere = from ? from : 1;
        windows[window_count].base = from, windows[window_count].size = to - from, windows[window_count].memory = (unsigned char*)m;
        ++window_count;
        if (from < lowest) lowest = from;
        if (to > highest) highest = to;
        if (!m) break;
    }
    if (elsewhere && (!windows[window_count - 1].memory || !by_hand())) {
        char text[200];
        snprintf(text, sizeof text, "no memory can be put at the registers' address 0x%llx on this machine: give them another base", (unsigned long long)(elsewhere == 1 ? 0 : elsewhere));
        say(text);
        _exit(2);
    }
}

static void path_of(char* path, size_t n, const char* name) {
    const char* dir = getenv("BLIT_COSIM_DIR");
    snprintf(path, n, "%s/%s", dir && *dir ? dir : blit_cosim_folder, name);
}

static int pipe_open(const char* name, int how) {
    char path[4096];
    path_of(path, sizeof path, name);
    return open(path, how | O_CLOEXEC);
}

static void leave(void) {
    if (over || to_design < 0 || !main_thread) return;
    settle();
    if (debt) run_clocks(debt);
    over = 1;
    {
        const struct ask a = an(QUIT);
        if (!whole(to_design, (void*)&a, sizeof a, 1)) return;
    }
}

__attribute__((constructor)) static void begin(void) {
    const char* d = getenv("BLIT_COSIM_DEBUG");
    const struct timespec ms = {0, 20 * 1000 * 1000};
    char gone[4096];
    int tries;
    if (to_design >= 0) return;
    main_thread = 1;
    debugged = d && *d == '1';
    late_mark = 0x5bd1e995u;
    signal(SIGPIPE, SIG_IGN);
    put_memory(); /* (before the pipes are open: a Mac's helper process is to have none of them) */
    path_of(gone, sizeof gone, "ended");
    /* (The simulator may still be starting: it is waited for, a minute,
     * but not one that has ended, as run.sh says with a file.) */
    for (tries = 0; (to_design = pipe_open("ask", O_WRONLY | O_NONBLOCK)) < 0 && (errno == ENXIO || errno == ENOENT || errno == EINTR); ++tries) {
        if (tries == 3000 || access(gone, F_OK) == 0) break;
        nanosleep(&ms, 0);
    }
    if (to_design < 0 || (from_design = pipe_open("told", O_RDONLY)) < 0) {
        say("no simulator is waiting for the firmware (blit starts both: \"Co-simulate the firmware and the design\")");
        _exit(2);
    }
    fcntl(to_design, F_SETFL, fcntl(to_design, F_GETFL) & ~O_NONBLOCK);
    ask_design(an(SYNC));
    atexit(leave);
}

/* ---- blit_cosim.h ---- */

void cosim_run(uint32_t clocks) {
    settle();
    if (clocks + debt) run_clocks(clocks + debt);
    debt = 0;
    interrupts();
}

void cosim_wait(void) {
    settle();
    if (debt) run_clocks(debt);
    debt = 0;
    if (last.lines | edges) run_clocks(1); /* (one that is there already: a clock, and it is taken) */
    while (!(last.lines | edges) && !over) run_clocks(100000);
    interrupts();
}

int cosim_irq_enable(int on) {
    const int was = irq_on;
    settle();
    irq_on = on != 0;
    interrupts();
    return was;
}

uint32_t cosim_irq_lines(void) { return last.lines | edges; }
int cosim_irq_line(void) { return irq_line; }

uint64_t cosim_time(void) {
    settle();
    if (debt) run_clocks(debt);
    debt = 0;
    return last.now;
}

#define BUS(bits)                                                       \
    uint##bits##_t cosim_read##bits(uintptr_t address) {                \
        uint##bits##_t v = 0;                                           \
        arrive(1);                                                      \
        transfer(READ, address, (unsigned char*)&v, sizeof v);          \
        return v;                                                       \
    }                                                                   \
    void cosim_write##bits(uintptr_t address, uint##bits##_t value) {   \
        arrive(1);                                                      \
        transfer(WRITE, address, (unsigned char*)&value, sizeof value); \
    }
BUS(8)
BUS(16)
BUS(32)
BUS(64)

__attribute__((used, noinline)) uint64_t blit_cosim_sync(void) {
    int was;
    if (busy || over || to_design < 0) return 0;
    if (late_size && memcmp(memory_of(late_at, 1), &late_mark, late_size < 4 ? late_size : 4) != 0) settle();
    /* (what the debugger asks is not a place for the firmware to stop again) */
    was = debugged;
    debugged = 0;
    if (debt) run_clocks(debt);
    debt = 0;
    ask_design(an(SYNC));
    debugged = was;
    return last.now;
}

/* ---- the compiler's calls ---- */

void __sanitizer_cov_trace_pc(void) { pass(1); }

void __tsan_init(void) { begin(); }
void __tsan_func_entry(void* pc) { (void)pc, pass(0); }
void __tsan_func_exit(void) { pass(0); }
void __tsan_vptr_update(void** at, void* value) { (void)at, (void)value; }
void __tsan_vptr_read(void** at) { (void)at; }
void __tsan_ignore_thread_begin(void) {}
void __tsan_ignore_thread_end(void) {}
void __tsan_read_range(void* p, unsigned long n) { hook_read(p, n, 0); }
void __tsan_write_range(void* p, unsigned long n) { hook_write(p, n, 0); }

#define HOOKS(n)                                                         \
    void __tsan_read##n(void* p) { hook_read(p, n, 0); }                 \
    void __tsan_write##n(void* p) { hook_write(p, n, 0); }               \
    void __tsan_unaligned_read##n(void* p) { hook_read(p, n, 0); }       \
    void __tsan_unaligned_write##n(void* p) { hook_write(p, n, 0); }     \
    void __tsan_volatile_read##n(void* p) { hook_read(p, n, 1); }        \
    void __tsan_volatile_write##n(void* p) { hook_write(p, n, 1); }      \
    void __tsan_unaligned_volatile_read##n(void* p) { hook_read(p, n, 1); } \
    void __tsan_unaligned_volatile_write##n(void* p) { hook_write(p, n, 1); }
HOOKS(1)
HOOKS(2)
HOOKS(4)
HOOKS(8)
HOOKS(16)

/* Whole blocks (clang's; GCC leaves them to the C library). */
static void* copied(void* to, const void* from, size_t n) {
    unsigned char *t, *f;
    if (!n || !main_thread) return memmove(to, from, n);
    arrive(1);
    f = memory_of((uintptr_t)from, (unsigned)n);
    t = memory_of((uintptr_t)to, (unsigned)n);
    if (f) transfer(READ, (uintptr_t)from, f, n);
    memmove(t ? (void*)t : to, f ? (const void*)f : from, n);
    if (t) transfer(WRITE, (uintptr_t)to, t, n);
    return to;
}
void* __tsan_memcpy(void* to, const void* from, size_t n) { return copied(to, from, n); }
void* __tsan_memmove(void* to, const void* from, size_t n) { return copied(to, from, n); }
void* __tsan_memset(void* to, int value, size_t n) {
    unsigned char* t;
    if (!n || !main_thread) return memset(to, value, n);
    arrive(1);
    t = memory_of((uintptr_t)to, (unsigned)n);
    memset(t ? (void*)t : to, value, n);
    if (t) transfer(WRITE, (uintptr_t)to, t, n);
    return to;
}

/* Atomics: the compiler has these carried out here, not only told of. */
static void* atomic_at(const volatile void* p, size_t n, int reads) {
    unsigned char* const m = main_thread ? memory_of((uintptr_t)p, (unsigned)n) : 0;
    pass(1);
    if (m && reads) transfer(READ, (uintptr_t)p, m, n);
    return m ? (void*)m : (void*)(uintptr_t)p;
}
static void atomic_put(const volatile void* p, size_t n) {
    unsigned char* const m = main_thread ? memory_of((uintptr_t)p, (unsigned)n) : 0;
    if (m) transfer(WRITE, (uintptr_t)p, m, n);
}
#define SEQ __ATOMIC_SEQ_CST
#define ATOMIC_CHANGE(bits, T, name)                                                  \
    T __tsan_atomic##bits##_##name(volatile T* p, T v, int order) {                   \
        const T was = __atomic_##name((T*)atomic_at(p, sizeof(T), 1), v, SEQ);        \
        (void)order;                                                                  \
        atomic_put(p, sizeof(T));                                                     \
        return was;                                                                   \
    }
#define ATOMICS(bits, T)                                                                          \
    T __tsan_atomic##bits##_load(const volatile T* p, int order) {                                \
        (void)order;                                                                              \
        return __atomic_load_n((T*)atomic_at(p, sizeof(T), 1), SEQ);                              \
    }                                                                                             \
    void __tsan_atomic##bits##_store(volatile T* p, T v, int order) {                             \
        (void)order;                                                                              \
        __atomic_store_n((T*)atomic_at(p, sizeof(T), 0), v, SEQ);                                 \
        atomic_put(p, sizeof(T));                                                                 \
    }                                                                                             \
    T __tsan_atomic##bits##_exchange(volatile T* p, T v, int order) {                             \
        const T was = __atomic_exchange_n((T*)atomic_at(p, sizeof(T), 1), v, SEQ);                \
        (void)order;                                                                              \
        atomic_put(p, sizeof(T));                                                                 \
        return was;                                                                               \
    }                                                                                             \
    ATOMIC_CHANGE(bits, T, fetch_add)                                                             \
    ATOMIC_CHANGE(bits, T, fetch_sub)                                                             \
    ATOMIC_CHANGE(bits, T, fetch_and)                                                             \
    ATOMIC_CHANGE(bits, T, fetch_or)                                                              \
    ATOMIC_CHANGE(bits, T, fetch_xor)                                                             \
    ATOMIC_CHANGE(bits, T, fetch_nand)                                                            \
    int __tsan_atomic##bits##_compare_exchange_strong(volatile T* p, T* c, T v, int a, int b) {   \
        const int did = __atomic_compare_exchange_n((T*)atomic_at(p, sizeof(T), 1), c, v, 0, SEQ, SEQ); \
        (void)a, (void)b;                                                                         \
        if (did) atomic_put(p, sizeof(T));                                                        \
        return did;                                                                               \
    }                                                                                             \
    int __tsan_atomic##bits##_compare_exchange_weak(volatile T* p, T* c, T v, int a, int b) {     \
        return __tsan_atomic##bits##_compare_exchange_strong(p, c, v, a, b);                      \
    }                                                                                             \
    T __tsan_atomic##bits##_compare_exchange_val(volatile T* p, T c, T v, int a, int b) {         \
        __tsan_atomic##bits##_compare_exchange_strong(p, &c, v, a, b);                            \
        return c;                                                                                 \
    }
ATOMICS(8, uint8_t)
ATOMICS(16, uint16_t)
ATOMICS(32, uint32_t)
ATOMICS(64, uint64_t)
void __tsan_atomic_thread_fence(int order) { (void)order, __atomic_thread_fence(SEQ); }
void __tsan_atomic_signal_fence(int order) { (void)order; }
