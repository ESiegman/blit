// Takes the GPU's memory in blocks of 512 MB until a call fails, says how
// much that was, and gives it all back.
#include <hip/hip_runtime.h>
#include <cstdio>
#include <vector>

__global__ void touch(char* p, size_t n) {
    for (size_t i = threadIdx.x * 4096ul + blockIdx.x * 4096ul * blockDim.x; i < n; i += 4096ul * blockDim.x * gridDim.x) p[i] = 1;
}

int main() {
    const size_t block = 512ul << 20;
    std::vector<char*> held;
    hipError_t e = hipSuccess;
    while (held.size() < 4096) {
        char* p = nullptr;
        e = hipMalloc(&p, block);  // (fails, once it is full)
        if (e != hipSuccess) break;
        held.push_back(p);
        touch<<<64, 256>>>(p, block);
    }
    const hipError_t waited = hipDeviceSynchronize();
    std::printf("full at %zu MB: %s, the kernels: %s\n", held.size() * 512, hipGetErrorName(e), hipGetErrorName(waited));
    for (char* p : held) (void)hipFree(p);
}
