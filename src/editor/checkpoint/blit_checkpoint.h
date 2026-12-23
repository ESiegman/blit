/* Checkpoints of a simulated design, whatever the simulator (blit writes
 * this file: it is made again at each run). A simulator's own part
 * (blit_checkpoint_vpi.c, blit_checkpoint_main.cpp) lists the design's
 * variables and says when the simulation has come to a time and settled;
 * this keeps their values in a file at the times asked for, and puts one
 * file's back.
 *
 * $BLIT_CHECKPOINTS is the folder of all of it. What it is told there:
 *   plan.txt    "at FS" (a time), "every FS", "most N" (checkpoints kept),
 *               "from FILE" (restart from that one); times in femtoseconds
 *   kinds.txt   "MODULE.NAME derived" (worked out from others: neither
 *               saved nor put back) or "MODULE.NAME state" (it must be as
 *               saved when the design wakes)
 *   starts.txt  "MODULE.NAME BITS": what a register the checkpoint knows
 *               nothing of starts with
 *   instances.txt  "MODULE.INSTANCE MODULE": what each instance is of, for
 *               a simulator that does not say it
 * What it writes: state-N.txt, a checkpoint each (the time, then a line a
 * variable: its path, bits, words, and their values in hex, one that goes
 * on as V*N, one with unknown bits as V/U, as VPI has them); and
 * restored.txt, what was new and what was gone.
 *
 * It ends the simulator with status 97 where the checkpoint cannot be used,
 * and says why in unusable.txt. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BLIT_UNUSABLE 97
#define BLIT_NEVER UINT64_MAX

enum blit_kind { BLIT_PLAIN, BLIT_DERIVED, BLIT_STATE };

struct blit_var {
    char* path;   /* tb.u_dut.count */
    char* name;   /* counter.count: its module's name and its own (whatever block of it it is in) */
    uint32_t bits, words;
    enum blit_kind kind;
    int cut;      /* (one of blit_checkpoint.sv's own) */
    int saved;    /* (the checkpoint restarted from has it) */
    void* at;     /* the simulator's own */
    uint32_t *a, *b; /* what is to be put back (null: nothing) */
};

/* The simulator's own part has these: one word's value, as VPI's aval and bval. */
static void blit_get(const struct blit_var* v, uint32_t word, uint32_t* a, uint32_t* b);
static void blit_put(const struct blit_var* v, uint32_t word, const uint32_t* a, const uint32_t* b);

struct blit_pair { char *name, *value; };
struct blit_pairs { struct blit_pair* all; size_t n; };

static struct {
    const char* folder;
    struct blit_var* vars;
    size_t n, room;
    struct blit_pairs kinds, starts;
    uint64_t *at, every, next_every; /* in the simulation's ticks */
    size_t n_at, next_at;
    uint32_t most, saved;
    int precision;                   /* a tick is 10^precision s */
    char* from;
    uint64_t wake;                   /* the checkpoint restarted from (BLIT_NEVER: none) */
} blit;

static FILE* blit_open(const char* name, const char* how);

static void blit_unusable(const char* why, const char* what) {
    FILE* f = blit_open("unusable.txt", "w");
    if (f) fprintf(f, "%s%s\n", why, what), fclose(f);
    fflush(stdout);
    fprintf(stderr, "checkpoint: %s%s\n", why, what);
    fflush(stderr);
    exit(BLIT_UNUSABLE);
}

static void* blit_room(void* p, size_t n) {
    p = realloc(p, n ? n : 1);
    if (!p) blit_unusable("out of memory", "");
    return p;
}

static char* blit_copy(const char* s) {
    const size_t n = strlen(s) + 1;
    return (char*)memcpy(blit_room(0, n), s, n);
}

static FILE* blit_open(const char* name, const char* how) {
    char path[4096];
    snprintf(path, sizeof path, "%s/%s", blit.folder, name);
    return fopen(path, how);
}

