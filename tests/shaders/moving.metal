#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Inputs
{
    float2 resolution;
    float4 mouse;
    float time;
};

struct main0_out
{
    float4 colour [[color(0)]];
};

fragment main0_out main0(constant Inputs& _17 [[buffer(0)]], float4 gl_FragCoord [[position]])
{
    main0_out out = {};
    out.colour = float4(gl_FragCoord.xy / _17.resolution, float(int(_17.mouse.z > 0.0)), 1.0) + float4(fract(_17.time) * 0.0);
    return out;
}

