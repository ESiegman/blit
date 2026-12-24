#pragma once
// A shader's file made into what the GPU's interface takes (SPIR-V, or
// MSL's text): its compilers run here, one after another (shaderlang.hpp's
// rows), in a folder of blit's own. On a worker thread.
#include <stop_token>
#include <string>
#include <vector>

#include "common.hpp"
#include "shaderlang.hpp"

namespace blit {

struct ShaderMade {
    bool ok = false;
    std::string code;                  // the file made
    bool metal = false;                // (MSL; else SPIR-V)
    ShaderEntry entry;                 // which shader of the file it is, as the file names it
    std::string start;                 // and the function the GPU's interface starts at ("": the only one)
    std::vector<ShaderEntry> entries;  // every shader in it that could be shown
    std::vector<std::string> sources;  // the files it is made of, its own first
    std::string text;                  // the shader's own text, and of all it takes in
    std::string by;                    // the compilers that made it: "glslang", "DXC, SPIRV-Cross"
    bool toy = false;                  // (a Shadertoy shader's y goes up)
    std::string why;                   // not ok: why, in a line
    std::string said;                  // what the compilers said, the shader's own path in it
    const char* missing = nullptr;     // the program that is not here (install.hpp's name)
};

// entry: which of the file's shaders, by name ("" or gone: the first). want:
// kSpirv or kMetal. folder: where what is made goes, one of its own.
ShaderMade shader_make(const std::string& path, const std::string& entry, ShaderLang want, const std::string& folder, std::stop_token stop);

}  // namespace blit
