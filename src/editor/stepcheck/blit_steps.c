/* A program's results watched step by step: blit writes this file, builds it
 * on the program's machine (cc -shared -fPIC) and loads it into the program
 * before all else (LD_PRELOAD), to find the first step whose result is not
 * what it was in another run. Nothing of the program is built again.
 *
 * A step is a GPU kernel's launch. The calls that make and free device
 * memory, launch kernels and wait for them are taken here on their way to the
 * GPU's own library; before and after a launch the device is waited for, and
 * each buffer's contents are hashed. With BLIT_STEPS_MODE=waits the kernels
 * overlap as they would without this, and a step is one of the program's own
 * waits. A program that uses none of these libraries, or keeps results
 * elsewhere, says its steps itself:
 *     extern "C" void blit_step(const char* name, const void* data, size_t bytes) __attribute__((weak));
 *     if (blit_step) blit_step("sums", sums, sizeof sums);
 *
 * GPU libraries: a RUNTIME(...) line each for those shaped as CUDA's runtime
 * is (HIP's is too), CUDA's driver, OpenCL. Their headers are not needed.
 *
 * What it writes, to BLIT_STEPS_LOG, for each step:
 *     n ORDINAL BYTES        a buffer made since the step before
 *     f ORDINAL              one freed
 *     l NAME                 a kernel launched since (waits only)
 *     s STEP KIND NAME       k a kernel, w a wait, h the program's own
 *     @ MODULE+OFFSET        where it was called from, the nearest first
 *     i ORDINAL HASH         a buffer the host had changed before it
 *     o ORDINAL HASH         a buffer it changed
 * and with BLIT_STEPS_REF, another run's file, at the first step that is not
 * as it was there: "x STEP in|out|order ORDINAL...", the contents of those
 * buffers in BLIT_STEPS_SAVE.ORDINAL, and nothing after. With BLIT_STEPS_KEEP
 * ("STEP ORDINAL ORDINAL...") nothing is compared: those buffers are saved at
 * that step ("k STEP"). "e STEPS" is the end of a program that came to it.
 *
 * With BLIT_STEPS_DIFFER defined it is a program of its own instead, which
 * tells where two such files differ. */
#ifdef BLIT_STEPS_DIFFER
#include <stdio.h>
#include <string.h>

/* "z BYTES TWOS FOURS EIGHTS": the size, and how many pieces of 2, 4 and 8
 * bytes differ; then the first of 8 as "v OFFSET HEX HEX". */
int main(int argc, char** argv) {
    FILE *a = argc > 2 ? fopen(argv[1], "rb") : NULL, *b = argc > 2 ? fopen(argv[2], "rb") : NULL;
    if (!a || !b) return 2;
    unsigned long long at = 0, count[3] = {0, 0, 0}, told = 0;
    static struct {
        unsigned long long at;
        unsigned char a[8], b[8];
    } some[64];
    static unsigned char x[1 << 20], y[1 << 20];
    for (size_t n; (n = fread(x, 1, sizeof x, a)) > 0;) {
        const size_t m = fread(y, 1, n, b);
        memset(x + n, 0, sizeof x - n), memset(y + m, 0, sizeof y - m);
        for (size_t i = 0; i < n; i += 8, at += 8) {
            if (!memcmp(x + i, y + i, 8)) continue;
            for (int k = 0; k < 3; ++k)
                for (int j = 0; j < 8; j += 2 << k) count[k] += memcmp(x + i + j, y + i + j, (size_t)2 << k) != 0;
            if (told == 64) continue;
            some[told].at = at, memcpy(some[told].a, x + i, 8), memcpy(some[told++].b, y + i, 8);
        }
    }
    fseek(a, 0, SEEK_END);
    printf("z %ld %llu %llu %llu\n", ftell(a), count[0], count[1], count[2]);
    for (unsigned long long i = 0; i < told; ++i) {
        printf("v %llu ", some[i].at);
        for (int j = 0; j < 8; ++j) printf("%02x", some[i].a[j]);
        printf(" ");
        for (int j = 0; j < 8; ++j) printf("%02x", some[i].b[j]);
        printf("\n");
    }
    return count[0] != 0;
}
#else
#define _GNU_SOURCE
#include <dlfcn.h>
#include <execinfo.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define EXPORT __attribute__((visibility("default")))
enum { kChunk = 16 << 20, kNameMost = 4096, kFramesMost = 24, kDevicesMost = 64, kQueuesMost = 256 };

typedef struct {
    unsigned x, y, z;
} Dim3;

/* ---- what is known */

struct Api;
typedef struct {
    uint64_t ordinal, hash;
    size_t bytes;
    void* at;              /* the device's address, or its handle */
    void* context;         /* (OpenCL's) */
    const struct Api* api;
    int known;             /* its hash is of a step before */
    int live;
} Buffer;

/* A library's own way to read a buffer and to wait for all that was launched. */
typedef struct Api {
    const char* name;
    int (*read)(const Buffer* b, size_t from, size_t bytes, void* to); /* 0: read */
    void (*wait)(void);
} Api;

static pthread_mutex_t g_lock; /* (recursive) */
static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static __thread int t_inside; /* a call of ours, or of the library's to itself */
static Buffer* g_buffers;
static size_t g_buffer_count, g_buffer_room;
static uint64_t g_ordinal, g_step;
static int g_off = 1, g_waits, g_every = 1;
static FILE* g_log;
static char* g_save;
static void* g_chunk;

