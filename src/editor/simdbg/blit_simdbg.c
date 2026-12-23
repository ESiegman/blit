/* The simulator's side of blit's debugger (blit writes this file: it is made
 * again at each run). The design's sources call it before each statement;
 * where blit has asked to stop, it holds the simulator there, inside the
 * call, says where it is and answers what is asked of the design through
 * VPI, until it is told to go on. Lines of text each way, over two pipes in
 * $BLIT_SIM_DIR, whose file `sites` says which process, function or task
 * each statement is of. Called through DPI, or through VPI ($blit_at) where
 * BLIT_SIM_VPI is defined, for a simulator with no DPI. Verilator's is built
 * with BLIT_SIM_VERILATOR. */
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
#include <sys/mman.h>
#include <unistd.h>

#include <vpi_user.h>
#ifndef BLIT_SIM_VPI
#include <svdpi.h>
#endif
#ifdef BLIT_SIM_VERILATOR /* (which compiles this as C++) */
#include <verilated.h>
#endif

typedef struct { int sub, first; } owner_t;
typedef struct { int owner, calls, ncalls; } site_t;
typedef struct { int site; void* scope; } place_t;
typedef struct { int owner, site; void* scope; } process_t;

static int asks = -1, tells = -1, ready, nsites, nowners;
static owner_t* owners;
static site_t* sites;
static int* calls;
static unsigned char* armed;
static int every;
static volatile unsigned char* flag; /* (blit wants the simulator to hold at its next statement) */
static unsigned char no_flag;
static place_t last, *callers;
static process_t* processes; /* (a table by owner and scope: where each was last) */
static size_t held, room;
static int here = -1; /* (the statement being told of: blit_at's, then blit_stop's) */
static void* here_scope;

/* ---- what is said to blit ---- */

static char* out;
static size_t out_n, out_room;

static void say(const char* s, size_t n) {
    if (out_n + n > out_room) {
        out_room = (out_n + n) * 2 + 4096;
        out = (char*)realloc(out, out_room);
        if (!out) abort();
    }
    memcpy(out + out_n, s, n);
    out_n += n;
}

static void says(const char* s) { say(s, strlen(s)); }

/* (a field: no tab and no end of line in it) */
static void says_field(const char* s) {
    for (; s && *s; ++s) {
        if (*s == '\t') says("\\t");
        else if (*s == '\n') says("\\n");
        else if (*s == '\\') says("\\\\");
        else say(s, 1);
    }
}

static void says_u64(uint64_t v) {
    char b[24];
    snprintf(b, sizeof b, "%llu", (unsigned long long)v);
    says(b);
}

static void send_all(void) {
    size_t at = 0;
    while (at < out_n) {
        const ssize_t k = write(tells, out + at, out_n - at);
        if (k > 0) at += (size_t)k;
        else if (errno != EINTR) break; /* (blit is gone: the next thing read says so) */
    }
    out_n = 0;
}

/* A line from blit, without its end (null: it is gone). */
static char* hear(void) {
    static char *line, buf[4096];
    static size_t line_room, buf_n, buf_at;
    size_t n = 0;
    for (;;) {
        if (buf_at == buf_n) {
            const ssize_t k = read(asks, buf, sizeof buf);
            if (k < 0 && errno == EINTR) continue;
            if (k <= 0) return 0;
            buf_n = (size_t)k, buf_at = 0;
        }
        if (n + 1 >= line_room) {
            line_room = line_room * 2 + 256;
            line = (char*)realloc(line, line_room);
            if (!line) abort();
        }
        if (buf[buf_at] == '\n') {
            ++buf_at;
            line[n] = 0;
            return line;
        }
        line[n++] = buf[buf_at++];
    }
}

/* ---- the design, by VPI ---- */

static uint64_t now(void) {
    s_vpi_time t;
    t.type = vpiSimTime;
    t.high = t.low = 0;
    vpi_get_time(0, &t);
    return (uint64_t)(uint32_t)t.high << 32 | (uint32_t)t.low;
}

