/* blit's kernel for C and C++ cells (src/editor/nativekernel.hpp), compiled
   on the machine it runs on by the compiler the cells are compiled by, as C
   or as C++. It keeps a program going: each cell comes as a whole source
   file, is compiled to a shared library, loaded into the program and run
   there, so that what it defined is there for the next.

   A cell runs in a fork of the program. If it ends well, the fork goes on
   as the program and the one it came from ends; if it crashes, is
   interrupted or throws, the fork is gone and the program is as it was
   before the cell. (With threads left running by an earlier cell, which a
   fork would not have, the cell runs in the program itself.)

   Its first process only waits for the others, so that whoever started it
   sees one program from start to end. Another, in a session of its own,
   removes the folder it works in once all are gone, however they went.

     blit_cellhost FOLDER TOKEN ENDING NAME
       BLIT_CELL_COMPILE   the compiler's words, for sh: the source is "$1", the library "$2"

   Read, a line each:  TOKEN run N BYTES     and then so many bytes, a source
                       TOKEN look N BYTES    the same, leaving nothing behind
   Written, among what the cells print:
                       \x1eTOKEN N STATUS\x1e   what was asked as N is done
                       \x1eTOKEN!\x1e           what comes until then is an error's text
                       \x1eTOKEN+\x1e           and from here it is a cell's own output again */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif
void blit_cell_error(const char* text); /* (the cells', for an exception nothing caught) */
#ifdef __cplusplus
}
#endif

static const char *folder, *token, *ending;
static int asks = -1; /* what is asked is read from here */
static char* had;     /* read, and not yet used */
static size_t had_n, had_room;

static void put(const char* s, size_t n) {
    while (n) {
        const ssize_t k = write(1, s, n);
        if (k > 0) s += k, n -= (size_t)k;
        else if (k < 0 && errno != EINTR) _exit(1);
    }
}

static void mark(const char* what) {
    char b[200];
    fflush(NULL);
    put(b, (size_t)snprintf(b, sizeof b, "\x1e%s%s\x1e", token, what));
}

static void done(const char* n, int status) {
    char b[64];
    snprintf(b, sizeof b, " %.40s %d", n, status);
    mark(b);
}

void blit_cell_error(const char* text) {
    mark("!");
    put(text, strlen(text));
}

/* More of what is asked; 0 at its end. */
static int more(void) {
    ssize_t k;
    if (had_n + 65536 > had_room) {
        had_room = had_room * 2 + 65536;
        had = (char*)realloc(had, had_room);
        if (!had) return 0;
    }
    do k = read(asks, had + had_n, had_room - had_n);
    while (k < 0 && errno == EINTR);
    if (k <= 0) return 0;
    had_n += (size_t)k;
    return 1;
}

static void used(size_t n) {
    memmove(had, had + n, had_n - n);
    had_n -= n;
}

static int threads(void) {
#if defined(__APPLE__)
    thread_act_array_t all;
    mach_msg_type_number_t n = 1;
    if (task_threads(mach_task_self(), &all, &n) != KERN_SUCCESS) return 1;
    for (mach_msg_type_number_t k = 0; k < n; ++k) mach_port_deallocate(mach_task_self(), all[k]);
    vm_deallocate(mach_task_self(), (vm_address_t)all, n * sizeof *all);
    return (int)n;
#else
    int n = 0;
    struct dirent* e;
    DIR* d = opendir("/proc/self/task");
    if (!d) return 1;
    while ((e = readdir(d))) n += e->d_name[0] != '.';
    closedir(d);
    return n;
#endif
}

/* The source compiled; what the compiler says shown as an error's text if
   it fails, and as the cell's output if it warns. */
static int compiled(const char* source, const char* library) {
    int p[2], status = 0;
    pid_t pid;
    char* said = NULL;
    size_t n = 0, room = 0;
    if (pipe(p) != 0) return blit_cell_error(strerror(errno)), 0;
    pid = fork();
    if (pid < 0) return blit_cell_error(strerror(errno)), close(p[0]), close(p[1]), 0;
    if (!pid) {
        signal(SIGINT, SIG_DFL);
        dup2(p[1], 1), dup2(p[1], 2);
        close(p[0]), close(p[1]);
        execl("/bin/sh", "sh", "-c", getenv("BLIT_CELL_COMPILE"), "sh", source, library, (char*)NULL);
        _exit(127);
    }
    close(p[1]);
    for (;;) {
        ssize_t k;
        if (n + 65536 > room) {
            char* const larger = (char*)realloc(said, room = room * 2 + 65536);
            if (!larger) break;
            said = larger;
        }
        k = read(p[0], said + n, room - n);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) break;
        n += (size_t)k;
    }
    close(p[0]);
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (n || status) mark("!");
    if (n) put(said, n);
    if (!status && n) mark("+");
    free(said);
    return !status;
}

/* The library loaded and its cell run: its status. */
static int ran(const char* library) {
    int (*cell)(void);
    int status;
    void* const so = dlopen(library, RTLD_NOW | RTLD_GLOBAL);
    unlink(library);
    if (!so) return blit_cell_error(dlerror()), 1;
    *(void**)&cell = dlsym(so, "blit_cell_run");
    status = cell ? cell() & 255 : 0;
    fflush(NULL);
    return status;
}

