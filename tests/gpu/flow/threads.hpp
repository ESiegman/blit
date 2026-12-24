#pragma once
// What checks.hip needs besides its kernels: the same names for either
// vendor's compiler, with no headers but the ones the compiler brings.
#ifdef __HIP__
#define __global__ __attribute__((global))
#define __device__ __attribute__((device))
#define __shared__ __attribute__((shared))
#define __noinline__ __attribute__((noinline))
#define __forceinline__ inline __attribute__((always_inline))
struct Threads { __declspec(property(get = get_x)) unsigned x; __device__ static unsigned get_x() { return __builtin_amdgcn_workitem_id_x(); } };
struct Blocks { __declspec(property(get = get_x)) unsigned x; __device__ static unsigned get_x() { return __builtin_amdgcn_workgroup_id_x(); } };
extern const __device__ __attribute__((weak)) Threads threadIdx;
extern const __device__ __attribute__((weak)) Blocks blockIdx;
static __device__ __forceinline__ void __syncthreads() {
    __atomic_thread_fence(__ATOMIC_RELEASE);
    __builtin_amdgcn_s_barrier();
}
static __device__ __forceinline__ bool any_lane(bool x) { return __builtin_amdgcn_ballot_w64(x) != 0; }
static __device__ __forceinline__ int next_of(int* p) { return __atomic_fetch_add(p, 1, __ATOMIC_RELAXED); }
#define FEW_REGISTERS __attribute__((amdgpu_num_vgpr(16)))
#else
static __device__ __forceinline__ bool any_lane(bool x) { return __any_sync(0xffffffffu, x); }
static __device__ __forceinline__ int next_of(int* p) { return atomicAdd(p, 1); }
#define FEW_REGISTERS  // (nvcc's --maxrregcount)
#endif
static __device__ __forceinline__ float heavy(float x) {
    for (int k = 0; k < 9; ++k) x = x * x * 0.25f + x;
    return x;
}