static void says_value(vpiHandle h) {
    s_vpi_value v;
    const int type = vpi_get(vpiType, h);
    int size;
    v.format = vpiObjTypeVal;
    if (type == vpiRealVar || (type == vpiParameter && vpi_get(vpiConstType, h) == vpiRealConst)) {
        char b[40];
        v.format = vpiRealVal;
        vpi_get_value(h, &v);
        snprintf(b, sizeof b, "r%.17g", v.value.real);
        says(b);
        return;
    }
#ifdef vpiStringVar
    if (type == vpiStringVar || (type == vpiParameter && vpi_get(vpiConstType, h) == vpiStringConst)) {
#else
    if (type == vpiParameter && vpi_get(vpiConstType, h) == vpiStringConst) {
#endif
        v.format = vpiStringVal;
        v.value.str = 0;
        vpi_get_value(h, &v);
        says("s");
        says_field(v.value.str ? v.value.str : "");
        return;
    }
    size = vpi_get(vpiSize, h);
    if (size > 4096) return; /* (too long to show) */
    v.format = vpiBinStrVal;
    v.value.str = 0;
    vpi_get_value(h, &v);
    if (v.format == vpiBinStrVal && v.value.str) says("b"), says_field(v.value.str);
}

static int is_scope(int type) {
    return type == vpiModule || type == vpiNamedBegin || type == vpiNamedFork
#ifdef vpiGenScope
           || type == vpiGenScope
#endif
        ;
}

static int range_end(vpiHandle h, int which) {
    vpiHandle r = vpi_handle(which, h);
    s_vpi_value v;
    if (!r) return which == vpiLeftRange ? vpi_get(vpiSize, h) - 1 : 0;
    v.format = vpiIntVal;
    v.value.integer = 0;
    vpi_get_value(r, &v);
    return v.value.integer;
}

/* kind, name, type, how many, from, to, value; a tab between */
static void says_object(char kind, vpiHandle h, int value) {
    const char* name = vpi_get_str(vpiName, h);
    char b[80];
    if (!name) return;
    b[0] = kind, b[1] = '\t', b[2] = 0;
    says(b), says_field(name);
    says("\t");
    { /* (vpi_get_str's answer lasts to the next call) */
        const char* type = vpi_get_str(vpiType, h);
        says_field(type ? type : "");
    }
    if (kind == 'I' || kind == 'G') {
        const char* def = kind == 'I' ? vpi_get_str(vpiDefName, h) : 0;
        says("\t\t\t\t"), says_field(def ? def : ""), says("\n");
        return;
    }
    snprintf(b, sizeof b, "\t%d\t%d\t%d\t", vpi_get(vpiSize, h), range_end(h, vpiLeftRange), range_end(h, vpiRightRange));
    says(b);
    if (value) says_value(h);
    says("\n");
}

static vpiHandle find(const char* path) {
    vpiHandle h = vpi_handle_by_name((PLI_BYTE8*)(uintptr_t)path, 0);
    return h;
}

static void list(const char* path) {
    static const int kinds[] = {vpiParameter, vpiNet, vpiReg, vpiIntegerVar, vpiTimeVar, vpiRealVar,
#ifdef vpiStringVar
                                vpiStringVar,
#endif
#ifdef vpiVariables
                                vpiVariables,
#endif
                                vpiMemory};
    vpiHandle scope = *path ? find(path) : 0, i, h;
    size_t k;
    if (*path && !scope) return;
    if (scope)
        for (k = 0; k < sizeof kinds / sizeof *kinds; ++k) {
            if (!(i = vpi_iterate(kinds[k], scope))) continue;
            while ((h = vpi_scan(i))) {
                const int type = vpi_get(vpiType, h);
                const int array = type == vpiMemory || type == vpiNetArray
#ifdef vpiRegArray
                                  || type == vpiRegArray
#endif
                    ;
                says_object(array ? 'M' : type == vpiParameter ? 'P' : 'S', h, !array);
            }
        }
    if ((i = vpi_iterate(vpiModule, scope)))
        while ((h = vpi_scan(i))) says_object('I', h, 0);
    if (scope && (i = vpi_iterate(vpiInternalScope, scope)))
        while ((h = vpi_scan(i))) {
            const int type = vpi_get(vpiType, h);
            if (type != vpiModule && is_scope(type)) says_object('G', h, 0);
        }
}

/* An array's elements, from the `from`th, `n` of them. */
static void elements(const char* path, int from, int n) {
    static const int kinds[] = {vpiMemoryWord, vpiReg, vpiNet};
    vpiHandle a = find(path), i = 0, h;
    size_t k;
    int at = 0;
    if (!a) return;
    for (k = 0; !i && k < sizeof kinds / sizeof *kinds; ++k) i = vpi_iterate(kinds[k], a);
    if (!i) return;
    while ((h = vpi_scan(i))) {
        if (at++ < from) continue;
        if (at > from + n) {
            vpi_free_object(i);
            break;
        }
        says_object('S', h, 1);
    }
}

/* ---- where the simulation is ---- */

static const char* scope_name(void* s) {
#ifdef BLIT_SIM_VPI
    return s ? vpi_get_str(vpiFullName, (vpiHandle)s) : "";
#else
    return s ? svGetNameFromScope((svScope)s) : "";
#endif
}

static void says_place(const char* what, int site, void* scope) {
    const char* name;
    says(what), says("\t"), says_u64((uint64_t)site), says("\t");
    name = scope_name(scope);
    says_field(name ? name : "");
}

static void read_sites(const char* dir) {
    char path[4096];
    FILE* f;
    int i, n = 0, all = 0;
    snprintf(path, sizeof path, "%s/sites", dir);
    f = fopen(path, "r");
    if (!f || fscanf(f, "%d %d %d", &nowners, &nsites, &all) != 3) {
        fprintf(stderr, "blit: cannot read %s\n", path);
        exit(1);
    }
    owners = (owner_t*)calloc((size_t)nowners + 1, sizeof *owners);
    callers = (place_t*)calloc((size_t)nowners + 1, sizeof *callers);
    sites = (site_t*)calloc((size_t)nsites + 1, sizeof *sites);
    armed = (unsigned char*)calloc((size_t)nsites + 1, 1);
    calls = (int*)calloc((size_t)all + 1, sizeof *calls);
    if (!owners || !callers || !sites || !armed || !calls) abort();
    for (i = 0; i < nowners; ++i) {
        callers[i].site = -1;
        if (fscanf(f, "%d %d", &owners[i].sub, &owners[i].first) != 2) exit(1);
    }
    for (i = 0; i < nsites; ++i) {
        int k;
        sites[i].calls = n;
        if (fscanf(f, "%d %d", &sites[i].owner, &sites[i].ncalls) != 2) exit(1);
        for (k = 0; k < sites[i].ncalls; ++k, ++n)
            if (n >= all || fscanf(f, "%d", &calls[n]) != 1) exit(1);
    }
    fclose(f);
}

static void begin(void) {
    const char* dir = getenv("BLIT_SIM_DIR");
    char path[4096];
    int fd;
    ready = 1;
    last.site = -1;
    flag = &no_flag;
    if (!dir || !*dir) { /* (run without blit: nothing to stop for) */
        ready = -1;
        return;
    }
    read_sites(dir);
    signal(SIGPIPE, SIG_IGN);
    snprintf(path, sizeof path, "%s/ask", dir);
    asks = open(path, O_RDONLY);
    snprintf(path, sizeof path, "%s/told", dir);
    tells = open(path, O_WRONLY);
    snprintf(path, sizeof path, "%s/flag", dir);
    fd = open(path, O_RDONLY);
    if (fd >= 0) {
        void* p = mmap(0, 1, PROT_READ, MAP_SHARED, fd, 0);
        if (p != MAP_FAILED) flag = (volatile unsigned char*)p;
        close(fd);
    }
    if (asks < 0 || tells < 0) {
        fprintf(stderr, "blit: cannot open the debugger's pipes in %s\n", dir);
        exit(1);
    }
    every = 1; /* (held at the very first statement, to be told where to stop) */
}

static int calls_it(int site, int owner) {
    int k;
    for (k = 0; k < sites[site].ncalls; ++k)
        if (calls[sites[site].calls + k] == owner) return 1;
    return 0;
}

/* A process's last statement kept. */
static void keep(int owner, void* scope, int site) {
    size_t at;
    if (held * 2 >= room) {
        process_t* old = processes;
        const size_t had = room;
        size_t i;
        room = room ? room * 2 : 256;
        processes = (process_t*)calloc(room, sizeof *processes);
        if (!processes) abort();
        for (i = 0; i < room; ++i) processes[i].owner = -1;
        for (i = 0; i < had; ++i) {
            if (old[i].owner < 0) continue;
            at = ((uintptr_t)old[i].scope / 8 * 31 + (size_t)old[i].owner) & (room - 1);
            while (processes[at].owner >= 0) at = (at + 1) & (room - 1);
            processes[at] = old[i];
        }
        free(old);
    }
    at = ((uintptr_t)scope / 8 * 31 + (size_t)owner) & (room - 1);
    while (processes[at].owner >= 0 && (processes[at].owner != owner || processes[at].scope != scope)) at = (at + 1) & (room - 1);
    if (processes[at].owner < 0) ++held, processes[at].owner = owner, processes[at].scope = scope;
    processes[at].site = site;
}

static void hold(void) {
    char* line;
    int n = here, owner = sites[here].owner, deep;
    uint64_t at = now();
    fflush(stdout); /* (what the design said, before it is seen to stop) */
    says("time\t"), says_u64(at), says("\t");
    {
        char b[16];
        snprintf(b, sizeof b, "%d\n", vpi_get(vpiTimePrecision, 0));
        says(b);
    }
    for (deep = 0; deep < 64 && owners[owner].sub && callers[owner].site >= 0; ++deep) {
        n = callers[owner].site;
        says_place("from", n, callers[owner].scope), says("\n");
        owner = sites[n].owner;
    }
    says_place("stop", here, here_scope), says("\n");
    send_all();
    for (;;) {
        if (!(line = hear())) exit(0); /* (blit is gone) */
        switch (line[0]) {
            case 'g': return;
            case 'q':
                fflush(0);
#ifdef BLIT_SIM_VERILATOR
                Verilated::runFlushCallbacks();
#endif
                exit(0);
            case '+':
            case '-':
                n = atoi(line + 1);
                if (n >= 0 && n < nsites) armed[n] = line[0] == '+';
                continue;
            case 'e': every = line[1] == '1'; continue;
            case 'w': /* (the waves written as far as here) */
#ifdef BLIT_SIM_VERILATOR
                Verilated::runFlushCallbacks();
#endif
                fflush(0);
                break;
            case 'l': list(line + 1); break;
            case 'v': {
                vpiHandle h = find(line + 1);
                if (h) says_object('S', h, 1);
                break;
            }
            case 'm': {
                char* p = line + 1;
                const int from = (int)strtol(p, &p, 10), count = (int)strtol(p, &p, 10);
                elements(*p ? p + 1 : p, from, count);
                break;
            }
            case 'p': {
                size_t i;
                for (i = 0; i < room; ++i) {
                    if (processes[i].owner < 0) continue;
                    says_place("P", processes[i].site, processes[i].scope), says("\n");
                }
                break;
            }
            default: break;
        }
        says(".\n");
        send_all();
    }
}

/* The statement `n` is about to be run: whether to stop at it. */
static int reached(int n, void* scope) {
    int o;
    if (ready <= 0) {
        if (!ready) begin();
        if (ready < 0) return 0;
    }
    if (n < 0 || n >= nsites) return 0;
    o = sites[n].owner;
    if (owners[o].sub && owners[o].first == n) { /* (called: by the last statement run that calls it) */
        place_t from = last;
        int deep;
        for (deep = 0; deep < 64 && from.site >= 0 && !calls_it(from.site, o) && owners[sites[from.site].owner].sub; ++deep) from = callers[sites[from.site].owner];
        if (from.site < 0 || sites[from.site].owner != o) callers[o] = from;
    }
    if (!owners[o].sub) keep(o, scope, n);
    last.site = n, last.scope = scope;
    if (!armed[n] && !every && !*flag) return 0;
    here = n, here_scope = scope;
    return 1;
}

#ifndef BLIT_SIM_VPI

#ifdef __cplusplus
extern "C" {
#endif
void blit_here(int n) {
    if (reached(n, svGetScope())) hold();
}
int blit_at(int n) { return reached(n, svGetScope()); }
void blit_local(const char* name, const char* value) { says("local\t"), says_field(name), says("\t"), says_field(value), says("\n"); }
void blit_stop(void) { hold(); }
#ifdef __cplusplus
}
#endif

#else

/* The instance, or the generate's block, a scope of a process's own is in. */
static vpiHandle around(vpiHandle h) {
    while (h) {
        const int type = vpi_get(vpiType, h);
#ifdef vpiGenScope
        if (type == vpiGenScope) break;
#endif
        if (type == vpiModule) break;
        h = vpi_handle(vpiScope, h);
    }
    return h;
}

/* $blit_at(statement, "name", variable, ...) */
static PLI_INT32 called(PLI_BYTE8* unused) {
    vpiHandle call = vpi_handle(vpiSysTfCall, 0), args = vpi_iterate(vpiArgument, call), arg;
    s_vpi_value v;
    int n;
    (void)unused;
    if (!args || !(arg = vpi_scan(args))) return 0;
    v.format = vpiIntVal;
    vpi_get_value(arg, &v);
    n = v.value.integer;
    if (reached(n, around(vpi_handle(vpiScope, call)))) {
        while ((arg = vpi_scan(args))) {
            v.format = vpiStringVal;
            vpi_get_value(arg, &v);
            says("local\t"), says_field(v.value.str), says("\t");
            if (!(arg = vpi_scan(args))) break;
            v.format = vpiBinStrVal;
            vpi_get_value(arg, &v);
            says_field(v.value.str), says("\n");
        }
        hold();
    } else if (args) {
        vpi_free_object(args);
    }
    return 0;
}

static void enter(void) {
    static char name[] = "$blit_at";
    s_vpi_systf_data d;
    memset(&d, 0, sizeof d);
    d.type = vpiSysTask;
    d.tfname = name;
    d.calltf = called;
    vpi_register_systf(&d);
}

void (*vlog_startup_routines[])(void) = {enter, 0};

#endif