/* A line of a file, however long, without its end; 0 past the last. */
static int blit_line(FILE* f, char** line, size_t* room) {
    size_t n = 0;
    int c;
    while ((c = getc(f)) != EOF && c != '\n') {
        if (n + 2 > *room) *line = (char*)blit_room(*line, *room = *room ? *room * 2 : 256);
        (*line)[n++] = (char)c;
    }
    if (c == EOF && !n) return 0;
    if (!*room) *line = (char*)blit_room(*line, *room = 256);
    (*line)[n] = 0;
    return 1;
}

static int blit_by_name(const void* x, const void* y) { return strcmp(((const struct blit_pair*)x)->name, ((const struct blit_pair*)y)->name); }

static struct blit_pairs blit_pairs_read(const char* name) {
    struct blit_pairs p = {0, 0};
    FILE* f = blit_open(name, "r");
    char* line = 0;
    size_t room = 0;
    while (f && blit_line(f, &line, &room)) {
        char* gap = strchr(line, ' ');
        if (!gap) continue;
        *gap = 0;
        if (!(p.n & (p.n + 1))) p.all = (struct blit_pair*)blit_room(p.all, (p.n * 2 + 2) * sizeof *p.all);
        p.all[p.n].name = blit_copy(line);
        p.all[p.n++].value = blit_copy(gap + 1);
    }
    if (f) fclose(f);
    free(line);
    if (p.n) qsort(p.all, p.n, sizeof *p.all, blit_by_name);
    return p;
}

static const char* blit_said(const struct blit_pairs* p, const char* name) {
    struct blit_pair key;
    const struct blit_pair* found;
    memcpy(&key.name, &name, sizeof name);
    if (!p->n) return 0;
    found = (const struct blit_pair*)bsearch(&key, p->all, p->n, sizeof *p->all, blit_by_name);
    return found ? found->value : 0;
}

static int blit_by_time(const void* x, const void* y) {
    const uint64_t a = *(const uint64_t*)x, b = *(const uint64_t*)y;
    return a < b ? -1 : a > b;
}

/* Femtoseconds in ticks (rounded up to one: 0 would never end). */
static uint64_t blit_ticks(const char* fs) {
    uint64_t t = strtoull(fs, 0, 10);
    int p;
    for (p = -15; p < blit.precision; ++p) t = t / 10 + (t % 10 != 0);
    for (p = -15; p > blit.precision; --p) t *= 10;
    return t ? t : 1;
}

/* Before the simulation starts: what is asked of it. 0: nothing is. */
static int blit_begin(int precision) {
    FILE* f;
    char* line = 0;
    size_t room = 0;
    memset(&blit, 0, sizeof blit);
    blit.folder = getenv("BLIT_CHECKPOINTS");
    blit.precision = precision;
    blit.wake = BLIT_NEVER;
    blit.most = 100;
    if (!blit.folder || !*blit.folder || !(f = blit_open("plan.txt", "r"))) return 0;
    while (blit_line(f, &line, &room)) {
        if (!strncmp(line, "at ", 3)) {
            blit.at = (uint64_t*)blit_room(blit.at, (blit.n_at + 1) * sizeof *blit.at);
            blit.at[blit.n_at++] = blit_ticks(line + 3);
        } else if (!strncmp(line, "every ", 6)) blit.next_every = blit.every = blit_ticks(line + 6);
        else if (!strncmp(line, "most ", 5)) blit.most = (uint32_t)strtoul(line + 5, 0, 10);
        else if (!strncmp(line, "from ", 5)) blit.from = blit_copy(line + 5);
    }
    fclose(f);
    free(line);
    if (blit.n_at) qsort(blit.at, blit.n_at, sizeof *blit.at, blit_by_time);
    blit.kinds = blit_pairs_read("kinds.txt");
    blit.starts = blit_pairs_read("starts.txt");
    return 1;
}

/* What of a cut's is read or put. */
static int blit_cut_has(const char* own) {
    static const char* const kNames[] = {"asleep", "held", "now", "sum", "loose", "late", "flush"};
    size_t i;
    for (i = 0; i < sizeof kNames / sizeof *kNames; ++i)
        if (!strcmp(own, kNames[i])) return 1;
    return 0;
}

