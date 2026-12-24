#pragma once
// Shader languages, as a shader is tried in blit's sandbox (appshader.cpp):
// which one a file is in, the fragment and compute shaders in it, the text
// handed to its compiler (a Shadertoy or a WebGL shader made a whole one, a
// Metal one given its vertex shader), the files it takes in, and the
// compilers, each a row of shader_tools(): what it reads, what it makes and
// how it is asked. Pure, apart from shader_sources, which reads files with
// the function it is given.
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

enum class ShaderLang : u8 { kNone, kGlsl, kHlsl, kSlang, kMetal, kSpirv };
// By the file's extension (kNone: it is none of them).
ShaderLang shader_lang(std::string_view path);
const char* shader_lang_name(ShaderLang lang);

// A shader in a file that can be shown: a fragment shader, or a compute
// shader that writes a picture.
struct ShaderEntry {
    std::string name;
    bool compute = false;
    u32 group[3] = {0, 0, 0};  // a compute shader's groups, where the text gives their size
    bool operator==(const ShaderEntry&) const = default;
};
// Those in a file, in its order; none: why.
std::vector<ShaderEntry> shader_entries(ShaderLang lang, std::string_view text, std::string_view path, std::string* why);

// The text the compiler is given. GLSL: with #include allowed; a Shadertoy
// shader (mainImage) with its inputs and a main; one written for OpenGL ES 2
// or with no #version as version 450. Metal: a fragment shader's vertex
// shader after it. The user's lines keep their numbers. The rest: as it is.
std::string shader_whole(ShaderLang lang, std::string_view text, const ShaderEntry& entry);
// Whether it is a Shadertoy shader: its y goes up.
bool shader_toy(ShaderLang lang, std::string_view text);

// The files a shader takes in that are there (#include "...", Slang's import
// and __include), those they take in too, in full, the file itself first.
// read: a file's text, false if it is not there. joined: the text with each
// #include in its place, for Metal's compiler, which looks for none (null:
// not wanted).
std::vector<std::string> shader_sources(ShaderLang lang, const std::string& path, const std::string& text, const std::function<bool(const std::string&, std::string*)>& read,
                                        std::string* joined = nullptr);

// One compiler's work: a file read, a file made.
struct ShaderJob {
    ShaderLang from = ShaderLang::kNone;
    std::string in, out;
    std::string dir;  // where the shader is: its #includes are looked for there
    ShaderEntry entry;
};
struct ShaderTool {
    const char* name;                    // as its makers call it
    std::vector<const char*> programs;   // the first of these on the PATH
    std::vector<ShaderLang> reads;       // the best at each first (shader_tools' order)
    ShaderLang makes;                    // kSpirv or kMetal
    const char* install;                 // blit's name for installing it (install.hpp)
    bool packaged;                       // most systems' packages have it
    std::vector<std::string> (*args)(const ShaderJob&);  // after the program
};
std::span<const ShaderTool> shader_tools();
// A value's name as the shader's text has it, from what a compiler called it
// in the Metal it wrote: slangc's "speed_0", SPIRV-Cross's "level0" (for a
// word Metal keeps to itself).
std::string shader_own_name(std::string_view name, std::string_view text);

// The compilers to run, one after another, to have `lang` as `want`: the
// shortest way with the programs that are here (have: is one there), empty
// where there is none, with *missing a tool to install for one.
// Nothing to run (Metal's own language, for Metal): *ready.
std::vector<const ShaderTool*> shader_way(ShaderLang lang, ShaderLang want, const std::function<bool(const ShaderTool&)>& have, const ShaderTool** missing, bool* ready);

}  // namespace blit
