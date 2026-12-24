/* A program of four kernels for tests/drive/stepcheck.py, over fakegpu.c. What
 * is wrong with it is its argument: "kernel" (one's result depends on the
 * run, as a race's does), "overlap" (two kernels of two streams change one
 * buffer), "host" (it copies other data), "order" (it launches others),
 * "own" (blit_step, and no GPU), or "none". */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define JOIN_(a, b) a##b
#define JOIN(a, b) JOIN_(a, b)
#define F(name) JOIN(P, name)
enum { kCount = 1024 };

typedef struct {
    unsigned x, y, z;
} Dim3;
int F(Malloc)(void** p, size_t bytes);
int F(Free)(void* p);
int F(Memcpy)(void* to, const void* from, size_t bytes, int kind);
int F(DeviceSynchronize)(void);
int F(LaunchKernel)(const void* f, Dim3 grid, Dim3 block, void** args, size_t shared, void* stream);
void JOIN(JOIN(__, P), RegisterFunction)(void** modules, const void* host, char* device, const char* name, int limit, void* tid, void* bid, void* block, void* grid, int* w);
void blit_step(const char* name, const void* data, size_t bytes) __attribute__((weak));

static int g_run, g_kernel_races;
static void fill(void** args) {
    float* a = args[0];
    for (int i = 0; i < kCount; ++i) a[i] = (float)i;
}
static void smooth(void** args) {
    float* a = args[0];
    for (int i = 0; i < kCount; ++i) a[i] = a[i] * 0.5f + (g_kernel_races && i == 700 ? (float)(g_run % 3) : 0.0f);
}
static void add(void** args) {
    float* a = args[0];
    for (int i = 0; i < kCount; ++i) a[i] += 1;
}
static void scale(void** args) {
    float* a = args[0];
    for (int i = 0; i < kCount; ++i) a[i] *= 3;
}

static void launch(void (*k)(void**), float* a, void* stream) {
    void* args[4] = {a, 0, 0, 0};
    const Dim3 one = {1, 1, 1};
    F(LaunchKernel)(*(const void**)&k, one, one, args, 0, stream);
}
static void name(void (*k)(void**), const char* mangled) { JOIN(JOIN(__, P), RegisterFunction)(0, *(const void**)&k, 0, mangled, 0, 0, 0, 0, 0, 0); }

int main(int argc, char** argv) {
    const char* wrong = argc > 1 ? argv[1] : "none";
    /* Which run it is: counted in a file, so that every run differs from the one before. */
    FILE* f = fopen("count", "r");
    if (f && fscanf(f, "%d", &g_run) != 1) g_run = 0;
    if (f) fclose(f);
    f = fopen("count", "w"), fprintf(f, "%d\n", ++g_run), fclose(f);
    char number[16];
    snprintf(number, sizeof number, "%d", g_run);
    setenv("STEPS_RUN", number, 1);
    g_kernel_races = !strcmp(wrong, "kernel");
    if (!strcmp(wrong, "own")) {
        double sums[4] = {1, 2.5, 3, 4};
        if (blit_step) blit_step("before", sums, sizeof sums);
        sums[2] += 1e-12 * g_run;
        if (blit_step) blit_step("the sums", sums, sizeof sums);
        return 0;
    }
    name(fill, "_Z4fillPf"), name(smooth, "_Z6smoothPf"), name(add, "_Z3addPf"), name(scale, "_Z5scalePf");
    float *a, *b, out[kCount] = {0};
    F(Malloc)((void**)&a, sizeof out);
    F(Malloc)((void**)&b, sizeof out); /* (never written: what is in it is no result) */
    launch(fill, a, 0);
    launch(smooth, a, 0);
    F(DeviceSynchronize)();
    if (!strcmp(wrong, "host")) out[3] = (float)g_run, F(Memcpy)(b, out, sizeof out, 1);
    if (!strcmp(wrong, "order") && g_run % 2) launch(add, a, 0);
    launch(scale, a, 0);
    launch(add, a, !strcmp(wrong, "overlap") ? a : 0);
    F(Memcpy)(out, a, sizeof out, 2);
    printf("%g\n", out[5]);
    return F(Free)(a), F(Free)(b);
}
