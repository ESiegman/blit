#include <cstdio>
#include <cuda_runtime.h>

__global__ void vadd(float* a, const float* b, int n) {
    __shared__ int seen[64];
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    seen[threadIdx.x] = i;
    if (i < n) {
        float s = a[i] + b[i];
        a[i] = s;
    }
}

int main() {
    const int n = 168;
    float *a, *b;
    cudaMalloc(&a, n * sizeof(float));
    cudaMalloc(&b, n * sizeof(float));
    vadd<<<3, 64>>>(a, b, n);
    cudaError_t e = cudaDeviceSynchronize();
    std::printf("%s\n", cudaGetErrorString(e));
    return e != cudaSuccess;
}
