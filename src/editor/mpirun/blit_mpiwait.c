/* Where the ranks of an MPI program wait: blit's recorder.
 *
 * blit compiles this with the program's own mpicc and has the launcher put it
 * before the program's libraries (LD_PRELOAD; DYLD_INSERT_LIBRARIES on a
 * Mac), so it works with any MPI whose header it was compiled with. Each
 * function a rank can wait in is wrapped here and passed on to its PMPI_
 * name (a Fortran one, to the next library's of the same name), with the time
 * it took added to:
 *
 *   - the call's site: the function, and the address it was called from;
 *   - the round: from one operation of all the ranks to the next. Every
 *     rank has the same rounds, since MPI has all of them make those calls
 *     in the same order;
 *   - a slot of time since MPI started, for a program with no such rounds.
 *
 * Nothing grows without end: when the rounds are full, each two become one
 * (on every rank at the same one, as they have the same), and so the slots.
 * The rank writes $BLIT_MPI_WAITS/rank-N as it finalizes, or when it is
 * told to end, which is why the writing below calls nothing but write().
 * What it writes is read by src/editor/mpiwait.cpp.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dlfcn.h>
#include <fcntl.h>
#include <mpi.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#if MPI_VERSION < 3
#error "blit's recorder needs an MPI of version 3 or later"
#endif

enum { kSites = 2048, kSlots = 512, kTouched = 16, kPath = 512 };

struct site {
    const char *name; /* (null: free) */
    uintptr_t at;
    char module[kPath];
    uint64_t offset, calls, ns, most;
};
struct round_ {
    uint64_t leave, wait, other; /* when its last operation was over; waited in those; and in all else before them */
    uint64_t top_ns;
    int site, top; /* the operation's; where most of `other` was (-1: nowhere) */
};
struct slot {
    uint64_t ns, top_ns;
    int top;
};
struct call {
    uint64_t start;
    int counted;
};

static struct site sites[kSites];
static struct slot slots[kSlots];
static struct round_ *rounds;
static size_t round_count, round_most, round_joined = 1, in_round;
static struct {
    int site;
    uint64_t ns;
} touched[kTouched];
static int touched_count;
static uint64_t t0, slot_width = 1u << 20, other_ns, threads_left_out;
static volatile int on, done;
static int world_rank, world_size;
static pthread_t owner;
static __thread int depth;
static char out_path[kPath];

static uint64_t now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
}

/* ---- the file */

static char text[1 << 14];
static size_t text_len;
static int text_fd = -1;

static void flush(void) {
    size_t at = 0;
    while (at < text_len) {
        const ssize_t n = write(text_fd, text + at, text_len - at);
        if (n <= 0) break;
        at += (size_t)n;
    }
    text_len = 0;
}
static void put(const char *s) {
    for (; *s; ++s) {
        if (text_len == sizeof text) flush();
        text[text_len++] = *s;
    }
}
static void put_n(uint64_t n) {
    char d[24];
    int i = (int)sizeof d - 1;
    d[i] = 0;
    do d[--i] = (char)('0' + n % 10);
    while (n /= 10);
    put(" ");
    put(d + i);
}
static void put_i(int n) {
    if (n < 0) put(" -");
    else put_n((uint64_t)n);
}

