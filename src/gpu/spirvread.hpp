#pragma once
// What a SPIR-V shader wants given to it: its uniform blocks and the values
// in them, by name; its pictures, samplers and buffers; the picture a
// compute shader writes; what a fragment shader takes from the vertex
// shader before it. And that vertex shader, written to suit it: one
// triangle over the whole picture. Pure: shader_vulkan.cpp makes Vulkan's
// objects from it, tests/spirvread_test.cpp checks it.
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

enum class SpirvKind : u8 { kUniforms, kStorage, kSampled, kSampler, kCombined, kImage, kPush };

struct SpirvValue {
    std::string name;
    u32 offset = 0;
    char type = 'f';  // 'f', 'i', 'u' (32 bits each)
    int count = 1;
};

// A resource the shader declares (kPush: the push constants, of no set).
struct SpirvBinding {
    SpirvKind kind = SpirvKind::kUniforms;
    u32 set = 0, binding = 0, count = 1;
    std::string name;
    u32 size = 0;                    // (kUniforms, kPush)
    std::vector<SpirvValue> values;  // (the same)
    u32 format = 0;                  // (kImage) SPIR-V's ImageFormat
};

// What a fragment shader takes from the shader before it.
struct SpirvStageIn {
    u32 location = 0, component = 0;
    char type = 'f';
    int count = 4;
    bool operator==(const SpirvStageIn&) const = default;
};

struct SpirvShader {
    std::string entry;                   // the entry point read
    std::vector<SpirvBinding> bindings;  // by set and binding, the push constants last
    std::vector<SpirvStageIn> in;
    u32 local[3] = {1, 1, 1};  // a compute shader's group
};

// The entry point `entry` read ("": the first of its kind). False, and why,
// for what is no SPIR-V, has no such entry point, or wants what a picture on
// its own cannot give (a cube map, a mesh's data).
bool spirv_read(std::span<const u32> words, std::string_view entry, bool compute, SpirvShader* out, std::string* why);

// The vertex shader ("main") that goes with a fragment shader: across the
// picture from 0, 0 at its top left to 1, 1, in the first two numbers of
// everything the fragment shader takes (then 0, 1; whole numbers are 0).
std::vector<u32> spirv_vertex(std::span<const SpirvStageIn> in);

}  // namespace blit
