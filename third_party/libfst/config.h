/*
 * libfst's configuration, as blit compiles it (fstapi.c reads this file when
 * FST_INCLUDE_CONFIG is defined). The other files here are libfst's own
 * src/ and LICENSE, unchanged, from https://github.com/gtkwave/libfst at
 * commit b2681f927a092a21b42ba1f3b2a9af831deaf58d (12 Nov 2026); to update
 * them, copy that folder's files over these and say the new commit here and
 * in THIRD_PARTY_NOTICES.md.
 *
 * No parallel writer (blit only reads), so no HAVE_LIBPTHREAD.
 *
 * A file that is cut short or damaged must not take the editor down, and
 * libfst's reader, given one, can end the process or never finish (Nov
 * 2026, every byte of real files changed in turn, tests/timeline_test.cpp):
 *
 * - its own checks end it: abort() after a security check, exit(255) when a
 *   block does not uncompress;
 * - a length read from the file is believed and allocated, and the
 *   allocation's failure not checked, so the next write is to address 0;
 *   or the allocation, of a terabyte, succeeds, and is written out whole
 *   to a file of its own;
 * - a name in a hierarchy cut short is read until a 0 that never comes, at
 *   the end of the file.
 *
 * So, without a change to libfst's own files, each of these goes back
 * instead to where the reader (src/wavefst.cpp) last called blit_fst_catch,
 * which says the file is damaged: abort() and exit(), an allocation of
 * some bytes that fails or that is more than the file could hold (as
 * blit_fst_catch is told: no block of an FST, however it is compressed,
 * comes to more than a few thousand times its size), and a million reads
 * in a row at the end of a file. What libfst has allocated and opened for a
 * file is kept track of (struct blit_fst_own, one for each file read, as it
 * may go on on another thread), so that blit_fst_release frees and closes
 * what is left: libfst's own state cannot be trusted to. With no
 * blit_fst_catch in force (another program built from these sources) each
 * is as libfst has it.
 */
#ifndef BLIT_FST_CONFIG_H
#define BLIT_FST_CONFIG_H

/* (What libfst's own build finds on Linux and macOS.) */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#define HAVE_FSEEKO 1
#if !defined(_WIN32) /* (the Windows agent) */
#define HAVE_REALPATH 1
#endif

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static _Thread_local jmp_buf *blit_fst_jump;
static _Thread_local size_t blit_fst_most;
static _Thread_local unsigned long blit_fst_eofs;

/* What libfst holds for one file: its memory, its files and gzip readers,
   from when it takes them until it gives them back. */
#define BLIT_FST_FILES 16
struct blit_fst_own
{
    void **held;
    size_t count, room;
    FILE *files[BLIT_FST_FILES];
    gzFile gz[BLIT_FST_FILES];
};
static _Thread_local struct blit_fst_own *blit_fst_of;

struct blit_fst_own *blit_fst_own_new(void);
struct blit_fst_own *blit_fst_own_new(void)
{
    return (struct blit_fst_own *)calloc(1, sizeof(struct blit_fst_own));
}

/* (The note of what is held, not what is: that is libfst's still.) */
void blit_fst_own_delete(struct blit_fst_own *own);
void blit_fst_own_delete(struct blit_fst_own *own)
{
    if (own) {
        free(own->held);
        free(own);
    }
}

/* Where libfst's checks go back to, on this thread (NULL: nowhere), the
   most it may allocate at once, and where what it holds is noted. */
void blit_fst_catch(jmp_buf *to, size_t most, struct blit_fst_own *own);
void blit_fst_catch(jmp_buf *to, size_t most, struct blit_fst_own *own)
{
    blit_fst_jump = to;
    blit_fst_most = most;
    blit_fst_eofs = 0;
    blit_fst_of = own;
}

static void blit_fst_keep(void **list, void *p)
{
    if (!p) {
        return;
    }
    for (int i = 0; i < BLIT_FST_FILES; i++) {
        if (!list[i]) {
            list[i] = p;
            return;
        }
    }
}

static void blit_fst_drop(void **list, void *p)
{
    for (int i = 0; i < BLIT_FST_FILES; i++) {
        if (list[i] == p) {
            list[i] = NULL;
        }
    }
}

static FILE *blit_fst_fopen(const char *name, const char *mode)
{
    FILE *f = fopen(name, mode);
    if (blit_fst_of) {
        blit_fst_keep((void **)blit_fst_of->files, f);
    }
    return f;
}

static FILE *blit_fst_tmpfile(void)
{
    FILE *f = tmpfile();
    if (blit_fst_of) {
        blit_fst_keep((void **)blit_fst_of->files, f);
    }
    return f;
}

