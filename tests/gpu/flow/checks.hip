// Kernels with a barrier some threads never reach, lanes that part, and too
// many values for their registers, for tests/gpuflow_test.cpp and
// tests/drive/kernelcheck.py. After "finds:" is what is to be found of a barrier
// at that line, in AMD's code and in NVIDIA's; no other barrier has anything.
#include "threads.hpp"

// Half of a block's threads wait for the other half, which never comes.
__global__ void halves(float* out) {
    __shared__ float tile[64];
    const int i = threadIdx.x;
    tile[i] = out[i];
    if (i < 16)
        __syncthreads();  // finds: deadlock
    out[i] = tile[(i + 16) & 63];
}

// Each thread waits as often as its own count says, then goes on.
__global__ void rounds(const int* count, float* out) {
    __shared__ float tile[64];
    const int i = threadIdx.x;
    for (int k = 0; k < count[i]; ++k) {
        tile[i] = out[i] + k;
        __syncthreads();  // finds: deadlock
        out[i] += tile[(i + 1) & 63];
    }
    out[i + 64] = heavy(out[i]);
}

// The threads that have nothing to do are gone before the barrier.
__global__ void early(const float* in, float* out) {
    __shared__ float tile[64];
    const int i = threadIdx.x;
    if (in[i] < 0)
        return;
    tile[i] = in[i];
    __syncthreads();  // finds: ended
    out[i] = tile[(i + 1) & 63];
}

// Two halves that each wait at a barrier of their own.
__global__ void apart(float* p) {
    const int i = threadIdx.x;
    if (i & 1) {
        p[i] *= 2;
        __syncthreads();  // finds: another
        p[i + 64] = 1;
    } else {
        p[i] += 7;
        __syncthreads();  // finds: another
        p[i + 99] = p[i];
    }
    p[i + 500] = 1;
}

// One case of a switch waits.
__global__ void cases(int* p) {
    const int i = threadIdx.x;
    switch (p[i] & 7) {
        case 0: p[i] = 1; break;
        case 1: p[i + 9] *= 5; break;
        case 2: p[i + 2] /= p[i]; break;
        case 3: __syncthreads(); break;  // finds: deadlock
        case 4: p[i] %= 77; break;
        case 5: p[i + 3] = p[i] * p[i]; break;
        case 6: p[i] = 3;
    }
    p[i + 99] = 4;
}

// A warp decides together, but another warp may decide otherwise.
__global__ void by_warp(const float* in, float* out) {
    const int i = threadIdx.x;
    if (any_lane(in[i] > 1)) {
        out[i] = heavy(in[i]);
        __syncthreads();  // finds: deadlock
        out[i + 1] = heavy(in[i + 1]);
    }
    out[i + 64] = 1;
}

// The one who comes first waits alone.
__global__ void first_come(int* ticket, float* out) {
    const int mine = next_of(ticket);
    if (mine == 0)
        __syncthreads();  // finds: deadlock
    out[mine] = 1;
}

// A barrier in a function: called by all, then only by some.
__device__ __noinline__ void wait_if(int wanted) {
    if (wanted)
        __syncthreads();
}
__global__ void calls(float* p, int n) {
    wait_if(n);
    const int i = threadIdx.x;
    p[i] = heavy(p[i]);
    if (p[i] > 3)
        wait_if(1);  // finds: deadlock
    p[i] *= 3;
}

// How far each thread got in a loop with no barrier decides about one after it.
__global__ void later(const float* in, float* out) {
    const int i = threadIdx.x;
    int k = 0;
    while (in[k] < in[i])
        ++k;
    if (k > 9)
        __syncthreads();  // finds: deadlock
    out[i] = k;
}

// All of a block's threads go the same way: nothing to find.
__global__ void together(float* out, const int* flag, int n) {
    __shared__ float tile[64];
    const int i = threadIdx.x;
    tile[i] = out[i];
    int turns = 1;
    if (out[i] > 0)
        out[i + 64] = heavy(out[i]);
    if (n > 4 && blockIdx.x > 0)
        __syncthreads();
    while (flag[turns] > n) {
        out[i] += tile[(i + turns) & 63];
        __syncthreads();
        tile[i] = out[i];
        if (tile[0] > 5)
            __syncthreads();
        ++turns;
    }
}

// Lanes that part with no barrier near them.
__global__ void parted(const int* kind, float* out) {
    const int i = threadIdx.x;
    if (kind[i] == 3)
        out[i] = heavy(out[i]);
    else
        out[i] = out[i + 64] * out[i + 128];
}

// More values kept than there are registers for.
__global__ FEW_REGISTERS void crowded(const float* in, float* out) {
    const int i = threadIdx.x;
    float kept[32];
#pragma unroll
    for (int k = 0; k < 32; ++k)
        kept[k] = in[i + k];
    out[i] = heavy(in[i + 99]);
#pragma unroll
    for (int k = 0; k < 32; ++k)
        out[i + k] += kept[k] * kept[31 - k];
}
