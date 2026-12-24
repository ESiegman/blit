#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Inputs
{
    packed_float3 tint;
    float level0;
    uint flip;
};

struct main0_out
{
    float4 colour [[color(0)]];
};

fragment main0_out main0(constant Inputs& _13 [[buffer(0)]])
{
    main0_out out = {};
    float3 c = float3(_13.tint) * _13.level0;
    float3 _34;
    if (_13.flip != 0u)
    {
        _34 = float3(1.0) - c;
    }
    else
    {
        _34 = c;
    }
    out.colour = float4(_34, 1.0);
    return out;
}