/* What the step at hand says, set beside the other run's before it is written. */
typedef struct {
    char* s;
    size_t n, room;
} Text;
static Text g_now;
static char *g_ref, *g_ref_at; /* the other run's file, and how far it was followed */
static uint64_t g_keep_step;
static char* g_keep;

static void put(Text* t, const char* format, ...) __attribute__((format(printf, 2, 3)));
static void put(Text* t, const char* format, ...) {
    va_list a;
    va_start(a, format);
    const int n = vsnprintf(NULL, 0, format, a);
    va_end(a);
    if (n < 0) return;
    if (t->n + (size_t)n + 1 > t->room) {
        const size_t room = (t->n + (size_t)n + 1) * 2;
        char* s = realloc(t->s, room);
        if (!s) return;
        t->s = s, t->room = room;
    }
    va_start(a, format);
    vsnprintf(t->s + t->n, (size_t)n + 1, format, a);
    va_end(a);
    t->n += (size_t)n;
}

/* A name on one line, of plain characters. */
static const char* plain(const char* name) {
    static __thread char out[kNameMost];
    size_t n = 0;
    for (; name && *name && n + 1 < sizeof out; ++name) out[n++] = (unsigned char)*name > ' ' && (unsigned char)*name < 127 ? *name : '_';
    out[n] = 0;
    return n ? out : "?";
}

static void ended(void);

static void begin(void) {
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&g_lock, &a);
    const char* log = getenv("BLIT_STEPS_LOG");
    const char* mode = getenv("BLIT_STEPS_MODE");
    g_waits = mode && !strcmp(mode, "waits");
    g_every = !g_waits;
    g_chunk = malloc(kChunk);
    if (!log || !g_chunk) return;
    /* The first process of the program to come here is the one watched. */
    const int fd = open(log, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0) {
        char other[kNameMost];
        snprintf(other, sizeof other, "%s.others", log);
        const int o = open(other, O_CREAT | O_WRONLY | O_APPEND | O_CLOEXEC, 0600);
        if (o >= 0) {
            const ssize_t w = write(o, "p\n", 2);
            (void)w;
            close(o);
        }
        return;
    }
    g_log = fdopen(fd, "w");
    if (!g_log) return;
    const char* save = getenv("BLIT_STEPS_SAVE");
    if (save) g_save = strdup(save);
    const char* keep = getenv("BLIT_STEPS_KEEP");
    if (keep) g_keep_step = strtoull(keep, &g_keep, 10), g_keep = strdup(g_keep);
    const char* ref = getenv("BLIT_STEPS_REF");
    FILE* r = ref ? fopen(ref, "r") : NULL;
    if (r) {
        fseek(r, 0, SEEK_END);
        const long n = ftell(r);
        rewind(r);
        g_ref = n >= 0 ? calloc((size_t)n + 1, 1) : NULL;
        if (g_ref) g_ref[fread(g_ref, 1, (size_t)n, r)] = 0;
        g_ref_at = g_ref;
        fclose(r);
    }
    g_off = 0;
    atexit(ended);
}

static int ready(void) {
    pthread_once(&g_once, begin);
    return !g_off;
}

static void ended(void) {
    if (g_off || !g_log) return;
    fprintf(g_log, "e %llu\n", (unsigned long long)g_step);
    fclose(g_log);
    g_off = 1, g_log = NULL;
}

/* ---- the library's own function behind one of ours */

