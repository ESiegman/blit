// Blit's stand-in for HIP's runtime header, for clangd where ROCm is not
// installed (clang is told -nogpuinc -nogpulib): enough of its names that a
// kernel and the calls that launch it read without errors. Not for building.
#pragma once
#include <stddef.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cstdio>
#define __host__ __attribute__((host))
#define __device__ __attribute__((device))
#define __global__ __attribute__((global))
#define __shared__ __attribute__((shared))
#define __constant__ __attribute__((constant))
#define __managed__ __attribute__((managed))
// (Its first argument is the most threads of a block; CUDA's others, the
// fewest blocks and the most, have no such attribute.)
#define __blit_first(a, ...) a
#define __launch_bounds__(...) __attribute__((amdgpu_flat_work_group_size(1, __blit_first(__VA_ARGS__, 0))))
#define __forceinline__ inline __attribute__((always_inline))
// (A keyword of clang's for CUDA and HIP since clang 15, as HIP's own
// headers know: defined over it, libc++'s __attribute__((__noinline__))
// breaks, as macOS's <string> has it.)
#if !defined(__has_feature) || !__has_feature(cuda_noinline_keyword)
#define __noinline__ __attribute__((noinline))
#endif
#define __restrict__ __restrict
#ifndef __HIP_PLATFORM_AMD__
#define __HIP_PLATFORM_AMD__ 1
#endif
typedef enum hipError_t { hipSuccess = 0, hipErrorInvalidValue = 1, hipErrorOutOfMemory = 2, hipErrorNotReady = 600 } hipError_t;
typedef struct ihipStream_t* hipStream_t;
typedef struct ihipEvent_t* hipEvent_t;
typedef enum hipMemcpyKind { hipMemcpyHostToHost, hipMemcpyHostToDevice, hipMemcpyDeviceToHost, hipMemcpyDeviceToDevice, hipMemcpyDefault } hipMemcpyKind;
struct dim3 {
    unsigned x, y, z;
    __host__ __device__ constexpr dim3(unsigned x_ = 1, unsigned y_ = 1, unsigned z_ = 1) : x(x_), y(y_), z(z_) {}
};
struct __blit_hip_xyz { unsigned x, y, z; };
extern const __device__ __blit_hip_xyz threadIdx, blockIdx, blockDim, gridDim;
extern __device__ const int warpSize;
struct hipDeviceProp_t { char name[256]; size_t totalGlobalMem, sharedMemPerBlock; int regsPerBlock, warpSize, maxThreadsPerBlock, maxThreadsDim[3], maxGridSize[3], clockRate, major, minor, multiProcessorCount; char gcnArchName[256]; };
extern "C" {
hipError_t __hipPushCallConfiguration(dim3 grid, dim3 block, size_t shared = 0, hipStream_t stream = 0);
hipError_t __hipPopCallConfiguration(dim3* grid, dim3* block, size_t* shared, hipStream_t* stream);
hipError_t hipConfigureCall(dim3 grid, dim3 block, size_t shared = 0, hipStream_t stream = 0);
hipError_t hipLaunchKernel(const void* f, dim3 grid, dim3 block, void** args, size_t shared, hipStream_t stream);
hipError_t hipMalloc(void** p, size_t size);
hipError_t hipMallocManaged(void** p, size_t size, unsigned flags = 1);
hipError_t hipHostMalloc(void** p, size_t size, unsigned flags = 0);
hipError_t hipFree(void* p);
hipError_t hipHostFree(void* p);
hipError_t hipMemcpy(void* dst, const void* src, size_t size, hipMemcpyKind kind);
hipError_t hipMemcpyAsync(void* dst, const void* src, size_t size, hipMemcpyKind kind, hipStream_t stream = 0);
hipError_t hipMemset(void* p, int value, size_t size);
hipError_t hipDeviceSynchronize(void);
hipError_t hipDeviceReset(void);
hipError_t hipGetDeviceCount(int* n);
hipError_t hipSetDevice(int d);
hipError_t hipGetDevice(int* d);
hipError_t hipGetDeviceProperties(hipDeviceProp_t* p, int d);
hipError_t hipGetLastError(void);
hipError_t hipPeekAtLastError(void);
const char* hipGetErrorString(hipError_t e);
const char* hipGetErrorName(hipError_t e);
hipError_t hipStreamCreate(hipStream_t* s);
hipError_t hipStreamDestroy(hipStream_t s);
hipError_t hipStreamSynchronize(hipStream_t s);
hipError_t hipEventCreate(hipEvent_t* e);
hipError_t hipEventDestroy(hipEvent_t e);
hipError_t hipEventRecord(hipEvent_t e, hipStream_t s = 0);
hipError_t hipEventSynchronize(hipEvent_t e);
hipError_t hipEventElapsedTime(float* ms, hipEvent_t start, hipEvent_t stop);
}
template <class T> hipError_t hipMalloc(T** p, size_t size) { return hipMalloc(reinterpret_cast<void**>(p), size); }
template <class T> hipError_t hipMallocManaged(T** p, size_t size, unsigned flags = 1) { return hipMallocManaged(reinterpret_cast<void**>(p), size, flags); }
template <class T> hipError_t hipHostMalloc(T** p, size_t size, unsigned flags = 0) { return hipHostMalloc(reinterpret_cast<void**>(p), size, flags); }
#define hipLaunchKernelGGL(kernel, grid, block, shared, stream, ...) kernel<<<(grid), (block), (shared), (stream)>>>(__VA_ARGS__)
extern "C" __device__ int printf(const char* format, ...);
extern "C" __device__ void* malloc(size_t size);
extern "C" __device__ void free(void* p);
__device__ void __syncthreads(void);
__device__ void __threadfence(void);
__device__ void __threadfence_block(void);
__device__ unsigned long long __ballot(int p);
__device__ int __shfl(int v, int lane, int width = 64);
__device__ float __shfl(float v, int lane, int width = 64);
__device__ int __shfl_down(int v, unsigned d, int width = 64);
__device__ float __shfl_down(float v, unsigned d, int width = 64);
__device__ int __shfl_xor(int v, int m, int width = 64);
__device__ float __shfl_xor(float v, int m, int width = 64);
__device__ int atomicAdd(int* p, int v);
__device__ unsigned atomicAdd(unsigned* p, unsigned v);
__device__ float atomicAdd(float* p, float v);
__device__ double atomicAdd(double* p, double v);
__device__ int atomicMax(int* p, int v);
__device__ int atomicMin(int* p, int v);
__device__ int atomicCAS(int* p, int compare, int v);
__device__ int atomicExch(int* p, int v);
__device__ float sqrtf(float);
__device__ float expf(float);
__device__ float fmaxf(float, float);
__device__ float fminf(float, float);
