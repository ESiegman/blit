#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Inputs
{
    float level0;
    float depth;
};

struct main0_out
{
    float4 colour [[color(0)]];
};

struct main0_in
{
    float2 uv [[user(locn0)]];
};

fragment main0_out main0(main0_in in [[stage_in]], constant Inputs& _29 [[buffer(0)]])
{
    main0_out out = {};
    float _22;
    if (in.uv.x < 0.5)
    {
        _22 = 0.0;
    }
    else
    {
        _22 = _29.depth / 10.0;
    }
    out.colour = float4(_22, _29.level0, 0.0, 1.0);
    return out;
}