/* A variable of the design's, or of a cut's (`cut`). */
static void blit_add(const char* path, const char* module, const char* own, uint32_t bits, uint32_t words, int cut, void* at) {
    struct blit_var v;
    const size_t n = strlen(module) + strlen(own) + 2;
    const char *kind, *dot = strrchr(own, '.');
    memset(&v, 0, sizeof v);
    if (dot) own = dot + 1;
    if (cut && !blit_cut_has(own)) return;
    if (!bits || !words) return;
    v.name = (char*)blit_room(0, n);
    snprintf(v.name, n, "%s.%s", module, own);
    kind = cut ? "state" : blit_said(&blit.kinds, v.name);
    v.kind = !kind ? BLIT_PLAIN : !strcmp(kind, "derived") ? BLIT_DERIVED : BLIT_STATE;
    if (v.kind == BLIT_DERIVED) {
        free(v.name);
        return;
    }
    v.path = blit_copy(path);
    v.bits = bits, v.words = words, v.cut = cut, v.at = at;
    if (blit.n == blit.room) blit.vars = (struct blit_var*)blit_room(blit.vars, (blit.room = blit.room * 2 + 64) * sizeof *blit.vars);
    blit.vars[blit.n++] = v;
}

static int blit_by_path(const void* x, const void* y) { return strcmp(((const struct blit_var*)x)->path, ((const struct blit_var*)y)->path); }

static uint32_t blit_chunks(const struct blit_var* v) { return (v->bits + 31) / 32; }

static struct blit_var* blit_find(const char* path) {
    struct blit_var key;
    memset(&key, 0, sizeof key);
    memcpy(&key.path, &path, sizeof path);
    return blit.n ? (struct blit_var*)bsearch(&key, blit.vars, blit.n, sizeof *blit.vars, blit_by_path) : 0;
}

/* A cut's variable of this name (null: past the last): the i'th cut's. */
static struct blit_var* blit_cut(const char* name, size_t* from) {
    for (; *from < blit.n; ++*from) {
        const char* dot = strrchr(blit.vars[*from].path, '.');
        if (blit.vars[*from].cut && dot && !strcmp(dot + 1, name)) return &blit.vars[(*from)++];
    }
    return 0;
}

static void blit_put_number(const struct blit_var* v, uint32_t n) {
    const uint32_t c = blit_chunks(v);
    uint32_t* a = (uint32_t*)blit_room(0, 2 * c * sizeof *a);
    memset(a, 0, 2 * c * sizeof *a);
    a[0] = n;
    blit_put(v, 0, a, a + c);
    free(a);
}

static uint32_t blit_number(const struct blit_var* v) {
    const uint32_t c = blit_chunks(v);
    uint32_t* a = (uint32_t*)blit_room(0, 2 * c * sizeof *a), n;
    blit_get(v, 0, a, a + c);
    n = a[0] & ~a[c];
    free(a);
    return n;
}

static void blit_put_all(const char* name, uint32_t n) {
    size_t i = 0;
    const struct blit_var* v;
    while ((v = blit_cut(name, &i))) blit_put_number(v, n);
}

/* ---- saving ---- */

static void blit_hex(FILE* f, const uint32_t* w, uint32_t chunks) {
    uint32_t i = chunks;
    while (i > 1 && !w[i - 1]) --i;
    fprintf(f, "%x", w[i - 1]);
    while (--i) fprintf(f, "%08x", w[i - 1]);
}

