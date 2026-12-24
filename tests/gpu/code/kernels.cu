// CUDA kernels compiled for blit's tests (tests/gpucode_test.cpp, tests/drive/gpucode_tab.py).
#include "scale.hpp"

__global__ void saxpy(int n, float a, const float* x, float* y) {
    const int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i < n) y[i] += scaled(a, x[i]);
}

__global__ void rotate_tile(float* out) {
    __shared__ float tile[256];
    tile[threadIdx.x] = out[threadIdx.x];
    __syncthreads();
    out[threadIdx.x] = tile[(threadIdx.x + 1) & 255];
}

__device__ __noinline__ float pick(float x, int n) {
    float a[8];
    for (int i = 0; i < 8; ++i) a[i] = x * i;
    return a[n & 7];
}

__global__ void spread(float* p, int n) {
    p[threadIdx.x] = pick(p[threadIdx.x], n);
}
