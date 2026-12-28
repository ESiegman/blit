// Small kernels for blit's GPU features on a real AMD GPU (tests/drive/realgpu.py).
#include <hip/hip_runtime.h>

#include <cstdio>
#include <cstdlib>
#include <vector>

#define CHECK(call)                                                                  \
    do {                                                                             \
        const hipError_t e = (call);                                                 \
        if (e != hipSuccess) {                                                       \
            std::fprintf(stderr, "%s: %s\n", #call, hipGetErrorString(e));           \
            std::exit(1);                                                            \
        }                                                                            \
    } while (0)

__global__ void saxpy(float a, const float* x, float* y, int n) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i < n) y[i] = a * x[i] + y[i];
}

__global__ void tiles(const float* x, float* y, int n) {
    __shared__ float tile[16][16];
    int col = threadIdx.x % 16, row = threadIdx.x / 16;
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    tile[col][row] = i < n ? x[i] : 0.0f;
    __syncthreads();
    float sum = 0.0f;
    for (int k = 0; k < 16; ++k) sum += tile[row][k];
    if (i < n) y[i] = sum;
}

__global__ void uneven(const float* x, float* y, int n) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) return;
    float v = x[i];
    int steps = i % 32;
    while (steps-- > 0) v = v * 0.5f + 1.0f;
    y[i] = v;
}

int main(int argc, char** argv) {
    const int n = argc > 1 ? std::atoi(argv[1]) : 1 << 16;
    const int reps = argc > 2 ? std::atoi(argv[2]) : 4;
    const int block = argc > 3 ? std::atoi(argv[3]) : 256;
    hipDeviceProp_t p;
    CHECK(hipGetDeviceProperties(&p, 0));
    std::vector<float> x(n, 2.0f), y(n, 1.0f), z(n);
    float *dx, *dy, *dz;
    CHECK(hipMalloc(&dx, n * sizeof(float)));
    CHECK(hipMalloc(&dy, n * sizeof(float)));
    CHECK(hipMalloc(&dz, n * sizeof(float)));
    CHECK(hipMemcpy(dx, x.data(), n * sizeof(float), hipMemcpyHostToDevice));
    CHECK(hipMemcpy(dy, y.data(), n * sizeof(float), hipMemcpyHostToDevice));
    const int blocks = (n + block - 1) / block;
    for (int r = 0; r < reps; ++r) {
        saxpy<<<blocks, block>>>(3.0f, dx, dy, n);
        tiles<<<(n + 255) / 256, 256>>>(dx, dz, n);
        uneven<<<blocks, block>>>(dx, dz, n);
    }
    CHECK(hipDeviceSynchronize());
    CHECK(hipMemcpy(y.data(), dy, n * sizeof(float), hipMemcpyDeviceToHost));
    CHECK(hipMemcpy(z.data(), dz, n * sizeof(float), hipMemcpyDeviceToHost));
    int wrong = 0;
    for (int i = 0; i < n; ++i) wrong += y[i] != 1.0f + 6.0f * reps;
    std::printf("%s (%s): %d wrong of %d\n", p.name, p.gcnArchName, wrong, n);
    CHECK(hipFree(dx));
    CHECK(hipFree(dy));
    CHECK(hipFree(dz));
    return wrong != 0;
}
