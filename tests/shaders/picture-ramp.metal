#include <metal_stdlib>
#include <metal_math>
#include <metal_texture>
using namespace metal;

#line 1 "picture.slang"
struct Look_0
{
    float gain_0;
};


#line 4498 "core.meta.slang"
struct KernelContext_0
{
    texture2d<float, access::read_write> result_0;
    Look_0 constant* look_0;
};


#line 16 "picture.slang"
[[kernel]] void ramp(uint3 id_0 [[thread_position_in_grid]], texture2d<float, access::read_write> result_1 [[texture(1)]], Look_0 constant* look_1 [[buffer(0)]])
{

#line 16
    thread KernelContext_0 kernelContext_0;

#line 16
    (&kernelContext_0)->result_0 = result_1;

#line 16
    (&kernelContext_0)->look_0 = look_1;
    thread uint w_0;

#line 17
    thread uint h_0;
    (*((&w_0)) = (result_1).get_width(0)),(*((&h_0)) = (result_1).get_height(0));
    (&kernelContext_0)->result_0.write(float4(float(id_0.x) / float(w_0), float(id_0.y) / float(h_0), (&kernelContext_0)->look_0->gain_0 / 2.0, 1.0),id_0.xy);
    return;
}