/* One cell: in a fork, which returns in place of this process if it ends
   well (and is to stay). */
static void run(const char* n, const char* library, int stays) {
    int p[2], status = 0;
    char ok = 0;
    ssize_t k;
    pid_t pid;
    if (threads() > 1 && stays) {
        signal(SIGINT, SIG_DFL);
        status = ran(library);
        signal(SIGINT, SIG_IGN);
        done(n, status);
        return;
    }
    fflush(NULL);
    if (pipe(p) != 0 || (pid = fork()) < 0) {
        blit_cell_error(strerror(errno));
        done(n, 1);
        return;
    }
    if (!pid) {
        close(p[0]);
        fcntl(p[1], F_SETFD, FD_CLOEXEC);
        signal(SIGINT, SIG_DFL);
        status = ran(library);
        if (status || !stays) _exit(status);
        signal(SIGINT, SIG_IGN);
        do k = write(p[1], "k", 1);
        while (k < 0 && errno == EINTR);
        close(p[1]);
        done(n, 0);
        return;
    }
    close(p[1]);
    fcntl(p[0], F_SETFL, O_NONBLOCK);
    /* (Its end is seen by waiting for it, not by the pipe's end: a program
       it left running holds that open.) */
    for (;;) {
        const pid_t gone = waitpid(pid, &status, WNOHANG);
        if (gone == pid) break;
        k = read(p[0], &ok, 1);
        if (k == 1) _exit(0);
        usleep(2000);
    }
    if (read(p[0], &ok, 1) == 1) _exit(0); /* (it stayed, and has been ended since) */
    close(p[0]);
    unlink(library);
    if (WIFSIGNALED(status)) done(n, 128 + WTERMSIG(status));
    else done(n, WEXITSTATUS(status) || !stays ? WEXITSTATUS(status) : 1000); /* (1000: it called exit(0)) */
}

static void remove_folder(void) {
    struct dirent* e;
    DIR* const d = opendir(folder);
    if (d) {
        while ((e = readdir(d))) {
            char path[4096];
            if (e->d_name[0] == '.' && (!e->d_name[1] || e->d_name[1] == '.')) continue;
            if (snprintf(path, sizeof path, "%s/%s", folder, e->d_name) < (int)sizeof path) unlink(path);
        }
        closedir(d);
    }
    rmdir(folder);
}

int main(int argc, char** argv) {
    int life[2], null;
    pid_t first;
    char hello[64];
    if (argc < 5) return 2;
    folder = argv[1], token = argv[2], ending = argv[3];
    signal(SIGINT, SIG_IGN);
    signal(SIGCHLD, SIG_IGN); /* (the processes that end while their cell's goes on: nobody's to wait for) */
    if (pipe(life) != 0) return 1;
    first = fork();
    if (!first) { /* what cleans up */
        char c;
        ssize_t k;
        setsid();
        null = open("/dev/null", O_RDWR);
        dup2(null, 0), dup2(null, 1), dup2(null, 2);
        close(life[1]);
        do k = read(life[0], &c, 1);
        while (k > 0 || (k < 0 && errno == EINTR));
        remove_folder();
        _exit(0);
    }
    first = fork();
    if (first) { /* what waits: until every process that holds the pipe has gone */
        char c;
        ssize_t k;
        close(life[1]);
        null = open("/dev/null", O_RDWR);
        dup2(null, 0), dup2(null, 1), dup2(null, 2);
        do k = read(life[0], &c, 1);
        while (k > 0 || (k < 0 && errno == EINTR));
        _exit(0);
    }
    close(life[0]);
    fcntl(life[1], F_SETFD, FD_CLOEXEC);
    signal(SIGCHLD, SIG_DFL);
    asks = fcntl(0, F_DUPFD_CLOEXEC, 100);
    null = open("/dev/null", O_RDONLY);
    dup2(null, 0);
    if (null > 2) close(null);
    dup2(1, 2);
    setvbuf(stdout, NULL, _IOLBF, 0);
    printf("%s\n%ld\n", argv[4], (long)getpid());
    snprintf(hello, sizeof hello, "1");
    done(hello, 0);
    for (;;) {
        char *nl, n[40], what[8];
        size_t bytes = 0;
        char source[4096], library[4096];
        int fd;
        while (!had_n || !(nl = (char*)memchr(had, '\n', had_n)))
            if (!more()) return 0;
        *nl = 0;
        if (sscanf(had, "%*s %7s %39s %zu", what, n, &bytes) != 3) return 1;
        used((size_t)(nl - had) + 1);
        while (had_n < bytes)
            if (!more()) return 0;
        snprintf(source, sizeof source, "%s/cell%s.%s", folder, n, ending);
        snprintf(library, sizeof library, "%s/cell%s.so", folder, n);
        fd = open(source, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        for (size_t at = 0; fd >= 0 && at < bytes;) {
            const ssize_t k = write(fd, had + at, bytes - at);
            if (k > 0) at += (size_t)k;
            else if (errno != EINTR) break;
        }
        if (fd < 0 || close(fd) != 0) {
            blit_cell_error(strerror(errno));
            used(bytes);
            done(n, 1);
            continue;
        }
        used(bytes);
        fd = compiled(source, library);
        unlink(source);
        if (!fd) done(n, 1);
        else run(n, library, !strcmp(what, "run"));
    }
}
