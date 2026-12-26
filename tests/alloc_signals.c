// The allocation sampler (src/alloc/blit_alloc.c, built into this program
// as in tests/alloc_stress.c) where a signal or a fork meets its lock: a
// program that allocates without a pause ended with SIGTERM at any moment
// must end by it, its profile whole; and a child forked while another
// thread allocates must be able to allocate too. And a function whose name
// is longer than any buffer must be in the profile with all of it.
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

void* blit_alloc_malloc(size_t n);
void blit_alloc_free(void* p);

enum { kSignals = 60, kForks = 200, kBig = 1 << 20 };  // (kBig: past the sampler's rate, so that each one is sampled)

#define X10(s) s s s s s s s s s s
#define LONG_NAME "blit_long_" X10(X10("0123456789abcdef"))
#if defined(__APPLE__)
#define SYMBOL "_" LONG_NAME
#else
#define SYMBOL LONG_NAME
#endif
void* long_name(size_t n) __asm__(SYMBOL);
__attribute__((noinline, visibility("default"))) void* long_name(size_t n) {
    char* const p = blit_alloc_malloc(n);
    if (p) p[0] = 1;  // (no tail call: its frame is on the stack)
    return p;
}

// (Called through this: the compiler makes no copy of it, under another name, for its one size.)
static void* (*volatile g_long_name)(size_t) = long_name;

static atomic_int g_stop;

static void* allocate(void* arg) {
    (void)arg;
    while (!atomic_load(&g_stop)) blit_alloc_free(g_long_name(kBig));
    return NULL;
}

static void nap(long us) {
    const struct timespec t = {us / 1000000, us % 1000000 * 1000};
    nanosleep(&t, NULL);
}

// A child's end, waited for 20 seconds at most (0: it did not end, and was killed).
static int ended(pid_t pid, int* status) {
    for (int i = 0; i < 20000; ++i) {
        if (waitpid(pid, status, WNOHANG) == pid) return 1;
        nap(1000);
    }
    kill(pid, SIGKILL);
    waitpid(pid, status, 0);
    return 0;
}

// What a run wrote: every line of a kind the reader knows and the last one ended, and the long name with its end.
static int whole(const char* path) {
    FILE* const f = fopen(path, "r");
    if (!f) return fprintf(stderr, "no profile\n"), 0;
    static char line[1 << 14];
    int ok = 1, lines = 0, named = 0, ended_line = 1;
    while (fgets(line, sizeof line, f)) {
        ended_line = line[strlen(line) - 1] == '\n';
        if (!lines++) ok &= !strcmp(line, "blit-alloc 1\n");
        else ok &= !strncmp(line, "s ", 2) || !strncmp(line, "a ", 2) || !strncmp(line, "rate ", 5) || !strncmp(line, "total ", 6);
        const char* const tab = strchr(line, '\t');
        if (tab && !strcmp(tab + 1, LONG_NAME "\n")) named = 1;
    }
    fclose(f);
    if (!ok || !ended_line || lines < 3) return fprintf(stderr, "a profile of %d lines, broken\n", lines), 0;
    if (!named) return fprintf(stderr, "a profile without the long name\n"), 0;
    return 1;
}

int main(int argc, char** argv) {
    if (argc > 1 && !strcmp(argv[1], "loop")) {
        for (int i = 0; i < 8; ++i) blit_alloc_free(g_long_name(kBig));
        if (write(1, "", 1) != 1) return 1;
        return allocate(NULL) != NULL;
    }
    if (argc > 1 && !strcmp(argv[1], "fork")) {
        // (Not beside AddressSanitizer, whose own locks a child of fork can be left waiting for: it lets go
        // of its allocator's there, but not of its quarantine's or of the one its backtrace() allocates with.)
#if !defined(__SANITIZE_ADDRESS__)
        pthread_t t;
        if (pthread_create(&t, NULL, allocate, NULL)) return 1;
#endif
        for (int i = 0; i < kForks; ++i) {
            const pid_t pid = fork();
            if (pid < 0) return perror("fork"), 1;
            if (!pid) {
                blit_alloc_free(g_long_name(kBig));
                _exit(0);
            }
            int status = 0;
            if (!ended(pid, &status)) fprintf(stderr, "fork %d: the child hung\n", i), _exit(1);
            if (status) return fprintf(stderr, "fork %d: the child ended with %x\n", i, (unsigned)status), 1;
        }
#if !defined(__SANITIZE_ADDRESS__)
        atomic_store(&g_stop, 1);
        pthread_join(t, NULL);
#endif
        return 0;
    }

    char out[512];
    snprintf(out, sizeof out, "%s/blit-alloc-signals-%d.txt", getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp", (int)getpid());
    setenv("BLIT_ALLOC_OUT", out, 1);
    int failed = 0;
    for (int i = 0; i < kSignals && !failed; ++i) {
        int ready[2];
        if (pipe(ready)) return perror("pipe"), 1;
        const pid_t pid = fork();
        if (pid < 0) return perror("fork"), 1;
        if (!pid) {
            signal(SIGTERM, SIG_DFL);
            dup2(ready[1], 1);
            close(ready[0]), close(ready[1]);
            execl(argv[0], argv[0], "loop", (char*)NULL);
            _exit(127);
        }
        close(ready[1]);
        char c;
        if (read(ready[0], &c, 1) != 1) fprintf(stderr, "run %d did not start\n", i), failed = 1;
        close(ready[0]);
        nap(200 + i * 37 % 1000);
        kill(pid, SIGTERM);
        int status = 0;
        if (!ended(pid, &status)) fprintf(stderr, "run %d: hung on SIGTERM\n", i), failed = 1;
        else if (!WIFSIGNALED(status) || WTERMSIG(status) != SIGTERM) fprintf(stderr, "run %d: ended with %x, not by SIGTERM\n", i, (unsigned)status), failed = 1;
        else if (!whole(out)) fprintf(stderr, "run %d\n", i), failed = 1;
    }
    const pid_t pid = fork();
    if (!pid) {
        execl(argv[0], argv[0], "fork", (char*)NULL);
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) != pid || status) failed = 1;
    unlink(out);
    if (!failed) printf("%d signals, %d forks\n", kSignals, kForks);
    return failed;
}
