struct Look {
    float gain;  // 0..2 = 1
};
ConstantBuffer<Look> look;
Texture2D image;
SamplerState near;
RWTexture2D<float4> result;

[shader("fragment")]
float4 shown(float2 uv : TEXCOORD0) : SV_Target {
    return float4(image.Sample(near, uv).rgb * look.gain, 1);
}

[shader("compute")]
[numthreads(8, 8, 1)]
void ramp(uint3 id : SV_DispatchThreadID) {
    uint w, h;
    result.GetDimensions(w, h);
    result[id.xy] = float4(float(id.x) / w, float(id.y) / h, look.gain / 2, 1);
}
