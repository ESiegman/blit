#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Inputs
{
    int forever;
};

struct main0_out
{
    float4 colour [[color(0)]];
};

fragment main0_out main0(constant Inputs& _27 [[buffer(0)]], float4 gl_FragCoord [[position]])
{
    main0_out out = {};
    uint x = uint(gl_FragCoord.x);
    for (uint i = 0u; (_27.forever != 0) || (i < 4u); i++)
    {
        x = (x * 1664525u) + i;
    }
    out.colour = float4(0.0, 0.0, 1.0, float(x));
    return out;
}

