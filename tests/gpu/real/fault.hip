// One group of one wave that writes through a null pointer, once: a GPU
// fault, for the dump rocr-debug-agent writes of it.
#include <hip/hip_runtime.h>
#include <cstdio>

__global__ void fault(int* out) {
    if (threadIdx.x == 0) *out = 1;  // (faults)
}

int main() {
    fault<<<1, 32>>>(nullptr);
    std::printf("after: %s\n", hipGetErrorName(hipDeviceSynchronize()));
}
