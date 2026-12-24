#include <metal_stdlib>
#include <metal_math>
#include <metal_texture>
using namespace metal;

#line 90 "core"
struct pixelOutput_0
{
    float4 output_0 [[color(0)]];
};


#line 90
struct pixelInput_0
{
    float2 uv_0 [[user(TEXCOORD)]];
};


#line 1 "picture.slang"
struct Look_0
{
    float gain_0;
};


#line 4498 "core.meta.slang"
struct KernelContext_0
{
    texture2d<float, access::sample> image_0;
    sampler near_0;
    Look_0 constant* look_0;
};


#line 10 "picture.slang"
[[fragment]] pixelOutput_0 shown(pixelInput_0 _S1 [[stage_in]], texture2d<float, access::sample> image_1 [[texture(0)]], sampler near_1 [[sampler(0)]], Look_0 constant* look_1 [[buffer(0)]])
{

#line 10
    thread KernelContext_0 kernelContext_0;

#line 10
    (&kernelContext_0)->image_0 = image_1;

#line 10
    (&kernelContext_0)->near_0 = near_1;

#line 10
    (&kernelContext_0)->look_0 = look_1;

#line 10
    pixelOutput_0 _S2 = { float4(((image_1).sample((near_1), (_S1.uv_0))).xyz * float3(look_1->gain_0) , 1.0) };
    return _S2;
}

