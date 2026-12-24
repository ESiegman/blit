// Programs that share memory between the CPU and a GPU with a wait missing,
// one of each kind, for the race checker's tests (tests/drive/gpurace.py).
// race.hip as tests/gpurace/port.py writes it for CUDA.
#include <cuda_runtime.h>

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

// A kernel on a stream, its result read at once.
static void kernel_then_read(float* x, float* y) {
    cudaStream_t stream;
    CHECK(cudaStreamCreate(&stream));
    saxpy<<<4, 256, 0, stream>>>(2.0f, x, y, n);
    std::printf("%g\n", add_up(y));
    CHECK(cudaStreamDestroy(stream));
    CHECK(cudaDeviceSynchronize());
}

// A copy into pinned memory, read before it is there.
static void copy_then_read(float* y) {
    cudaStream_t stream;
    cudaEvent_t copied;
    float* host;
    CHECK(cudaStreamCreate(&stream));
    CHECK(cudaEventCreate(&copied));
    CHECK(cudaHostAlloc((void**)&host, n * sizeof(float), 0));
    CHECK(cudaMemcpyAsync(host, y, n * sizeof(float), cudaMemcpyDefault, stream));
    CHECK(cudaEventRecord(copied, stream));
    std::printf("%g\n", host[n - 1]);
    CHECK(cudaStreamSynchronize(stream));
    CHECK(cudaFreeHost(host));
}

// Two streams, the second using what the first makes.
static void stream_then_stream(float* x, float* y) {
    cudaStream_t first, second;
    CHECK(cudaStreamCreate(&first));
    CHECK(cudaStreamCreate(&second));
    saxpy<<<4, 256, 0, first>>>(3.0f, x, y, n);
    twice<<<1, 1024, 0, second>>>(Pair{x, y}, n);
    CHECK(cudaStreamSynchronize(first));
    CHECK(cudaStreamSynchronize(second));
}

// The input changed for the next step while the kernel still reads it.
static void write_too_soon() {
    float *in, *sum;
    CHECK(cudaMallocManaged((void**)&in, n * sizeof(float)));
    CHECK(cudaMallocManaged((void**)&sum, sizeof(float)));
    std::memset(in, 0, n * sizeof(float));
    total<<<1, 64>>>(in, sum, n);
    in[0] = 1;
    CHECK(cudaDeviceSynchronize());
    std::printf("%g\n", *sum);
}

int main() {
    float *x, *y;
    CHECK(cudaMallocManaged((void**)&x, n * sizeof(float)));
    CHECK(cudaMallocManaged((void**)&y, n * sizeof(float)));
    for (int i = 0; i < n; ++i) x[i] = 1, y[i] = 2;
    kernel_then_read(x, y);
    copy_then_read(y);
    stream_then_stream(x, y);
    write_too_soon();
    CHECK(cudaFree(x));
    CHECK(cudaFree(y));
    return 0;
}
