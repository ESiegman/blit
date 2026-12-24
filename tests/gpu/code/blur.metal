constant float weights[4] = {1.0f, 2.0f, 3.0f, 4.0f};
struct Cell { float3 at; float weight; };

float scaled(float x) { return x * 0.5f + 1.0f; }

kernel void blur(device float* data [[buffer(0)]], constant int& n [[buffer(1)]], uint gid [[thread_position_in_grid]]) {
    threadgroup Cell tile[16];
    int i = gid;
    tile[i & 15].weight = data[i] * weights[i & 3];
    threadgroup_barrier(metal::mem_flags::mem_threadgroup);
    if (i < n) data[i] = scaled(tile[(i + 1) & 15].weight);
}