static int blit_fst_fclose(FILE *f)
{
    if (blit_fst_of) {
        blit_fst_drop((void **)blit_fst_of->files, f);
    }
    return fclose(f);
}

static gzFile blit_fst_gzdopen(int fd, const char *mode)
{
    gzFile g = gzdopen(fd, mode);
    if (blit_fst_of) {
        blit_fst_keep((void **)blit_fst_of->gz, g);
    }
    return g;
}

static int blit_fst_gzclose(gzFile g)
{
    if (blit_fst_of) {
        blit_fst_drop((void **)blit_fst_of->gz, g);
    }
    return gzclose(g);
}

/* After libfst came back to blit_fst_catch's place: the files it left
   open closed, and its memory freed. */
void blit_fst_release(struct blit_fst_own *own);
void blit_fst_release(struct blit_fst_own *own)
{
    if (!own) {
        return;
    }
    for (int i = 0; i < BLIT_FST_FILES; i++) {
        if (own->files[i]) {
            fclose(own->files[i]);
            own->files[i] = NULL;
        }
        if (own->gz[i]) {
            gzclose(own->gz[i]);
            own->gz[i] = NULL;
        }
    }
    while (own->count) {
        free(own->held[--own->count]);
    }
}

static _Noreturn void blit_fst_fail(int code)
{
    if (blit_fst_jump) {
        longjmp(*blit_fst_jump, 1);
    }
    if (code < 0) {
        abort();
    }
    exit(code);
}

/* Memory given to libfst, noted as held (p: NULL where there was none of n bytes). */
static void *blit_fst_held(void *p, size_t n)
{
    struct blit_fst_own *own = blit_fst_of;
    if (!p) {
        if (n && blit_fst_jump) {
            longjmp(*blit_fst_jump, 1);
        }
        return p;
    }
    if (own && own->count == own->room) {
        size_t room = own->room ? own->room * 2 : 64;
        void **held = (void **)realloc(own->held, room * sizeof(void *));
        if (!held) {
            free(p);
            if (blit_fst_jump) {
                longjmp(*blit_fst_jump, 1);
            }
            return NULL;
        }
        own->held = held;
        own->room = room;
    }
    if (own) {
        own->held[own->count++] = p;
    }
    return p;
}

/* (From the last back: what is freed is mostly what was taken last.) */
static void blit_fst_given(void *p)
{
    struct blit_fst_own *own = blit_fst_of;
    if (!own || !p) {
        return;
    }
    for (size_t i = own->count; i-- > 0;) {
        if (own->held[i] == p) {
            own->held[i] = own->held[--own->count];
            return;
        }
    }
}

static void blit_fst_free(void *p)
{
    blit_fst_given(p);
    free(p);
}

static char *blit_fst_strdup(const char *s)
{
    return (char *)blit_fst_held(strdup(s), 1);
}

static void blit_fst_size(size_t n, size_t size)
{
    if (blit_fst_jump && size && n > blit_fst_most / size) {
        longjmp(*blit_fst_jump, 1);
    }
}

static void *blit_fst_malloc(size_t n)
{
    blit_fst_size(n, 1);
    return blit_fst_held(malloc(n), n);
}

static void *blit_fst_calloc(size_t n, size_t size)
{
    blit_fst_size(n, size);
    return blit_fst_held(calloc(n, size), n * size);
}

static void *blit_fst_realloc(void *p, size_t n)
{
    void *q;
    blit_fst_size(n, 1);
    if (!p) {
        return blit_fst_held(malloc(n), n);
    }
    blit_fst_given(p);
    q = realloc(p, n);
    if (!q && n) {
        blit_fst_held(p, 1); /* (it is held still) */
    }
    return blit_fst_held(q, n);
}

static int blit_fst_fgetc(FILE *f)
{
    int c = fgetc(f);
    if (c != EOF) {
        blit_fst_eofs = 0;
    } else if (++blit_fst_eofs > 1000000 && blit_fst_jump) {
        longjmp(*blit_fst_jump, 1);
    }
    return c;
}

#define abort() blit_fst_fail(-1)
#define exit(code) blit_fst_fail(code)
#define malloc(n) blit_fst_malloc(n)
#define calloc(n, size) blit_fst_calloc((n), (size))
#define realloc(p, n) blit_fst_realloc((p), (n))
#define free(p) blit_fst_free(p)
#undef strdup
#define strdup(s) blit_fst_strdup(s)
#define fgetc(f) blit_fst_fgetc(f)
#define fopen(name, mode) blit_fst_fopen((name), (mode))
#define tmpfile() blit_fst_tmpfile()
#define fclose(f) blit_fst_fclose(f)
#define gzdopen(fd, mode) blit_fst_gzdopen((fd), (mode))
#define gzclose(g) blit_fst_gzclose(g)

#endif