typedef struct {
    const char* name;
    void* found;
} Looked;
static int look_in(struct dl_phdr_info* i, size_t size, void* data) {
    (void)size;
    Looked* l = data;
    if (!i->dlpi_name || !*i->dlpi_name) return 0;
    void* h = dlopen(i->dlpi_name, RTLD_LAZY | RTLD_NOLOAD);
    if (!h) return 0;
    void* f = dlsym(h, l->name);
    dlclose(h);
    Dl_info ours, theirs;
    if (f && dladdr(f, &theirs) && dladdr((void*)look_in, &ours) && theirs.dli_fbase != ours.dli_fbase) l->found = f;
    return l->found != NULL;
}
static void* real_of(const char* name, int must) {
    void* f = dlsym(RTLD_NEXT, name);
    if (!f) {
        /* (A library loaded for one that was loaded for a script: only by its own handle.) */
        Looked l = {name, NULL};
        dl_iterate_phdr(look_in, &l);
        f = l.found;
    }
    if (!f && must) {
        fprintf(stderr, "blit_steps: %s was called, and no library has it\n", name);
        abort();
    }
    return f;
}
/* f: the real function NAME, as the type of ours. */
#define REAL(f, NAME)                        \
    static __typeof__(&NAME) f;              \
    if (!f) *(void**)(&f) = real_of(#NAME, 1)
#define REAL_MAYBE(f, type, name)            \
    static __typeof__(type) f;               \
    static int f##_asked;                    \
    if (!f##_asked) *(void**)(&f) = real_of(name, 0), f##_asked = 1

/* ---- names of functions, by the address a launch is given */

typedef struct {
    const void* key;
    char* name;
} Named;
static Named* g_named;
static size_t g_named_count, g_named_room;
static void name_set(const void* key, const char* name) {
    if (!ready() || !key || !name) return;
    pthread_mutex_lock(&g_lock);
    for (size_t i = g_named_count; i-- > 0;)
        if (g_named[i].key == key) {
            free(g_named[i].name);
            g_named[i].name = strdup(name);
            pthread_mutex_unlock(&g_lock);
            return;
        }
    if (g_named_count == g_named_room) {
        const size_t room = g_named_room ? g_named_room * 2 : 256;
        Named* n = realloc(g_named, room * sizeof *n);
        if (n) g_named = n, g_named_room = room;
    }
    if (g_named_count < g_named_room) g_named[g_named_count].key = key, g_named[g_named_count++].name = strdup(name);
    pthread_mutex_unlock(&g_lock);
}
static const char* name_of(const void* key) {
    for (size_t i = g_named_count; i-- > 0;)
        if (g_named[i].key == key) return g_named[i].name;
    return "?";
}

/* ---- buffers */

static uint64_t mix(uint64_t h, uint64_t v) {
    h ^= v;
    h *= 0x9E3779B97F4A7C15ull;
    return h ^ h >> 29;
}
/* Four at a time, so that it is no slower than the copy from the device. */
static void hash_more(uint64_t h[4], const unsigned char* p, size_t n) {
    for (; n >= 32; n -= 32, p += 32) {
        uint64_t v[4];
        memcpy(v, p, 32);
        for (int i = 0; i < 4; ++i) h[i] = mix(h[i], v[i]);
    }
    if (n) {
        uint64_t v[4] = {0, 0, 0, 0};
        memcpy(v, p, n);
        for (int i = 0; i < 4; ++i) h[i] = mix(h[i], v[i]);
    }
}
static uint64_t hash_end(const uint64_t h[4], size_t n) { return mix(mix(mix(mix(mix(0x243F6A8885A308D3ull, n), h[0]), h[1]), h[2]), h[3]); }

static int hash_buffer(const Buffer* b, uint64_t* out) {
    uint64_t h[4] = {1, 2, 3, 4};
    for (size_t at = 0; at < b->bytes; at += kChunk) {
        const size_t n = b->bytes - at < kChunk ? b->bytes - at : kChunk;
        if (b->api->read(b, at, n, g_chunk)) return 0;
        hash_more(h, g_chunk, n);
    }
    *out = hash_end(h, b->bytes);
    return 1;
}

static void save_open(uint64_t ordinal, FILE** f) {
    char path[kNameMost];
    snprintf(path, sizeof path, "%s.%llu", g_save, (unsigned long long)ordinal);
    *f = fopen(path, "w");
}
static void save_buffer(uint64_t ordinal) {
    if (!g_save) return;
    for (size_t i = 0; i < g_buffer_count; ++i) {
        const Buffer* b = &g_buffers[i];
        if (b->ordinal != ordinal || !b->live) continue;
        FILE* f;
        save_open(ordinal, &f);
        for (size_t at = 0; f && at < b->bytes; at += kChunk) {
            const size_t n = b->bytes - at < kChunk ? b->bytes - at : kChunk;
            if (b->api->read(b, at, n, g_chunk) || fwrite(g_chunk, 1, n, f) != n) break;
        }
        if (f) fclose(f);
        return;
    }
}

static void buffer_made(const Api* api, void* at, void* context, size_t bytes) {
    if (!at || !bytes || !ready()) return;
    pthread_mutex_lock(&g_lock);
    Buffer* b = NULL;
    for (size_t i = 0; i < g_buffer_count && !b; ++i)
        if (!g_buffers[i].live) b = &g_buffers[i];
    if (!b) {
        if (g_buffer_count == g_buffer_room) {
            const size_t room = g_buffer_room ? g_buffer_room * 2 : 256;
            Buffer* n = realloc(g_buffers, room * sizeof *n);
            if (n) g_buffers = n, g_buffer_room = room;
        }
        if (g_buffer_count < g_buffer_room) b = &g_buffers[g_buffer_count++];
    }
    if (b) {
        memset(b, 0, sizeof *b);
        b->ordinal = ++g_ordinal, b->bytes = bytes, b->at = at, b->context = context, b->api = api, b->live = 1;
        put(&g_now, "n %llu %llu\n", (unsigned long long)b->ordinal, (unsigned long long)bytes);
    }
    pthread_mutex_unlock(&g_lock);
}
static void buffer_freed(const void* at) {
    if (!at || !ready()) return;
    pthread_mutex_lock(&g_lock);
    for (size_t i = 0; i < g_buffer_count; ++i)
        if (g_buffers[i].live && g_buffers[i].at == at) {
            g_buffers[i].live = 0;
            put(&g_now, "f %llu\n", (unsigned long long)g_buffers[i].ordinal);
            break;
        }
    pthread_mutex_unlock(&g_lock);
}
static int buffer_at(const void* p) {
    for (size_t i = 0; i < g_buffer_count; ++i)
        if (g_buffers[i].live && (const char*)p >= (const char*)g_buffers[i].at && (const char*)p < (const char*)g_buffers[i].at + g_buffers[i].bytes) return 1;
    return 0;
}

/* ---- steps */

/* Every buffer of a library's that is not what it was, told as `kind`. */
static void look(const Api* api, char kind) {
    /* (In the order they were made, which a place used again is not.) */
    uint64_t last = 0;
    for (;;) {
        Buffer* b = NULL;
        for (size_t i = 0; i < g_buffer_count; ++i)
            if (g_buffers[i].live && g_buffers[i].api == api && g_buffers[i].ordinal > last && (!b || g_buffers[i].ordinal < b->ordinal)) b = &g_buffers[i];
        if (!b) return;
        last = b->ordinal;
        uint64_t h = 0;
        if (!hash_buffer(b, &h) || (b->known && h == b->hash)) continue;
        b->known = 1, b->hash = h;
        put(&g_now, "%c %llu %016llx\n", kind, (unsigned long long)b->ordinal, (unsigned long long)h);
    }
}

static void begin_step(char kind, const char* name) {
    put(&g_now, "s %llu %c %s\n", (unsigned long long)++g_step, kind, plain(name));
    void* frames[kFramesMost];
    const int n = backtrace(frames, kFramesMost);
    Dl_info ours;
    if (!dladdr((void*)begin_step, &ours)) return;
    for (int i = 0; i < n; ++i) {
        Dl_info d;
        /* (A return address: its call is before it.) */
        if (!dladdr((char*)frames[i] - 1, &d) || !d.dli_fname || d.dli_fbase == ours.dli_fbase) continue;
        /* (Its address in the file: from where the file was loaded, 0 for one that has a place of its own.) */
        const struct link_map* map = NULL;
        dladdr1((char*)frames[i] - 1, &d, (void**)&map, RTLD_DL_LINKMAP);
        put(&g_now, "@ %s+0x%lx\n", d.dli_fname, (unsigned long)((char*)frames[i] - 1 - (map ? (char*)map->l_addr : (char*)d.dli_fbase)));
    }
}

/* The next line of a step that both runs should agree on; NULL at its end.
 * `ends`: where the step after it begins. */
static char* step_end(char* s) {
    /* A step is the lines up to the next that is of the one after it: n, f, l, s or e, once its own s was seen. */
    int seen = 0;
    while (*s) {
        if (seen && (*s == 'n' || *s == 'f' || *s == 'l' || *s == 's' || *s == 'e')) return s;
        if (*s == 'e') return s;
        seen |= *s == 's';
        char* nl = strchr(s, '\n');
        if (!nl) return s + strlen(s);
        s = nl + 1;
    }
    return s;
}
static size_t line_len(const char* s, const char* end) {
    const char* nl = memchr(s, '\n', (size_t)(end - s));
    return nl ? (size_t)(nl - s) + 1 : (size_t)(end - s);
}
static int has_line(const char* s, const char* end, const char* line, size_t n) {
    for (; s < end; s += line_len(s, end))
        if (line_len(s, end) == n && !memcmp(s, line, n)) return 1;
    return 0;
}
/* The buffers of `kind` lines that only one of two steps has. */
static void only_in(const char* a, const char* a_end, const char* b, const char* b_end, char kind, uint64_t* out, size_t* count, size_t most) {
    for (; a < a_end; a += line_len(a, a_end)) {
        if (*a != kind || has_line(b, b_end, a, line_len(a, a_end))) continue;
        const uint64_t o = strtoull(a + 2, NULL, 10);
        size_t i = 0;
        while (i < *count && out[i] != o) ++i;
        if (i == *count && *count < most) out[(*count)++] = o;
    }
}
static int same_but_values(const char* a, const char* a_end, const char* b, const char* b_end) {
    for (;;) {
        while (a < a_end && (*a == 'i' || *a == 'o' || *a == '@')) a += line_len(a, a_end);
        while (b < b_end && (*b == 'i' || *b == 'o' || *b == '@')) b += line_len(b, b_end);
        if (a >= a_end || b >= b_end) return a >= a_end && b >= b_end;
        const size_t n = line_len(a, a_end);
        if (n != line_len(b, b_end) || memcmp(a, b, n)) return 0;
        a += n, b += n;
    }
}

/* The step is whole: written, set beside the other run's, its buffers saved.
 * `data`: the program's own (blit_step), else NULL. */
static void end_step(const void* data, size_t bytes) {
    if (g_log && g_now.s) fwrite(g_now.s, 1, g_now.n, g_log);
    enum { kMost = 16 };
    uint64_t which[kMost];
    size_t count = 0;
    if (g_ref) {
        char* const end = step_end(g_ref_at);
        const char *mine = g_now.s, *mine_end = g_now.s + g_now.n;
        const char* said = NULL;
        if (!same_but_values(mine, mine_end, g_ref_at, end)) {
            said = "order";
        } else {
            for (const char* kind = "io"; *kind && !count; ++kind) {
                only_in(mine, mine_end, g_ref_at, end, *kind, which, &count, kMost);
                only_in(g_ref_at, end, mine, mine_end, *kind, which, &count, kMost);
                if (count) said = *kind == 'i' ? "in" : "out";
            }
        }
        g_ref_at = end;
        if (said) {
            fprintf(g_log, "x %llu %s", (unsigned long long)g_step, said);
            for (size_t i = 0; i < count; ++i) fprintf(g_log, " %llu", (unsigned long long)which[i]);
            fputc('\n', g_log);
            g_off = 1;
        }
    } else if (g_keep && g_step == g_keep_step) {
        for (char* s = g_keep; *s && count < kMost;) {
            char* next;
            const uint64_t o = strtoull(s, &next, 10);
            if (next == s) break;
            which[count++] = o, s = next;
        }
        fprintf(g_log, "k %llu\n", (unsigned long long)g_step);
        g_off = 1;
    }
    for (size_t i = 0; i < count; ++i) {
        if (which[i]) save_buffer(which[i]);
        else if (data && g_save) {
            FILE* f;
            save_open(0, &f);
            if (f) fwrite(data, 1, bytes, f), fclose(f);
        }
    }
    g_now.n = 0;
    if (g_log) fflush(g_log);
    if (g_off && g_log) fclose(g_log), g_log = NULL;
}

/* Around a launch: what the host changed since, the launch, what it changed. */
static int launch_begin(const Api* api, const char* name) {
    if (!ready()) return 0;
    pthread_mutex_lock(&g_lock);
    if (g_off) return pthread_mutex_unlock(&g_lock), 0;
    if (!g_every) {
        put(&g_now, "l %s\n", plain(name));
        pthread_mutex_unlock(&g_lock);
        return 0;
    }
    begin_step('k', name);
    api->wait();
    look(api, 'i');
    return 1; /* (the lock is kept) */
}
static void launch_end(const Api* api) {
    api->wait();
    look(api, 'o');
    end_step(NULL, 0);
    pthread_mutex_unlock(&g_lock);
}
/* After one of the program's own waits. */
static void waited(const Api* api, const char* name) {
    if (!ready() || !g_waits) return;
    pthread_mutex_lock(&g_lock);
    if (!g_off) {
        ++t_inside;
        begin_step('w', name);
        api->wait();
        look(api, 'o');
        end_step(NULL, 0);
        --t_inside;
    }
    pthread_mutex_unlock(&g_lock);
}

EXPORT void blit_step(const char* name, const void* data, size_t bytes) {
    if (!ready()) return;
    pthread_mutex_lock(&g_lock);
    if (!g_off) {
        uint64_t h[4] = {1, 2, 3, 4};
        hash_more(h, data, bytes);
        begin_step('h', name);
        put(&g_now, "o 0 %016llx\n", (unsigned long long)hash_end(h, bytes));
        end_step(data, bytes);
    }
    pthread_mutex_unlock(&g_lock);
}

/* ---- the runtimes of CUDA's shape: HIP and CUDA
 *
 * New memory is filled with zeros: what was in it before is not the same in
 * two runs, and is no step's result. */

#define RUNTIME(P)                                                                                                                   \
    static int g_##P##_devices[kDevicesMost], g_##P##_device_count;                                                                  \
    static void P##_wait(void) {                                                                                                     \
        REAL_MAYBE(sync, int (*)(void), #P "DeviceSynchronize");                                                                     \
        REAL_MAYBE(get, int (*)(int*), #P "GetDevice");                                                                              \
        REAL_MAYBE(set, int (*)(int), #P "SetDevice");                                                                               \
        if (!sync) return;                                                                                                           \
        int now = 0;                                                                                                                 \
        ++t_inside;                                                                                                                  \
        if (get && set && !get(&now)) {                                                                                              \
            for (int i = 0; i < g_##P##_device_count; ++i)                                                                           \
                if (g_##P##_devices[i] != now && !set(g_##P##_devices[i])) sync();                                                   \
            if (g_##P##_device_count > 1) set(now);                                                                                  \
        }                                                                                                                            \
        sync();                                                                                                                      \
        --t_inside;                                                                                                                  \
    }                                                                                                                                \
    static int P##_read(const Buffer* b, size_t from, size_t bytes, void* to) {                                                      \
        REAL_MAYBE(copy, int (*)(void*, const void*, size_t, int), #P "Memcpy");                                                     \
        ++t_inside;                                                                                                                  \
        const int bad = copy ? copy(to, (const char*)b->at + from, bytes, 2 /* device to host */) : 1;                               \
        --t_inside;                                                                                                                  \
        return bad;                                                                                                                  \
    }                                                                                                                                \
    static const Api k_##P = {#P, P##_read, P##_wait};                                                                               \
    static int P##_made(int bad, void** p, size_t bytes) {                                                                           \
        if (bad || !p || !*p || !bytes || !ready()) return bad;                                                                      \
        REAL_MAYBE(fill, int (*)(void*, int, size_t), #P "Memset");                                                                  \
        REAL_MAYBE(get, int (*)(int*), #P "GetDevice");                                                                              \
        ++t_inside;                                                                                                                  \
        if (fill) fill(*p, 0, bytes);                                                                                                \
        int d = 0, i = 0;                                                                                                            \
        if (get && !get(&d)) {                                                                                                       \
            pthread_mutex_lock(&g_lock);                                                                                             \
            while (i < g_##P##_device_count && g_##P##_devices[i] != d) ++i;                                                         \
            if (i == g_##P##_device_count && i < kDevicesMost) g_##P##_devices[g_##P##_device_count++] = d;                          \
            pthread_mutex_unlock(&g_lock);                                                                                           \
        }                                                                                                                            \
        P##_wait();                                                                                                                  \
        --t_inside;                                                                                                                  \
        buffer_made(&k_##P, *p, NULL, bytes);                                                                                        \
        return bad;                                                                                                                  \
    }                                                                                                                                \
    EXPORT int P##Malloc(void** p, size_t bytes) {                                                                                   \
        REAL(real, P##Malloc);                                                                                                       \
        if (t_inside) return real(p, bytes);                                                                                         \
        ++t_inside;                                                                                                                  \
        const int bad = real(p, bytes);                                                                                              \
        --t_inside;                                                                                                                  \
        return P##_made(bad, p, bytes);                                                                                              \
    }                                                                                                                                \
    EXPORT int P##MallocManaged(void** p, size_t bytes, unsigned flags) {                                                            \
        REAL(real, P##MallocManaged);                                                                                                \
        if (t_inside) return real(p, bytes, flags);                                                                                  \
        ++t_inside;                                                                                                                  \
        const int bad = real(p, bytes, flags);                                                                                       \
        --t_inside;                                                                                                                  \
        return P##_made(bad, p, bytes);                                                                                              \
    }                                                                                                                                \
    EXPORT int P##MallocAsync(void** p, size_t bytes, void* stream) {                                                                \
        REAL(real, P##MallocAsync);                                                                                                  \
        if (t_inside) return real(p, bytes, stream);                                                                                 \
        ++t_inside;                                                                                                                  \
        const int bad = real(p, bytes, stream);                                                                                      \
        --t_inside;                                                                                                                  \
        P##_wait();                                                                                                                  \
        return P##_made(bad, p, bytes);                                                                                              \
    }                                                                                                                                \
    EXPORT int P##Free(void* p) {                                                                                                    \
        REAL(real, P##Free);                                                                                                         \
        if (!t_inside) buffer_freed(p);                                                                                              \
        ++t_inside;                                                                                                                  \
        const int bad = real(p);                                                                                                     \
        --t_inside;                                                                                                                  \
        return bad;                                                                                                                  \
    }                                                                                                                                \
    EXPORT int P##FreeAsync(void* p, void* stream) {                                                                                 \
        REAL(real, P##FreeAsync);                                                                                                    \
        if (!t_inside) buffer_freed(p);                                                                                              \
        ++t_inside;                                                                                                                  \
        const int bad = real(p, stream);                                                                                             \
        --t_inside;                                                                                                                  \
        return bad;                                                                                                                  \
    }                                                                                                                                \
    EXPORT void __##P##RegisterFunction(void** modules, const void* host, char* device, const char* name, int limit, void* tid,      \
                                        void* bid, void* block, void* grid, int* w) {                                                \
        REAL(real, __##P##RegisterFunction);                                                                                         \
        name_set(host, name);                                                                                                        \
        real(modules, host, device, name, limit, tid, bid, block, grid, w);                                                          \
    }                                                                                                                                \
    LAUNCH(P, P##LaunchKernel)                                                                                                       \
    WAIT0(P, P##DeviceSynchronize)                                                                                                   \
    WAIT1(P, P##StreamSynchronize)                                                                                                   \
    WAIT1(P, P##EventSynchronize)                                                                                                    \
    COPY(P, P##Memcpy, (void* to, const void* from, size_t bytes, int kind), (to, from, bytes, kind))

/* A launch by the host's function: its name was told as the program was loaded. */
#define LAUNCH(P, NAME)                                                                                         \
    EXPORT int NAME(const void* f, Dim3 grid, Dim3 block, void** args, size_t shared, void* stream) {           \
        REAL(real, NAME);                                                                                       \
        const int step = !t_inside && launch_begin(&k_##P, name_of(f));                                         \
        ++t_inside;                                                                                             \
        const int bad = real(f, grid, block, args, shared, stream);                                             \
        --t_inside;                                                                                             \
        if (step) launch_end(&k_##P);                                                                           \
        return bad;                                                                                             \
    }
/* One of a module's function, or CUDA's driver's. */
#define LAUNCH_MODULE(API, NAME)                                                                                                                      \
    EXPORT int NAME(void* f, unsigned gx, unsigned gy, unsigned gz, unsigned bx, unsigned by, unsigned bz, unsigned shared, void* stream, void** args, \
                    void** extra) {                                                                                                                   \
        REAL(real, NAME);                                                                                                                             \
        const int step = !t_inside && launch_begin(&API, name_of(f));                                                                                 \
        ++t_inside;                                                                                                                                   \
        const int bad = real(f, gx, gy, gz, bx, by, bz, shared, stream, args, extra);                                                                 \
        --t_inside;                                                                                                                                   \
        if (step) launch_end(&API);                                                                                                                   \
        return bad;                                                                                                                                   \
    }
#define GET_FUNCTION(NAME)                                       \
    EXPORT int NAME(void** f, void* module, const char* name) {  \
        REAL(real, NAME);                                        \
        const int bad = real(f, module, name);                   \
        if (!bad && f) name_set(*f, name);                       \
        return bad;                                              \
    }
#define WAIT0(P, NAME)                                   \
    EXPORT int NAME(void) {                              \
        REAL(real, NAME);                                \
        const int bad = real();                          \
        if (!t_inside) waited(&k_##P, #NAME);            \
        return bad;                                      \
    }
#define WAIT1(P, NAME)                                   \
    EXPORT int NAME(void* what) {                        \
        REAL(real, NAME);                                \
        const int bad = real(what);                      \
        if (!t_inside) waited(&k_##P, #NAME);            \
        return bad;                                      \
    }
/* A copy to the host's memory that waits for what was launched before. */
#define COPY(P, NAME, PARAMS, ARGS)                              \
    EXPORT int NAME PARAMS {                                     \
        REAL(real, NAME);                                        \
        ++t_inside;                                              \
        const int bad = real ARGS;                               \
        --t_inside;                                              \
        if (!t_inside && g_waits && to_host(to, from)) waited(&k_##P, #NAME); \
        return bad;                                              \
    }
static int to_host(const void* to, const void* from) {
    if (!ready()) return 0;
    pthread_mutex_lock(&g_lock);
    const int yes = buffer_at(from) && !buffer_at(to);
    pthread_mutex_unlock(&g_lock);
    return yes;
}

RUNTIME(hip)
LAUNCH(hip, hipLaunchKernel_spt)
WAIT1(hip, hipStreamSynchronize_spt)
COPY(hip, hipMemcpy_spt, (void* to, const void* from, size_t bytes, int kind), (to, from, bytes, kind))
LAUNCH_MODULE(k_hip, hipModuleLaunchKernel)
GET_FUNCTION(hipModuleGetFunction)
COPY(hip, hipMemcpyDtoH, (void* to, void* from, size_t bytes), (to, from, bytes))
COPY(hip, hipMemcpyWithStream, (void* to, const void* from, size_t bytes, int kind, void* stream), (to, from, bytes, kind, stream))

RUNTIME(cuda)
LAUNCH(cuda, cudaLaunchKernel_ptsz)
/* (CUDA 12's stubs ask for a handle once, and launch that.) */
LAUNCH(cuda, __cudaLaunchKernel)
LAUNCH(cuda, __cudaLaunchKernel_ptsz)
EXPORT int __cudaGetKernel(void** kernel, const void* host) {
    REAL(real, __cudaGetKernel);
    const int bad = real(kernel, host);
    if (!bad && kernel) {
        ready();
        name_set(*kernel, name_of(host));
    }
    return bad;
}
COPY(cuda, cudaMemcpy_ptds, (void* to, const void* from, size_t bytes, int kind), (to, from, bytes, kind))
WAIT1(cuda, cudaStreamSynchronize_ptsz)

/* ---- CUDA's driver, for programs that load their kernels themselves */

static void cu_wait(void) {
    REAL_MAYBE(sync, int (*)(void), "cuCtxSynchronize");
    ++t_inside;
    if (sync) sync();
    --t_inside;
}
static int cu_read(const Buffer* b, size_t from, size_t bytes, void* to) {
    REAL_MAYBE(copy, int (*)(void*, void*, size_t), "cuMemcpyDtoH_v2");
    ++t_inside;
    const int bad = copy ? copy(to, (char*)b->at + from, bytes) : 1;
    --t_inside;
    return bad;
}
static const Api k_cu = {"cu", cu_read, cu_wait};
EXPORT int cuMemAlloc_v2(void** p, size_t bytes) {
    REAL(real, cuMemAlloc_v2);
    const int bad = real(p, bytes);
    if (bad || t_inside || !p || !ready()) return bad;
    REAL_MAYBE(fill, int (*)(void*, unsigned char, size_t), "cuMemsetD8_v2");
    if (fill) fill(*p, 0, bytes);
    cu_wait();
    buffer_made(&k_cu, *p, NULL, bytes);
    return bad;
}
EXPORT int cuMemFree_v2(void* p) {
    REAL(real, cuMemFree_v2);
    if (!t_inside) buffer_freed(p);
    return real(p);
}
LAUNCH_MODULE(k_cu, cuLaunchKernel)
LAUNCH_MODULE(k_cu, cuLaunchKernel_ptsz)
GET_FUNCTION(cuModuleGetFunction)
WAIT0(cu, cuCtxSynchronize)
WAIT1(cu, cuStreamSynchronize)
COPY(cu, cuMemcpyDtoH_v2, (void* to, void* from, size_t bytes), (to, from, bytes))

/* ---- OpenCL */

typedef struct {
    void *queue, *context;
} Queue;
static Queue g_queues[kQueuesMost];
static size_t g_queue_count;

static void* cl_queue_context(void* queue) {
    REAL_MAYBE(info, int (*)(void*, unsigned, size_t, void*, size_t*), "clGetCommandQueueInfo");
    void* c = NULL;
    return info && !info(queue, 0x1090 /* CL_QUEUE_CONTEXT */, sizeof c, &c, NULL) ? c : NULL;
}
static void cl_queue_seen(void* queue) {
    if (!queue) return;
    size_t i = 0;
    while (i < g_queue_count && g_queues[i].queue != queue) ++i;
    if (i == g_queue_count && i < kQueuesMost) g_queues[g_queue_count].queue = queue, g_queues[g_queue_count++].context = cl_queue_context(queue);
}
static void cl_wait(void) {
    REAL_MAYBE(finish, int (*)(void*), "clFinish");
    ++t_inside;
    for (size_t i = 0; finish && i < g_queue_count; ++i) finish(g_queues[i].queue);
    --t_inside;
}
static int cl_read(const Buffer* b, size_t from, size_t bytes, void* to) {
    REAL_MAYBE(copy, int (*)(void*, void*, unsigned, size_t, size_t, void*, unsigned, const void*, void*), "clEnqueueReadBuffer");
    void* queue = NULL;
    for (size_t i = 0; i < g_queue_count; ++i)
        if (g_queues[i].context == b->context) queue = g_queues[i].queue;
    if (!queue || !copy) return 1;
    ++t_inside;
    const int bad = copy(queue, b->at, 1, from, bytes, to, 0, NULL, NULL);
    --t_inside;
    return bad;
}
static const Api k_cl = {"cl", cl_read, cl_wait};

enum { kClHostPointers = 1 << 3 | 1 << 5, kClCopy = 1 << 5, kClHostLimits = 1 << 7 | 1 << 8 | 1 << 9 };
/* (Its first contents are the program's, or zeros. The host may read it, whatever was promised.) */
#define CL_CREATE(NAME, PARAMS, ARGS)                                                        \
    EXPORT void* NAME PARAMS {                                                               \
        REAL(real, NAME);                                                                    \
        void* zeros = NULL;                                                                  \
        if (!t_inside && ready()) {                                                          \
            flags &= ~(uint64_t)kClHostLimits;                                               \
            if (!(flags & kClHostPointers) && (zeros = calloc(1, bytes))) host = zeros, flags |= kClCopy; \
        }                                                                                    \
        void* b = real ARGS;                                                                 \
        free(zeros);                                                                         \
        if (b && !t_inside) buffer_made(&k_cl, b, context, bytes);                           \
        return b;                                                                            \
    }
CL_CREATE(clCreateBuffer, (void* context, uint64_t flags, size_t bytes, void* host, int* error), (context, flags, bytes, host, error))
CL_CREATE(clCreateBufferWithProperties, (void* context, const uint64_t* properties, uint64_t flags, size_t bytes, void* host, int* error), (context, properties, flags, bytes, host, error))

EXPORT int clReleaseMemObject(void* b) {
    REAL(real, clReleaseMemObject);
    REAL_MAYBE(info, int (*)(void*, unsigned, size_t, void*, size_t*), "clGetMemObjectInfo");
    unsigned held = 0;
    if (!t_inside && info && !info(b, 0x1105 /* CL_MEM_REFERENCE_COUNT */, sizeof held, &held, NULL) && held == 1) buffer_freed(b);
    return real(b);
}
EXPORT int clReleaseCommandQueue(void* queue) {
    REAL(real, clReleaseCommandQueue);
    REAL_MAYBE(info, int (*)(void*, unsigned, size_t, void*, size_t*), "clGetCommandQueueInfo");
    unsigned held = 0;
    if (ready() && info && !info(queue, 0x1092 /* CL_QUEUE_REFERENCE_COUNT */, sizeof held, &held, NULL) && held == 1) {
        pthread_mutex_lock(&g_lock);
        for (size_t i = 0; i < g_queue_count; ++i)
            if (g_queues[i].queue == queue) g_queues[i] = g_queues[--g_queue_count];
        pthread_mutex_unlock(&g_lock);
    }
    return real(queue);
}
/* An event the host sets itself may hold a launch back until long after: waiting for that launch here would be for ever. */
EXPORT void* clCreateUserEvent(void* context, int* error) {
    REAL(real, clCreateUserEvent);
    if (ready() && g_every) g_every = 0, g_waits = 1, fprintf(stderr, "blit_steps: the host holds kernels back with events of its own: steps are its waits\n");
    return real(context, error);
}
static const char* cl_name(void* kernel, char* to, size_t room) {
    REAL_MAYBE(info, int (*)(void*, unsigned, size_t, void*, size_t*), "clGetKernelInfo");
    return info && !info(kernel, 0x1190 /* CL_KERNEL_FUNCTION_NAME */, room, to, NULL) ? to : "?";
}
#define CL_LAUNCH(NAME, PARAMS, ARGS)                                        \
    EXPORT int NAME PARAMS {                                                 \
        REAL(real, NAME);                                                    \
        char name[1024];                                                     \
        int step = 0;                                                        \
        if (!t_inside && ready()) {                                          \
            pthread_mutex_lock(&g_lock);                                     \
            cl_queue_seen(queue);                                            \
            pthread_mutex_unlock(&g_lock);                                   \
            step = launch_begin(&k_cl, cl_name(kernel, name, sizeof name));  \
        }                                                                    \
        ++t_inside;                                                          \
        const int bad = real ARGS;                                           \
        --t_inside;                                                          \
        if (step) launch_end(&k_cl);                                         \
        return bad;                                                          \
    }
CL_LAUNCH(clEnqueueNDRangeKernel, (void* queue, void* kernel, unsigned dims, const size_t* offset, const size_t* global, const size_t* local, unsigned waits, const void* wait, void* event),
          (queue, kernel, dims, offset, global, local, waits, wait, event))
CL_LAUNCH(clEnqueueTask, (void* queue, void* kernel, unsigned waits, const void* wait, void* event), (queue, kernel, waits, wait, event))
WAIT1(cl, clFinish)
EXPORT int clWaitForEvents(unsigned count, const void* events) {
    REAL(real, clWaitForEvents);
    const int bad = real(count, events);
    if (!t_inside) waited(&k_cl, "clWaitForEvents");
    return bad;
}
EXPORT int clEnqueueReadBuffer(void* queue, void* b, unsigned blocking, size_t offset, size_t bytes, void* to, unsigned waits, const void* wait, void* event) {
    REAL(real, clEnqueueReadBuffer);
    const int bad = real(queue, b, blocking, offset, bytes, to, waits, wait, event);
    if (blocking && !t_inside) waited(&k_cl, "clEnqueueReadBuffer");
    return bad;
}
EXPORT void* clEnqueueMapBuffer(void* queue, void* b, unsigned blocking, uint64_t flags, size_t offset, size_t bytes, unsigned waits, const void* wait, void* event, int* error) {
    REAL(real, clEnqueueMapBuffer);
    void* p = real(queue, b, blocking, flags, offset, bytes, waits, wait, event, error);
    if (blocking && !t_inside) waited(&k_cl, "clEnqueueMapBuffer");
    return p;
}
#endif
