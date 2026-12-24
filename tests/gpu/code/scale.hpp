#pragma once
__device__ __forceinline__ float scaled(float a, float x) {
    return a * x + 1.0f;
}