static void blit_keep(uint64_t now) {
    char name[64], temp[4096], path[4096];
    FILE* f;
    size_t i;
    if (blit.every && blit.saved >= blit.most) {
        /* (Twice as far apart from here on, those between them gone.) */
        uint32_t k, left = 0;
        for (k = 1; k <= blit.saved; ++k) {
            snprintf(path, sizeof path, "%s/state-%u.txt", blit.folder, k);
            if (k % 2) remove(path);
            else snprintf(temp, sizeof temp, "%s/state-%u.txt", blit.folder, ++left), rename(path, temp);
        }
        blit.saved = left;
        blit.every *= 2;
        blit.next_every = (now / blit.every + (now % blit.every != 0)) * blit.every;
        if (blit.next_every != now && (blit.next_at >= blit.n_at || blit.at[blit.next_at] != now)) return;
    }
    snprintf(name, sizeof name, "state-%u.txt", ++blit.saved);
    snprintf(path, sizeof path, "%s/%s", blit.folder, name);
    snprintf(temp, sizeof temp, "%s/saving.txt", blit.folder);
    f = fopen(temp, "w");
    if (!f) blit_unusable("cannot write ", temp);
    fprintf(f, "time %llu %d\n", (unsigned long long)now, blit.precision);
    for (i = 0; i < blit.n; ++i) {
        const struct blit_var* v = &blit.vars[i];
        const uint32_t c = blit_chunks(v);
        uint32_t *w = (uint32_t*)blit_room(0, 4 * c * sizeof *w), *was = w + 2 * c, k, same = 0;
        fprintf(f, "%s %u %u", v->path, v->bits, v->words);
        for (k = 0; k <= v->words; ++k) {
            if (k < v->words) blit_get(v, k, w, w + c);
            if (k && k < v->words && !memcmp(w, was, 2 * c * sizeof *w)) {
                ++same;
                continue;
            }
            if (same) fprintf(f, "*%u", same + 1), same = 0;
            if (k == v->words) break;
            {
                uint32_t j, unknown = 0;
                fputc(' ', f);
                blit_hex(f, w, c);
                for (j = 0; j < c; ++j) unknown |= w[c + j];
                if (unknown) fputc('/', f), blit_hex(f, w + c, c);
            }
            memcpy(was, w, 2 * c * sizeof *w);
        }
        fputc('\n', f);
        free(w);
    }
    if (fclose(f) || rename(temp, path)) blit_unusable("cannot write ", path);
    i = 0;
    {
        const struct blit_var* v;
        while ((v = blit_cut("flush", &i))) blit_put_number(v, blit.saved & 1);
    }
}

/* The next time something is to be done (BLIT_NEVER: none is). */
static uint64_t blit_due(void) {
    uint64_t t = blit.wake;
    if (blit.from) return t;
    if (blit.every) t = blit.next_every;
    if (blit.next_at < blit.n_at && blit.at[blit.next_at] < t) t = blit.at[blit.next_at];
    return t;
}

/* The simulation is at `now`, a time that was due, and has settled. */
static void blit_save(uint64_t now) {
    if (blit.every && blit.next_every <= now) blit.next_every += blit.every;
    while (blit.next_at < blit.n_at && blit.at[blit.next_at] <= now) ++blit.next_at;
    blit_keep(now);
}

/* ---- restarting ---- */

/* The values after a path, its bits and its words, onto the variable. */
static int blit_values(struct blit_var* v, const char* s) {
    const uint32_t c = blit_chunks(v);
    uint32_t k = 0;
    v->a = (uint32_t*)blit_room(0, 2 * (size_t)c * v->words * sizeof *v->a);
    v->b = v->a + (size_t)c * v->words;
    memset(v->a, 0, 2 * (size_t)c * v->words * sizeof *v->a);
    while (k < v->words) {
        uint32_t *into = v->a + (size_t)k * c, times = 1, t;
        int part;
        while (*s == ' ') ++s;
        for (part = 0; part < 2; ++part) {
            size_t n = strspn(s, "0123456789abcdef"), i;
            if (!n || n > c * 8) return 0;
            for (i = 0; i < n; ++i) {
                const char ch = s[n - 1 - i];
                into[i / 8] |= (uint32_t)(ch <= '9' ? ch - '0' : ch - 'a' + 10) << (i % 8 * 4);
            }
            s += n;
            if (part || *s != '/') break;
            ++s;
            into = v->b + (size_t)k * c;
        }
        if (*s == '*') times = (uint32_t)strtoul(s + 1, (char**)(uintptr_t)&s, 10);
        if (!times || times > v->words - k) return 0;
        for (t = 1; t < times; ++t) {
            memcpy(v->a + (size_t)(k + t) * c, v->a + (size_t)k * c, c * sizeof *v->a);
            memcpy(v->b + (size_t)(k + t) * c, v->b + (size_t)k * c, c * sizeof *v->b);
        }
        k += times;
    }
    return 1;
}

