/* The logic's side of its calls to the board (blit writes this file: it is
 * made again at each build). blit has the link to the board: this program
 * reaches it by a socket of this machine's, whose path is in the file
 * `link` of the run's folder, so that any way of starting the program will
 * do (blit, a debugger, a terminal), and the board is left as it is while
 * the program ends and starts again. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "blit_host.h"

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

enum { MOST = 1 << 16, HEAD = 8 };

static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER;
static int link_fd = -1;
static uint8_t asked[HEAD + MOST], told[MOST];
static struct blit_wire out, in;

static void give_up(const char* text) {
    fflush(stdout);
    fprintf(stderr, "board: %s\n", text);
    fflush(NULL);
    _exit(4);
}

static int whole(void* p, size_t n, int writing) {
    char* at = (char*)p;
    while (n) {
        const ssize_t k = writing ? write(link_fd, at, n) : read(link_fd, at, n);
        if (k > 0) at += k, n -= (size_t)k;
        else if (k == 0 || errno != EINTR) return 0;
    }
    return 1;
}

static void put32(uint8_t* p, uint32_t v) {
    int i;
    for (i = 0; i < 4; ++i) p[i] = (uint8_t)(v >> (8 * i));
}
static uint32_t get32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

/* What is in `asked` sent (HEAD: its length, and which call), and the answer
 * taken into `told`: its length, and 0, or 1 where it is why there is none. */
static size_t exchange(uint32_t call, size_t n, const char* name) {
    uint8_t head[HEAD];
    size_t got = 0;
    put32(asked, (uint32_t)n);
    put32(asked + 4, call);
    if (!whole(asked, HEAD + n, 1) || !whole(head, HEAD, 0) || (got = get32(head)) > MOST || !whole(told, got, 0)) give_up("blit has let go of the board");
    if (get32(head + 4)) {
        char text[600];
        snprintf(text, sizeof text, "%s%s%.*s", name, *name ? ": " : "", (int)(got < 500 ? got : 500), (const char*)told);
        give_up(text);
    }
    return got;
}

static void reach(void) {
    char path[4096];
    struct sockaddr_un to;
    FILE* f;
    size_t n = 0;
    const char* dir = getenv("BLIT_BOARD_DIR");
    snprintf(path, sizeof path, "%s/link", dir && *dir ? dir : blit_folder);
    memset(&to, 0, sizeof to);
    to.sun_family = AF_UNIX;
    f = fopen(path, "r");
    if (f) {
        n = fread(to.sun_path, 1, sizeof to.sun_path - 1, f);
        fclose(f);
    }
    if (n) link_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (link_fd < 0 || connect(link_fd, (const struct sockaddr*)&to, sizeof to) != 0)
        give_up("blit has no link to the board open (\"Run the logic here, its hardware calls on the board\")");
    signal(SIGPIPE, SIG_IGN);
    /* (Call 0: which layer this program was built with, and its process.) */
    put32(asked + HEAD, blit_layer);
    put32(asked + HEAD + 4, (uint32_t)getpid());
    exchange(0, 8, "");
}

struct blit_wire* blit_begin(void) {
    pthread_mutex_lock(&one);
    if (link_fd < 0) reach();
    memset(&out, 0, sizeof out);
    out.at = asked + HEAD, out.end = asked + sizeof asked;
    return &out;
}

struct blit_wire* blit_ask(uint32_t call, const char* name) {
    if (out.wrong) {
        char text[200];
        snprintf(text, sizeof text, "%s: what it is given is more than 64 KB", name);
        give_up(text);
    }
    memset(&in, 0, sizeof in);
    in.end = told + exchange(call, (size_t)(out.at - asked - HEAD), name);
    in.at = told;
    return &in;
}

void blit_end(const char* name) {
    if (in.wrong) {
        char text[200];
        snprintf(text, sizeof text, "%s: %s", name, in.wrong == BLIT_TOO_WIDE ? "the board gave a number that does not fit its type on this machine" : "the board's answer is not what the layer says (is its program built from the same header?)");
        give_up(text);
    }
    pthread_mutex_unlock(&one);
}
