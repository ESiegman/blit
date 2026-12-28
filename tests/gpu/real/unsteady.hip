// A program whose result depends on the run: threads of a block add to one
// element with no atomic, after a kernel that is always the same.
#include <hip/hip_runtime.h>

#include <cstdio>
#include <vector>

__global__ void fill(float* a, int n) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i < n) a[i] = static_cast<float>(i % 7);
}
__global__ void gather(const float* a, float* sums, int n) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i < n) sums[i % 16] = sums[i % 16] + a[i];
}

int main() {
    const int n = 1 << 16;
    float *a, *sums;
    if (hipMalloc(&a, n * sizeof(float)) != hipSuccess || hipMalloc(&sums, 16 * sizeof(float)) != hipSuccess) return 1;
    hipMemset(sums, 0, 16 * sizeof(float));
    fill<<<n / 256, 256>>>(a, n);
    gather<<<n / 256, 256>>>(a, sums, n);
    std::vector<float> out(16);
    hipMemcpy(out.data(), sums, 16 * sizeof(float), hipMemcpyDeviceToHost);
    std::printf("%g\n", out[0]);
    hipFree(a);
    hipFree(sums);
    return 0;
}
