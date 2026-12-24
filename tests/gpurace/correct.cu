// Programs that share memory between the CPU and a GPU with every wait in
// its place, each in another way: the race checker is to find nothing in
// them (tests/drive/gpurace.py). correct.cu is this file for CUDA:
// tests/gpurace/port.py writes it.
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

static void after(void* sum) { *static_cast<float*>(sum) += 1; }

int main() {
    float *x, *y, *host;
    cudaStream_t first, second;
    cudaEvent_t event;
    CHECK(cudaMallocManaged((void**)&x, n * sizeof(float)));
    CHECK(cudaMallocManaged((void**)&y, n * sizeof(float)));
    CHECK(cudaHostAlloc((void**)&host, n * sizeof(float), 0));
    CHECK(cudaStreamCreate(&first));
    CHECK(cudaStreamCreate(&second));
    CHECK(cudaEventCreate(&event));
    for (int i = 0; i < n; ++i) x[i] = 1, y[i] = 2;

    // The stream waited for; the default one, by the device.
    saxpy<<<4, 256, 0, first>>>(2.0f, x, y, n);
    CHECK(cudaStreamSynchronize(first));
    std::printf("%g\n", add_up(y));
    saxpy<<<4, 256>>>(2.0f, x, y, n);
    CHECK(cudaDeviceSynchronize());
    y[0] = 1;

    // What the kernel only reads, read by the CPU meanwhile (its parameter
    // is not const: the kernel's code says so).
    total<<<1, 64, 0, first>>>(x, y, n);
    std::printf("%g\n", add_up(x));

    // An event the CPU waits for, and one it asks after.
    CHECK(cudaEventRecord(event, first));
    CHECK(cudaEventSynchronize(event));
    std::printf("%g\n", y[0]);
    CHECK(cudaMemcpyAsync(host, y, n * sizeof(float), cudaMemcpyDefault, first));
    CHECK(cudaEventRecord(event, first));
    while (cudaEventQuery(event) != cudaSuccess) std::this_thread::yield();
    std::printf("%g\n", add_up(host));

    // One stream made to wait for another's event.
    saxpy<<<4, 256, 0, first>>>(3.0f, x, y, n);
    CHECK(cudaEventRecord(event, first));
    CHECK(cudaStreamWaitEvent(second, event, 0));
    twice<<<1, 1024, 0, second>>>(Pair{x, y}, n);
    while (cudaStreamQuery(second) != cudaSuccess) std::this_thread::yield();
    x[0] = 5;

    // The default stream, which waits for the others and they for it.
    saxpy<<<4, 256, 0, first>>>(3.0f, x, y, n);
    twice<<<1, 1024>>>(Pair{x, y}, n);
    saxpy<<<4, 256, 0, second>>>(3.0f, x, y, n);
    CHECK(cudaStreamSynchronize(second));
    std::printf("%g %g\n", add_up(x), add_up(y));

    // A copy that waits; ordinary memory, whole as the call returns.
    float plain[n];
    CHECK(cudaMemcpy(host, y, n * sizeof(float), cudaMemcpyDefault));
    CHECK(cudaMemcpyAsync(plain, y, n * sizeof(float), cudaMemcpyDefault, first));
    std::printf("%g %g\n", add_up(host), add_up(plain));

    // A function of the program's own, run by the stream between two kernels.
    total<<<1, 64, 0, first>>>(x, y, n);
    CHECK(cudaLaunchHostFunc(first, after, y));
    saxpy<<<4, 256, 0, first>>>(1.0f, x, y, n);
    CHECK(cudaStreamSynchronize(first));
    std::printf("%g\n", y[0]);

    // One thread waits, and tells another.
    std::atomic<bool> ready{false};
    std::thread reader([&] {
        while (!ready.load(std::memory_order_acquire)) std::this_thread::yield();
        std::printf("%g\n", add_up(y));
    });
    saxpy<<<4, 256, 0, first>>>(1.0f, x, y, n);
    CHECK(cudaStreamSynchronize(first));
    ready.store(true, std::memory_order_release);
    reader.join();

    // Memory given back, and made again in the same place.
    saxpy<<<4, 256, 0, first>>>(1.0f, x, y, n);
    CHECK(cudaFree(y));
    CHECK(cudaMallocManaged((void**)&y, n * sizeof(float)));
    std::memset(y, 0, n * sizeof(float));
    std::printf("%g\n", y[0]);

    CHECK(cudaStreamDestroy(first));
    CHECK(cudaStreamDestroy(second));
    CHECK(cudaFree(x));
    CHECK(cudaFree(y));
    CHECK(cudaFreeHost(host));
    return 0;
}
