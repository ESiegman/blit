// The same in Slang.
RWStructuredBuffer<float> a;
groupshared float tile[256];

float scaled(float x) {
    return x * 0.5 + 1.0;
}

[shader("compute")]
[numthreads(8, 8, 1)]
void blur(uint3 id : SV_DispatchThreadID) {
    tile[id.x & 255] = a[id.x];
    GroupMemoryBarrierWithGroupSync();
    a[id.x] = scaled(tile[(id.x + 1) & 255]);
}
