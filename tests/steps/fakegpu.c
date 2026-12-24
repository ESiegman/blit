/* A GPU's runtime for the tests, with no GPU: HIP's or CUDA's calls (-DP=hip,
 * -DP=cuda) that tests/steps/program.c makes, over this machine's memory.
 * Memory comes filled with what differs from run to run, as a GPU's does. A
 * launch waits in its stream until something waits for it, and then which
 * stream is first depends on the run ($STEPS_RUN, counted by the program). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define JOIN_(a, b) a##b
#define JOIN(a, b) JOIN_(a, b)
#define F(name) JOIN(P, name)

typedef struct {
    unsigned x, y, z;
} Dim3;
typedef void (*Kernel)(void** args);
typedef struct {
    Kernel k;
    void* args[4];
    int stream;
} Launch;
static Launch waiting[64];
static int count;

static int run_number(void) {
    const char* s = getenv("STEPS_RUN");
    return s ? atoi(s) : 0;
}

int F(Malloc)(void** p, size_t bytes) {
    *p = malloc(bytes);
    memset(*p, getpid() & 255, bytes);
    return 0;
}
int F(Free)(void* p) { return free(p), 0; }
int F(Memset)(void* p, int v, size_t bytes) { return memset(p, v, bytes), 0; }

static void run(int stream) {
    for (int i = 0; i < count; ++i)
        if (waiting[i].k && (stream < 0 || waiting[i].stream == stream)) waiting[i].k(waiting[i].args), waiting[i].k = NULL;
}
int F(DeviceSynchronize)(void) {
    const int first = run_number() % 2;
    run(first), run(!first), run(-1);
    count = 0;
    return 0;
}
int F(StreamSynchronize)(void* stream) { return (void)stream, F(DeviceSynchronize)(); }
int F(Memcpy)(void* to, const void* from, size_t bytes, int kind) {
    (void)kind;
    F(DeviceSynchronize)();
    return memcpy(to, from, bytes), 0;
}

/* (The host's stub of a kernel is the kernel here.) */
void JOIN(JOIN(__, P), RegisterFunction)(void** modules, const void* host, char* device, const char* name, int limit, void* tid, void* bid, void* block, void* grid, int* w) {
    (void)modules, (void)host, (void)device, (void)name, (void)limit, (void)tid, (void)bid, (void)block, (void)grid, (void)w;
}
int F(LaunchKernel)(const void* f, Dim3 grid, Dim3 block, void** args, size_t shared, void* stream) {
    (void)grid, (void)block, (void)shared;
    if (count == 64) F(DeviceSynchronize)();
    Launch* l = &waiting[count++];
    *(const void**)&l->k = f, l->stream = stream != NULL;
    memcpy(l->args, args, sizeof l->args);
    return 0;
}