/* What a register starts with, in bits (the last the lowest), one digit for all of them, onto each word. */
static void blit_start(struct blit_var* v, const char* bits) {
    const uint32_t c = blit_chunks(v), n = (uint32_t)strlen(bits);
    uint32_t w, i;
    for (w = 0; w < v->words; ++w)
        for (i = 0; i < v->bits; ++i) {
            const char ch = n == 1 ? bits[0] : i < n ? bits[n - 1 - i] : '0';
            uint32_t *a = v->a + (size_t)w * c + i / 32, *b = v->b + (size_t)w * c + i / 32;
            *a = (*a & ~(1u << i % 32)) | (uint32_t)(ch != '0') << i % 32;
            *b = (*b & ~(1u << i % 32)) | (uint32_t)(ch == 'x') << i % 32;
        }
}

/* Every variable is listed: they are put in order, and a checkpoint to
 * restart from is read; the design sleeps from the first moment. */
static void blit_listed(void) {
    FILE* f;
    char* line = 0;
    size_t room = 0, i;
    if (blit.n) qsort(blit.vars, blit.n, sizeof *blit.vars, blit_by_path);
    if (!blit.from) return;
    if (!(f = blit_open(blit.from, "r")) || !blit_line(f, &line, &room) || strncmp(line, "time ", 5)) blit_unusable("not there: ", blit.from);
    {
        char* end;
        blit.wake = strtoull(line + 5, &end, 10);
        if (strtol(end, 0, 10) != blit.precision) blit_unusable("the simulation's time is counted in other steps now", "");
    }
    while (blit_line(f, &line, &room)) {
        char *gap = strchr(line, ' '), *end;
        struct blit_var* v;
        uint32_t bits, words;
        if (!gap) continue;
        *gap = 0;
        bits = (uint32_t)strtoul(gap + 1, &end, 10), words = (uint32_t)strtoul(end, &end, 10);
        if (!(v = blit_find(line))) continue; /* (blit_woken says so) */
        if (v->bits != bits || v->words != words) blit_unusable("it is another size now: ", line);
        if (!blit_values(v, end)) blit_unusable("its saved value cannot be read: ", line);
        v->saved = 1;
    }
    fclose(f);
    free(line);
    for (i = 0; i < blit.n; ++i) {
        const struct blit_var *v = &blit.vars[i], *held;
        const char* dot = strrchr(v->path, '.');
        char path[4096];
        if (!v->cut || !dot || strcmp(dot + 1, "now")) continue;
        if (!v->saved) blit_unusable("not in the checkpoint: ", v->path);
        snprintf(path, sizeof path, "%.*s.held", (int)(dot - v->path), v->path);
        if (!(held = blit_find(path)) || held->bits != v->bits) blit_unusable("the simulator does not show ", path);
        blit_put(held, 0, v->a, v->b);
    }
}

static void blit_words(const struct blit_var* v, uint32_t word, uint32_t* w) { blit_get(v, word, w, w + blit_chunks(v)); }

/* Whether the cuts are where they were: the same inputs, after the same steps. */
static void blit_same_run(void) {
    static const char* const kSame[] = {"now", "sum"};
    static const char kNot[] = "the testbench did not do as it did in the run the checkpoint is of";
    struct blit_var* v;
    size_t i, k;
    for (k = 0; k < 2; ++k)
        for (i = 0; (v = blit_cut(kSame[k], &i));) {
            const size_t n = 2 * (size_t)blit_chunks(v) * sizeof(uint32_t);
            uint32_t* w = (uint32_t*)blit_room(0, n);
            blit_words(v, 0, w);
            if (!v->saved || memcmp(w, v->a, n)) blit_unusable(kNot, "");
            free(w);
        }
    for (i = 0; (v = blit_cut("late", &i));)
        if (blit_number(v)) blit_unusable(kNot, "");
    for (i = 0; (v = blit_cut("loose", &i));)
        if (v->a && v->a[0]) blit_unusable("the design's outputs changed by themselves, not only as its inputs did: ", v->path);
}

