#pragma once
// The program a shader being tried runs in, and blit's end of it.
//
// `blit --shader-run` (shader_run_main, shaderrun.cpp) draws one shader at a
// time with the GPU (shadergpu.h) into a file both have mapped. It is asked
// a line at a time on its stdin, its fields a tab apart, and answers on its
// stdout. ShaderBox starts it, asks, and ends it when an answer does not
// come in time: a shader that never ends, or a driver that falls over it,
// takes that program with it and not blit.
//
//   load N spirv|msl f|c GX GY GZ ENTRY PATH   the shader in a file, taken
//       block SLOT NAME                        what it declares...
//       value SLOT OFFSET TYPE COUNT NAME
//       picture SLOT NAME
//       loaded N   or   refused N WHY          (the last one is then still there)
//   size W H PATH                              the file drawn into: W * H * 4 bytes (no answer)
//   set SLOT OFFSET HEX                        a block's bytes (none)
//   image SLOT W H PATH                        a picture's pixels, RGBA (none)
//   draw N
//       drew N MICROSECONDS   or   failed N WHY
//
// Its first line is "device NAME", or "none WHY" before it ends; "lost WHY"
// is its last where the GPU gave up on the shader.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A name or a reason as one field of a line, and back.
std::string shader_field(std::string_view s);
std::string shader_unfield(std::string_view s);

class ShaderBox {
public:
    enum class End : u8 { kEnded, kHung };
    struct Hooks {
        std::function<void(std::vector<std::string>)> line;     // an answer, in its fields
        std::function<void(End, const std::string& why)> ended;  // it is gone (not after stop())
    };
    // Both are called on a thread of its own, one at a time.
    ShaderBox(std::vector<std::string> argv, Hooks hooks);
    ~ShaderBox();  // (ended, waiting for nothing it does)
    ShaderBox(const ShaderBox&) = delete;
    ShaderBox& operator=(const ShaderBox&) = delete;

    // Asked something. answer_ms: how long the answer may take before it is
    // taken as hung and killed (0: there is no answer). Only while nothing
    // else is waited for, so that it is there to read what it is asked.
    void ask(const std::vector<std::string>& fields, int answer_ms = 0);
    i64 pid() const;

private:
    struct Shared;
    std::shared_ptr<Shared> s_;
};

int shader_run_main();

}  // namespace blit
