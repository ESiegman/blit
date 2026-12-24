// Kernels that use memory in the ways the recorder has to follow
// (blit_gpurace_code.hpp): what the compilers make of them for the GPU is
// recorded beside this file (kernels.hip.ll, kernels.cu.ll, kernels.cu.ptx)
// and read by tests/gpurace_test.cpp. kernels.cu is this file for CUDA.
#include <hip/hip_runtime.h>

struct View {
    float* data;
    const float* other;
    int n;
};
__managed__ int counter;

__device__ float half_of(const float* from, int i) {
    return from[i] / 2;
}

__global__ void only_reads(float* x, float* out, int n) {
    int i = threadIdx.x;
    if (i < n)
        out[i] = half_of(x, i);
}
__global__ void through_a_struct(View v, float k) {
    int i = threadIdx.x;
    if (i < v.n) v.data[i] = v.other[i] * k;
    if (i == 0) counter = 1;
}
__global__ void counts(int* bins, const int* values) {
    atomicAdd(&bins[values[threadIdx.x]], 1);
}
__global__ void unused(float* never, float* always) {
    always[threadIdx.x] = 0;
}
