// Waits missing between the CPU's own threads, one of each kind, and one on
// ordinary memory, for the race checker's tests (tests/drive/gpurace.py).
// threads.cu is this file for CUDA: tests/gpurace/port.py writes it.
#include <hip/hip_runtime.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>

#include "check.h"

struct Pair {
    float* out;
    const float* in;
};

__global__ void saxpy(float a, const float* x, float* y, int n) {
    int i = threadIdx.x + blockIdx.x * blockDim.x;
    if (i < n) {
        float before = y[i];
        y[i] = a * x[i] + before;
    }
}
__global__ void twice(Pair p, int n) {
    int i = threadIdx.x;
    if (i < n) p.out[i] = 2 * p.in[i];
}
__global__ void total(float* values, float* sum, int n) {
    if (threadIdx.x) return;
    float all = 0;
    for (int i = 0; i < n; ++i) all += values[i];
    *sum = all;
}

static const int n = 1024;

static float add_up(const float* v) {
    float all = 0;
    for (int i = 0; i < n; ++i) all += v[i];
    return all;
}
// One thread waits for the kernel, and tells the other in a way that orders
// nothing.
static void not_told(float* x, float* y) {
    hipStream_t stream;
    CHECK(hipStreamCreate(&stream));
    std::atomic<bool> done{false};
    saxpy<<<4, 256, 0, stream>>>(2.0f, x, y, n);
    std::thread reader([&] {
        while (!done.load(std::memory_order_relaxed)) std::this_thread::yield();
        std::printf("%g\n", add_up(y));
    });
    CHECK(hipStreamSynchronize(stream));
    done.store(true, std::memory_order_relaxed);
    reader.join();
    CHECK(hipStreamDestroy(stream));
}

// The input still being written by one thread as another launches.
static void not_joined(float* x) {
    float* sum;
    CHECK(hipMallocManaged((void**)&sum, sizeof(float)));
    std::atomic<bool> done{false};
    std::thread writer([&] {
        x[n - 1] = 3;
        done.store(true, std::memory_order_relaxed);
    });
    while (!done.load(std::memory_order_relaxed)) std::this_thread::yield();
    total<<<1, 64>>>(x, sum, n);
    writer.join();
    CHECK(hipDeviceSynchronize());
    CHECK(hipFree(sum));
}

// Memory of the program's own, given to a kernel as it is.
static void on_the_heap() {
    float *own = new float[n](), *sum;
    CHECK(hipMallocManaged((void**)&sum, sizeof(float)));
    total<<<1, 64>>>(own, sum, n);
    own[7] = 1;
    CHECK(hipDeviceSynchronize());
    CHECK(hipFree(sum));
    delete[] own;
}

int main() {
    float *x, *y;
    CHECK(hipMallocManaged((void**)&x, n * sizeof(float)));
    CHECK(hipMallocManaged((void**)&y, n * sizeof(float)));
    for (int i = 0; i < n; ++i) x[i] = 1, y[i] = 2;
    not_told(x, y);
    not_joined(x);
    on_the_heap();
    CHECK(hipFree(x));
    CHECK(hipFree(y));
    return 0;
}
