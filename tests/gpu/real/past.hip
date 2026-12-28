// A kernel whose last lane writes one int past its buffer, for
// AddressSanitizer on the GPU (make past: a target with xnack+).
#include <hip/hip_runtime.h>
#include <cstdio>

__global__ void past(int* out, int n) {
    int i = blockIdx.x * blockDim.x + threadIdx.x;
    out[i == n - 1 ? n : i] = i;  // (one past the end)
}

int main() {
    int* p = nullptr;
    if (hipMalloc(&p, 100 * sizeof *p) != hipSuccess) return 1;
    past<<<1, 100>>>(p, 100);
    std::printf("after: %s\n", hipGetErrorName(hipDeviceSynchronize()));
}
