#include <hip/hip_runtime.h>

// A moving mean over 2 * half + 1 samples.
__global__ void smooth(const float* in, float* out, int n, int half) {
    const int i = blockIdx.x * blockDim.x + threadIdx.x;
    if (i >= n) return;
    float sum = 0;
    int count = 0;
    for (int k = max(0, i - half); k <= min(n - 1, i + half); ++k) {
        sum += in[k];
        ++count;
    }
    out[i] = sum / count;
}