/* At the checkpoint, everything settled: the design's state put back.
 * Called again each time it has settled after that, until it gives 0: all
 * of it is as it was saved. (A clock the design makes itself rises as it is
 * put back, and sets others going: they are put right the next time. What
 * blit could not tell to be state may be worked out anew instead, and is
 * left to be after a few times.) */
static int blit_put_back(int pass) {
    size_t i;
    int differ = 0;
    if (!pass) blit_same_run();
    for (i = 0; i < blit.n; ++i) {
        struct blit_var* v = &blit.vars[i];
        const uint32_t c = blit_chunks(v);
        uint32_t *w, k;
        if (v->cut || (pass > 8 && v->kind != BLIT_STATE)) continue;
        w = (uint32_t*)blit_room(0, 2 * (size_t)c * sizeof *w);
        if (!pass && !v->saved) {
            /* (New: what it starts with, else what it has now.) */
            const char* start = blit_said(&blit.starts, v->name);
            v->a = (uint32_t*)blit_room(0, 2 * (size_t)c * v->words * sizeof *v->a);
            v->b = v->a + (size_t)c * v->words;
            for (k = 0; k < v->words; ++k) blit_get(v, k, v->a + (size_t)k * c, v->b + (size_t)k * c);
            if (start) blit_start(v, start);
        }
        for (k = 0; k < v->words; ++k) {
            const uint32_t *a = v->a + (size_t)k * c, *b = v->b + (size_t)k * c;
            blit_words(v, k, w);
            if (!memcmp(w, a, c * sizeof *w) && !memcmp(w + c, b, c * sizeof *w)) continue;
            if (pass > 62) blit_unusable("it does not stay as it was saved: ", v->path);
            blit_put(v, k, a, b);
            ++differ;
        }
        free(w);
    }
    return differ;
}

/* The state is back: what is new and what is gone said ("new PATH BITS
 * WORDS starts V", or "holds V" for one nothing says the start of; "gone
 * PATH"; "back N"), and the design woken. */
static void blit_woken(void) {
    FILE *f = blit_open("restored.txt", "w"), *was = blit_open(blit.from, "r");
    char* line = 0;
    size_t room = 0, i, back = 0;
    if (!f || !was) blit_unusable("cannot write ", "restored.txt");
    fprintf(f, "time %llu %d\n", (unsigned long long)blit.wake, blit.precision);
    blit_line(was, &line, &room);
    while (blit_line(was, &line, &room)) {
        char* gap = strchr(line, ' ');
        if (gap) *gap = 0;
        if (!blit_find(line)) fprintf(f, "gone %s\n", line);
    }
    for (i = 0; i < blit.n; ++i) {
        const struct blit_var* v = &blit.vars[i];
        if (v->cut) continue;
        if (v->saved) {
            ++back;
            continue;
        }
        fprintf(f, "new %s %u %u %s ", v->path, v->bits, v->words, blit_said(&blit.starts, v->name) ? "starts" : "holds");
        blit_hex(f, v->a, blit_chunks(v));
        {
            uint32_t j, unknown = 0;
            for (j = 0; j < blit_chunks(v); ++j) unknown |= v->b[j];
            if (unknown) fputc('/', f), blit_hex(f, v->b, blit_chunks(v));
        }
        fputc('\n', f);
    }
    fprintf(f, "back %lu\n", (unsigned long)back);
    fclose(was);
    fclose(f);
    free(line);
    printf("checkpoint: the design goes on from its state at %llu\n", (unsigned long long)blit.wake);
    fflush(stdout);
    blit_put_all("asleep", 0);
}
