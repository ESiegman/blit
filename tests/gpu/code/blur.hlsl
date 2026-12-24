// The same in HLSL.
#include "scale.hlsli"
RWStructuredBuffer<float> a : register(u1);
Texture2D<float4> t : register(t2);
groupshared float tile[256];

[numthreads(8, 8, 1)]
void BlurRows(uint3 id : SV_DispatchThreadID) {
    tile[id.x & 255] = a[id.x] + t.Load(int3(0, 0, 0)).x;
    GroupMemoryBarrierWithGroupSync();
    a[id.x] = scaled(tile[(id.x + 1) & 255]);
}
