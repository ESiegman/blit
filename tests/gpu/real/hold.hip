// One short dispatch that lasts: two groups that count for some seconds (it
// always ends), for what looks at a kernel while it runs: a dump of its waves.
// ./hold [MILLIONS of turns, 100 if not said]
#include <hip/hip_runtime.h>
#include <cstdio>
#include <cstdlib>

__device__ __noinline__ unsigned mix(unsigned v) { return v * 1664525u + 1013904223u; }

__global__ void hold(unsigned* out, unsigned long turns) {
    unsigned v = blockIdx.x * blockDim.x + threadIdx.x;
    for (unsigned long i = 0; i < turns; ++i) v = mix(v);
    out[blockIdx.x * blockDim.x + threadIdx.x] = v;
}

int main(int argc, char** argv) {
    const unsigned long turns = (argc > 1 ? std::strtoul(argv[1], nullptr, 10) : 100) * 1000000ul;
    unsigned* out = nullptr;
    if (hipMalloc(&out, 128 * sizeof *out) != hipSuccess) return std::printf("no GPU\n"), 1;
    hold<<<2, 64>>>(out, turns);
    unsigned got[128] = {};
    if (hipMemcpy(got, out, sizeof got, hipMemcpyDeviceToHost) != hipSuccess) return std::printf("the copy failed\n"), 1;
    unsigned v = 5;
    if (turns <= 1000000000ul)
        for (unsigned long i = 0; i < turns; ++i) v = v * 1664525u + 1013904223u;
    std::printf("thread 5: %s\n", got[5] == v ? "right" : "wrong");
    (void)hipFree(out);
    return got[5] != v;
}
