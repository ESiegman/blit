// Two HIP kernels for the ISA tab's tests (tests/drive/isa.py): built with
// ROCm's hipcc, or with any clang that has the AMDGPU target (-nogpuinc).
#ifndef __global__
#define __global__ __attribute__((global))
#endif
#ifndef __shared__
#define __shared__ __attribute__((shared))
#endif
__global__ void saxpy(int n, float a, const float* x, float* y) {
    int i = __builtin_amdgcn_workitem_id_x() + __builtin_amdgcn_workgroup_id_x() * 256;
    if (i < n)
        y[i] = a * x[i] + y[i];
}
__global__ void slow(float* y, int n) {
    __shared__ float tile[256];
    float s = 0;
    for (int k = 0; k < n; ++k) s += y[k] * 0.5f;
    tile[__builtin_amdgcn_workitem_id_x()] = s;
    __builtin_amdgcn_s_barrier();
    y[0] = tile[0];
}