static void finish(void) {
    size_t i;
    const uint64_t span = now() - t0;
    if (!on || done) return;
    done = 1;
    text_fd = open(out_path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (text_fd < 0) return;
    put("blit-mpi 1\nrank"), put_i(world_rank), put_i(world_size);
    put("\nspan"), put_n(span);
    put("\nthreads"), put_n(threads_left_out);
    put("\njoined"), put_n(round_joined);
    for (i = 0; i < kSites; ++i)
        if (sites[i].name) {
            put("\nsite"), put_n(i), put_n(sites[i].calls), put_n(sites[i].ns), put_n(sites[i].most), put_n(sites[i].offset);
            put(" "), put(sites[i].name), put(" "), put(sites[i].module);
        }
    for (i = 0; i < round_count + (in_round != 0); ++i) {
        const struct round_ *r = &rounds[i];
        put("\nr"), put_n(r->leave), put_n(r->wait), put_n(r->other), put_i(r->site), put_i(r->top), put_n(r->top_ns);
    }
    put("\nslots"), put_n(slot_width);
    for (i = 0; i < kSlots && i <= span / slot_width; ++i) put("\ns"), put_n(slots[i].ns), put_i(slots[i].top);
    put("\nend\n");
    flush();
    close(text_fd);
}

/* (SIGUSR1 is what blit's Stop sends, as launchers pass that one on to every
 * rank and give it time: the end comes after it.) */
static void told_to_end(int sig) {
    finish();
    if (sig == SIGUSR1) return;
    signal(sig, SIG_DFL);
    raise(sig);
}

/* ---- the counting */

static int site_of(const char *name, void *from) {
    const uintptr_t at = (uintptr_t)from - 1; /* (in the call, not after it) */
    size_t i = (at ^ at >> 13) % kSites, tried;
    for (tried = 0; tried < kSites - 1; ++tried, i = (i + 1) % kSites) {
        if (!sites[i].name) {
            Dl_info in;
            if (dladdr((void *)at, &in) && in.dli_fname) {
                /* (the program itself may be named as it was typed) */
                char full[4096];
                const char *path = in.dli_fname[0] == '/' ? in.dli_fname : realpath(in.dli_fname, full);
                strncpy(sites[i].module, path ? path : in.dli_fname, kPath - 1);
                sites[i].offset = at - (uintptr_t)in.dli_fbase;
            } else {
                strcpy(sites[i].module, "?");
                sites[i].offset = at;
            }
            sites[i].at = at;
            sites[i].name = name;
            return (int)i;
        }
        if (sites[i].at == at && !strcmp(sites[i].name, name)) return (int)i;
    }
    return (int)i;
}

static void into_slots(uint64_t from, uint64_t to, int site) {
    while (to / slot_width >= kSlots) {
        int i;
        for (i = 0; i < kSlots / 2; ++i) {
            const struct slot a = slots[2 * i], b = slots[2 * i + 1];
            slots[i] = a.top_ns >= b.top_ns ? a : b;
            slots[i].ns = a.ns + b.ns;
        }
        memset(slots + kSlots / 2, 0, sizeof slots / 2);
        for (i = kSlots / 2; i < kSlots; ++i) slots[i].top = -1;
        slot_width *= 2;
    }
    while (from < to) {
        struct slot *s = &slots[from / slot_width];
        const uint64_t end = (from / slot_width + 1) * slot_width, part = (end < to ? end : to) - from;
        s->ns += part;
        if (part > s->top_ns) s->top_ns = part, s->top = site;
        from += part;
    }
}

static void close_round(uint64_t leave, uint64_t wait, int site) {
    struct round_ *r;
    int i;
    if (!rounds) return;
    if (round_count == round_most) {
        for (i = 0; (size_t)i < round_most / 2; ++i) {
            const struct round_ a = rounds[2 * i], b = rounds[2 * i + 1];
            r = &rounds[i];
            *r = a.top_ns >= b.top_ns ? a : b;
            r->leave = b.leave, r->wait = a.wait + b.wait, r->other = a.other + b.other;
            r->site = b.site;
        }
        round_count /= 2, round_joined *= 2;
    }
    r = &rounds[round_count];
    if (!in_round) memset(r, 0, sizeof *r), r->top = -1;
    r->leave = leave, r->wait += wait, r->other += other_ns, r->site = site;
    for (i = 0; i < touched_count; ++i)
        if (touched[i].ns > r->top_ns) r->top_ns = touched[i].ns, r->top = touched[i].site;
    touched_count = 0, other_ns = 0;
    if (++in_round == round_joined) in_round = 0, ++round_count;
}

static struct call enter(void) {
    struct call c = {0, 0};
    if (!on || done || depth++) return c;
    if (!pthread_equal(owner, pthread_self())) {
        __atomic_fetch_add(&threads_left_out, 1, __ATOMIC_RELAXED);
        return c;
    }
    c.counted = 1, c.start = now();
    return c;
}

/* all: an operation of every rank's. */
static void leave(struct call c, const char *name, void *from, int all) {
    uint64_t end, took;
    int s;
    if (!on || done) return;
    --depth;
    if (!c.counted) return;
    end = now(), took = end - c.start;
    s = site_of(name, from);
    ++sites[s].calls, sites[s].ns += took;
    if (took > sites[s].most) sites[s].most = took;
    into_slots(c.start - t0, end - t0, s);
    if (all) {
        close_round(end - t0, took, s);
    } else {
        int i = 0;
        other_ns += took;
        while (i < touched_count && touched[i].site != s) ++i;
        if (i == touched_count && i < kTouched) touched[i].site = s, touched[i].ns = 0, ++touched_count;
        if (i < kTouched) touched[i].ns += took;
    }
}

static int all_ranks(MPI_Comm comm) {
    int n = 0, inter = 0;
    if (!on || depth != 1) return 0;
    if (comm == MPI_COMM_WORLD) return 1;
    if (comm == MPI_COMM_NULL) return 0;
    PMPI_Comm_test_inter(comm, &inter);
    if (inter) return 0;
    PMPI_Comm_size(comm, &n);
    return n == world_size;
}

static void begin(void) {
    const char *dir = getenv("BLIT_MPI_WAITS");
    static const int ends[] = {SIGTERM, SIGINT, SIGUSR1};
    size_t i;
    if (on || done || !dir || strlen(dir) + 32 > sizeof out_path) return;
    PMPI_Comm_rank(MPI_COMM_WORLD, &world_rank);
    PMPI_Comm_size(MPI_COMM_WORLD, &world_size);
    text_len = 0;
    put(dir), put("/rank-");
    {
        char d[16];
        int k = (int)sizeof d - 1, n = world_rank;
        d[k] = 0;
        do d[--k] = (char)('0' + n % 10);
        while (n /= 10);
        put(d + k);
    }
    memcpy(out_path, text, text_len), out_path[text_len] = 0, text_len = 0;
    round_most = (size_t)(1 << 20) / (size_t)world_size;
    round_most = round_most < 1024 ? 1024 : round_most > 1 << 17 ? 1 << 17 : round_most & ~(size_t)1;
    rounds = malloc(round_most * sizeof *rounds);
    for (i = 0; i < kSlots; ++i) slots[i].top = -1;
    owner = pthread_self();
    for (i = 0; i < sizeof ends / sizeof *ends; ++i) {
        struct sigaction was;
        if (!sigaction(ends[i], NULL, &was) && !(was.sa_flags & SA_SIGINFO) && was.sa_handler == SIG_DFL) signal(ends[i], told_to_end);
    }
    PMPI_Barrier(MPI_COMM_WORLD); /* (so that every rank's time starts at about the same moment) */
    t0 = now();
    on = 1;
}

/* MPI_Finalize waits for every rank: seen as a last operation of them all. */
static void last(const char *name, void *from) {
    int over = 0;
    struct call c;
    if (!on || done || !pthread_equal(owner, pthread_self())) return;
    PMPI_Finalized(&over);
    if (over) return;
    c = enter();
    PMPI_Barrier(MPI_COMM_WORLD);
    leave(c, name, from, 1);
    finish();
}

__attribute__((destructor)) static void gone(void) { finish(); }

/* ---- the C functions */

#if defined(__APPLE__)
#define NAMED(name) blit_##name
#define TAKE(name)                                                                                              \
    __attribute__((used, section("__DATA,__interpose"))) static const struct { const void *mine, *its; } take_##name = { \
        (const void *)(uintptr_t)&blit_##name, (const void *)(uintptr_t)&name};
#else
#define NAMED(name) name
#define TAKE(name)
#endif

#define WRAP(name, params, args, ALL)                                 \
    int NAMED(name) params;                                           \
    int NAMED(name) params {                                          \
        const struct call c = enter();                                \
        const int all = ALL;                                          \
        const int result = P##name args;                              \
        leave(c, #name, __builtin_return_address(0), all);            \
        return result;                                                \
    }                                                                 \
    TAKE(name)

#define T MPI_Datatype
#define COMM MPI_Comm comm

int NAMED(MPI_Init)(int *argc, char ***argv);
int NAMED(MPI_Init)(int *argc, char ***argv) {
    const int result = PMPI_Init(argc, argv);
    if (result == MPI_SUCCESS) begin();
    return result;
}
TAKE(MPI_Init)
int NAMED(MPI_Init_thread)(int *argc, char ***argv, int required, int *provided);
int NAMED(MPI_Init_thread)(int *argc, char ***argv, int required, int *provided) {
    const int result = PMPI_Init_thread(argc, argv, required, provided);
    if (result == MPI_SUCCESS) begin();
    return result;
}
TAKE(MPI_Init_thread)
int NAMED(MPI_Finalize)(void);
int NAMED(MPI_Finalize)(void) {
    last("MPI_Finalize", __builtin_return_address(0));
    return PMPI_Finalize();
}
TAKE(MPI_Finalize)
int NAMED(MPI_Abort)(MPI_Comm comm, int code);
int NAMED(MPI_Abort)(MPI_Comm comm, int code) {
    finish();
    return PMPI_Abort(comm, code);
}
TAKE(MPI_Abort)

WRAP(MPI_Barrier, (COMM), (comm), all_ranks(comm))
WRAP(MPI_Wait, (MPI_Request * r, MPI_Status *s), (r, s), 0)
WRAP(MPI_Waitall, (int n, MPI_Request r[], MPI_Status s[]), (n, r, s), 0)
WRAP(MPI_Waitany, (int n, MPI_Request r[], int *i, MPI_Status *s), (n, r, i, s), 0)
WRAP(MPI_Waitsome, (int n, MPI_Request r[], int *m, int i[], MPI_Status s[]), (n, r, m, i, s), 0)
WRAP(MPI_Probe, (int from, int tag, COMM, MPI_Status *s), (from, tag, comm, s), 0)
WRAP(MPI_Mprobe, (int from, int tag, COMM, MPI_Message *m, MPI_Status *s), (from, tag, comm, m, s), 0)
WRAP(MPI_Comm_dup, (COMM, MPI_Comm *made), (comm, made), all_ranks(comm))
WRAP(MPI_Comm_split, (COMM, int colour, int key, MPI_Comm *made), (comm, colour, key, made), all_ranks(comm))
WRAP(MPI_Win_fence, (int how, MPI_Win w), (how, w), 0)
WRAP(MPI_Win_lock, (int kind, int rank, int how, MPI_Win w), (kind, rank, how, w), 0)
WRAP(MPI_Win_lock_all, (int how, MPI_Win w), (how, w), 0)
WRAP(MPI_Win_unlock, (int rank, MPI_Win w), (rank, w), 0)
WRAP(MPI_Win_unlock_all, (MPI_Win w), (w), 0)
WRAP(MPI_Win_flush, (int rank, MPI_Win w), (rank, w), 0)
WRAP(MPI_Win_flush_all, (MPI_Win w), (w), 0)
WRAP(MPI_Win_start, (MPI_Group g, int how, MPI_Win w), (g, how, w), 0)
WRAP(MPI_Win_complete, (MPI_Win w), (w), 0)
WRAP(MPI_Win_wait, (MPI_Win w), (w), 0)
WRAP(MPI_File_open, (COMM, const char *name, int how, MPI_Info info, MPI_File *f), (comm, name, how, info, f), all_ranks(comm))
WRAP(MPI_File_close, (MPI_File * f), (f), 0)

/* Those that count what they move: each once with an int, and again with an
 * MPI_Count (and MPI_Aint displacements), which MPI 4 calls NAME_c. */
#define COUNTED(_, N, D)                                                                                                                                     \
    WRAP(MPI_Bcast##_, (void *b, N n, T t, int root, COMM), (b, n, t, root, comm), all_ranks(comm))                                                          \
    WRAP(MPI_Reduce##_, (const void *b, void *to, N n, T t, MPI_Op op, int root, COMM), (b, to, n, t, op, root, comm), all_ranks(comm))                      \
    WRAP(MPI_Allreduce##_, (const void *b, void *to, N n, T t, MPI_Op op, COMM), (b, to, n, t, op, comm), all_ranks(comm))                                   \
    WRAP(MPI_Scan##_, (const void *b, void *to, N n, T t, MPI_Op op, COMM), (b, to, n, t, op, comm), all_ranks(comm))                                        \
    WRAP(MPI_Exscan##_, (const void *b, void *to, N n, T t, MPI_Op op, COMM), (b, to, n, t, op, comm), all_ranks(comm))                                      \
    WRAP(MPI_Reduce_scatter##_, (const void *b, void *to, const N n[], T t, MPI_Op op, COMM), (b, to, n, t, op, comm), all_ranks(comm))                      \
    WRAP(MPI_Reduce_scatter_block##_, (const void *b, void *to, N n, T t, MPI_Op op, COMM), (b, to, n, t, op, comm), all_ranks(comm))                        \
    WRAP(MPI_Gather##_, (const void *b, N n, T t, void *to, N m, T u, int root, COMM), (b, n, t, to, m, u, root, comm), all_ranks(comm))                     \
    WRAP(MPI_Gatherv##_, (const void *b, N n, T t, void *to, const N m[], const D d[], T u, int root, COMM), (b, n, t, to, m, d, u, root, comm), all_ranks(comm)) \
    WRAP(MPI_Scatter##_, (const void *b, N n, T t, void *to, N m, T u, int root, COMM), (b, n, t, to, m, u, root, comm), all_ranks(comm))                    \
    WRAP(MPI_Scatterv##_, (const void *b, const N n[], const D d[], T t, void *to, N m, T u, int root, COMM), (b, n, d, t, to, m, u, root, comm), all_ranks(comm)) \
    WRAP(MPI_Allgather##_, (const void *b, N n, T t, void *to, N m, T u, COMM), (b, n, t, to, m, u, comm), all_ranks(comm))                                  \
    WRAP(MPI_Allgatherv##_, (const void *b, N n, T t, void *to, const N m[], const D d[], T u, COMM), (b, n, t, to, m, d, u, comm), all_ranks(comm))         \
    WRAP(MPI_Alltoall##_, (const void *b, N n, T t, void *to, N m, T u, COMM), (b, n, t, to, m, u, comm), all_ranks(comm))                                   \
    WRAP(MPI_Alltoallv##_, (const void *b, const N n[], const D d[], T t, void *to, const N m[], const D e[], T u, COMM), (b, n, d, t, to, m, e, u, comm), all_ranks(comm)) \
    WRAP(MPI_Alltoallw##_, (const void *b, const N n[], const D d[], const T t[], void *to, const N m[], const D e[], const T u[], COMM), (b, n, d, t, to, m, e, u, comm), all_ranks(comm)) \
    WRAP(MPI_Neighbor_allgather##_, (const void *b, N n, T t, void *to, N m, T u, COMM), (b, n, t, to, m, u, comm), 0)                                       \
    WRAP(MPI_Neighbor_allgatherv##_, (const void *b, N n, T t, void *to, const N m[], const D d[], T u, COMM), (b, n, t, to, m, d, u, comm), 0)              \
    WRAP(MPI_Neighbor_alltoall##_, (const void *b, N n, T t, void *to, N m, T u, COMM), (b, n, t, to, m, u, comm), 0)                                        \
    WRAP(MPI_Neighbor_alltoallv##_, (const void *b, const N n[], const D d[], T t, void *to, const N m[], const D e[], T u, COMM), (b, n, d, t, to, m, e, u, comm), 0) \
    WRAP(MPI_Send##_, (const void *b, N n, T t, int to, int tag, COMM), (b, n, t, to, tag, comm), 0)                                                         \
    WRAP(MPI_Ssend##_, (const void *b, N n, T t, int to, int tag, COMM), (b, n, t, to, tag, comm), 0)                                                        \
    WRAP(MPI_Rsend##_, (const void *b, N n, T t, int to, int tag, COMM), (b, n, t, to, tag, comm), 0)                                                        \
    WRAP(MPI_Recv##_, (void *b, N n, T t, int from, int tag, COMM, MPI_Status *s), (b, n, t, from, tag, comm, s), 0)                                         \
    WRAP(MPI_Mrecv##_, (void *b, N n, T t, MPI_Message *m, MPI_Status *s), (b, n, t, m, s), 0)                                                               \
    WRAP(MPI_Sendrecv##_, (const void *b, N n, T t, int to, int tag, void *c_, N m, T u, int from, int tag2, COMM, MPI_Status *s), (b, n, t, to, tag, c_, m, u, from, tag2, comm, s), 0) \
    WRAP(MPI_Sendrecv_replace##_, (void *b, N n, T t, int to, int tag, int from, int tag2, COMM, MPI_Status *s), (b, n, t, to, tag, from, tag2, comm, s), 0) \
    WRAP(MPI_File_read_all##_, (MPI_File f, void *b, N n, T t, MPI_Status *s), (f, b, n, t, s), 0)                                                           \
    WRAP(MPI_File_write_all##_, (MPI_File f, const void *b, N n, T t, MPI_Status *s), (f, b, n, t, s), 0)                                                    \
    WRAP(MPI_File_read_at_all##_, (MPI_File f, MPI_Offset at, void *b, N n, T t, MPI_Status *s), (f, at, b, n, t, s), 0)                                     \
    WRAP(MPI_File_write_at_all##_, (MPI_File f, MPI_Offset at, const void *b, N n, T t, MPI_Status *s), (f, at, b, n, t, s), 0)

COUNTED(, int, int)
#if MPI_VERSION >= 4
COUNTED(_c, MPI_Count, MPI_Aint)
#endif

/* ---- the Fortran ones: mpif.h's and `use mpi`'s names (NAME_), and `use
 * mpi_f08`'s (NAME_f08_; where a buffer is described, NAME_f08ts_). Every
 * argument is an address, so each is passed on as it came. */
#if !defined(__APPLE__) && !defined(BLIT_MPI_NO_FORTRAN)

#define F2 (void *a, void *b)
#define F3 (void *a, void *b, void *c)
#define F4 (void *a, void *b, void *c, void *d)
#define F5 (void *a, void *b, void *c, void *d, void *e)
#define F6 (void *a, void *b, void *c, void *d, void *e, void *f)
#define F7 (void *a, void *b, void *c, void *d, void *e, void *f, void *g)
#define F8 (void *a, void *b, void *c, void *d, void *e, void *f, void *g, void *h)
#define F9 (void *a, void *b, void *c, void *d, void *e, void *f, void *g, void *h, void *i)
#define F10 (void *a, void *b, void *c, void *d, void *e, void *f, void *g, void *h, void *i, void *j)
#define F13 (void *a, void *b, void *c, void *d, void *e, void *f, void *g, void *h, void *i, void *j, void *k, void *l, void *m)
#define A2 (a, b)
#define A3 (a, b, c)
#define A4 (a, b, c, d)
#define A5 (a, b, c, d, e)
#define A6 (a, b, c, d, e, f)
#define A7 (a, b, c, d, e, f, g)
#define A8 (a, b, c, d, e, f, g, h)
#define A9 (a, b, c, d, e, f, g, h, i)
#define A10 (a, b, c, d, e, f, g, h, i, j)
#define A13 (a, b, c, d, e, f, g, h, i, j, k, l, m)

static void next(void *into, const char *name) {
    void *const found = dlsym(RTLD_NEXT, name);
    memcpy(into, &found, sizeof found);
}
static int all_of(const void *comm) { return all_ranks(PMPI_Comm_f2c(*(const MPI_Fint *)comm)); }

#define FORTRAN1(symbol, said, n, ALL)                        \
    void symbol F##n;                                         \
    void symbol F##n {                                        \
        static void(*its) F##n;                               \
        const struct call was = enter();                      \
        const int all = ALL;                                  \
        if (!its) next(&its, #symbol);                        \
        its A##n;                                             \
        leave(was, said, __builtin_return_address(0), all);   \
    }
#define FORTRAN(lower, said, n, ALL)              \
    FORTRAN1(lower##_, said, n, ALL)              \
    FORTRAN1(lower##_f08_, said, n, ALL)          \
    FORTRAN1(lower##_f08ts_, said, n, ALL)

FORTRAN(mpi_barrier, "MPI_Barrier", 2, all_of(a))
FORTRAN(mpi_bcast, "MPI_Bcast", 6, all_of(e))
FORTRAN(mpi_reduce, "MPI_Reduce", 8, all_of(g))
FORTRAN(mpi_allreduce, "MPI_Allreduce", 7, all_of(f))
FORTRAN(mpi_scan, "MPI_Scan", 7, all_of(f))
FORTRAN(mpi_exscan, "MPI_Exscan", 7, all_of(f))
FORTRAN(mpi_reduce_scatter, "MPI_Reduce_scatter", 7, all_of(f))
FORTRAN(mpi_reduce_scatter_block, "MPI_Reduce_scatter_block", 7, all_of(f))
FORTRAN(mpi_gather, "MPI_Gather", 9, all_of(h))
FORTRAN(mpi_gatherv, "MPI_Gatherv", 10, all_of(i))
FORTRAN(mpi_scatter, "MPI_Scatter", 9, all_of(h))
FORTRAN(mpi_scatterv, "MPI_Scatterv", 10, all_of(i))
FORTRAN(mpi_allgather, "MPI_Allgather", 8, all_of(g))
FORTRAN(mpi_allgatherv, "MPI_Allgatherv", 9, all_of(h))
FORTRAN(mpi_alltoall, "MPI_Alltoall", 8, all_of(g))
FORTRAN(mpi_alltoallv, "MPI_Alltoallv", 10, all_of(i))
FORTRAN(mpi_alltoallw, "MPI_Alltoallw", 10, all_of(i))
FORTRAN(mpi_send, "MPI_Send", 7, 0)
FORTRAN(mpi_ssend, "MPI_Ssend", 7, 0)
FORTRAN(mpi_rsend, "MPI_Rsend", 7, 0)
FORTRAN(mpi_recv, "MPI_Recv", 8, 0)
FORTRAN(mpi_sendrecv, "MPI_Sendrecv", 13, 0)
FORTRAN(mpi_sendrecv_replace, "MPI_Sendrecv_replace", 10, 0)
FORTRAN(mpi_wait, "MPI_Wait", 3, 0)
FORTRAN(mpi_waitall, "MPI_Waitall", 4, 0)
FORTRAN(mpi_waitany, "MPI_Waitany", 5, 0)
FORTRAN(mpi_waitsome, "MPI_Waitsome", 6, 0)
FORTRAN(mpi_probe, "MPI_Probe", 5, 0)
FORTRAN(mpi_win_fence, "MPI_Win_fence", 3, 0)

#define FORTRAN_START(symbol, n)          \
    void symbol F##n;                     \
    void symbol F##n {                    \
        static void(*its) F##n;           \
        int up = 0;                       \
        if (!its) next(&its, #symbol);    \
        its A##n;                         \
        PMPI_Initialized(&up);            \
        if (up) begin();                  \
    }
#define F1 (void *a)
#define A1 (a)
FORTRAN_START(mpi_init_, 1)
FORTRAN_START(mpi_init_f08_, 1)
FORTRAN_START(mpi_init_thread_, 3)
FORTRAN_START(mpi_init_thread_f08_, 3)

#define FORTRAN_END(symbol)                                   \
    void symbol F1;                                           \
    void symbol F1 {                                          \
        static void(*its) F1;                                 \
        last("MPI_Finalize", __builtin_return_address(0));    \
        if (!its) next(&its, #symbol);                        \
        its(a);                                               \
    }
FORTRAN_END(mpi_finalize_)
FORTRAN_END(mpi_finalize_f08_)
#endif
