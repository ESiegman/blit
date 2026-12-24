// Shader languages for the live tab (shaderlang.hpp): the shaders in a file,
// the text its compiler is given, the files it takes in, and which compilers
// lead from each language to what Vulkan and Metal take.
#include <algorithm>
#include <cstdio>
#include <map>
#include <string>

#include "shaderlang.hpp"

using namespace blit;
using enum ShaderLang;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string entries(ShaderLang lang, std::string_view text, const char* path) {
    std::string why, out;
    for (const ShaderEntry& e : shader_entries(lang, text, path, &why))
        out += (out.empty() ? "" : ", ") + e.name + (e.compute ? " compute " + std::to_string(e.group[0]) + "x" + std::to_string(e.group[1]) + "x" + std::to_string(e.group[2]) : "");
    return out.empty() ? why : out;
}

// The line of `whole` its compiler takes for line `n` of the file's.
static std::string line_said(const std::string& whole, int n) {
    int at = 0;
    for (size_t from = 0; from < whole.size();) {
        const size_t end = std::min(whole.find('\n', from), whole.size());
        const std::string line = whole.substr(from, end - from);
        ++at;
        if (line.starts_with("#line ")) at = std::atoi(line.c_str() + 6) - 1;
        else if (at == n && whole.find("#line ", from) == std::string::npos) return line;
        from = end + 1;
    }
    return "none";
}

static std::string way(ShaderLang from, ShaderLang to, const std::vector<std::string>& have) {
    const ShaderTool* missing = nullptr;
    bool ready = false;
    std::string out;
    for (const ShaderTool* t : shader_way(from, to, [&](const ShaderTool& t) { return std::ranges::find(have, t.name) != have.end(); }, &missing, &ready)) out += (out.empty() ? "" : ", ") + std::string(t->name);
    return ready ? "ready" : !out.empty() ? out : missing ? "missing " + std::string(missing->name) : "no way";
}

int main() {
    check("by the names", std::to_string(shader_lang("a/b.frag") == kGlsl) + std::to_string(shader_lang("b.HLSL") == kHlsl) + std::to_string(shader_lang("b.slang") == kSlang) + std::to_string(shader_lang("b.metal") == kMetal) + std::to_string(shader_lang("a.frag/b") == kNone) +
                              std::to_string(shader_lang("b.cpp") == kNone),
          "111111");

    // The shaders in a file.
    check("GLSL", entries(kGlsl, "#version 450\nvoid main() {}\n", "a.frag"), "main");
    check("GLSL's compute shader", entries(kGlsl, "layout(local_size_x = 8, local_size_y = 4) in;\nvoid main() {}\n", "a.glsl"), "main compute 8x4x1");
    check("a vertex shader", entries(kGlsl, "void main() {}", "a.vert"), "it is a vertex shader: the sandbox runs fragment and compute shaders");
    check("Shadertoy's", entries(kGlsl, "void mainImage(out vec4 c, in vec2 p) { c = vec4(1); }", "a.glsl"), "main");
    check("no main", entries(kGlsl, "// void main() {}\nfloat f();", "a.frag"), "it has no main (or Shadertoy's mainImage)");
    check("HLSL", entries(kHlsl, "float4 VS(uint i : SV_VertexID) : SV_Position { return 0; }\nfloat4 PS(float2 uv : TEXCOORD0) : SV_Target { return 1; }\n[numthreads(8, 8, 1)]\nvoid CS(uint3 id : SV_DispatchThreadID) {}\n", "a.hlsl"),
          "PS, CS compute 8x8x1");
    check("HLSL that gives a struct", entries(kHlsl, "struct Out { float4 c : SV_Target0; };\nOut PS() { Out o; return o; }", "a.hlsl"), "PS");
    check("Slang", entries(kSlang, "[shader(\"vertex\")] float4 v() : SV_Position { return 0; }\n[shader(\"fragment\")]\nfloat4 f(float2 uv : UV) : SV_Target { return 1; }\n[shader(\"compute\")] [numthreads(4,4,1)]\nvoid c() {}\n", "a.slang"),
          "f, c compute 4x4x1");
    check("Metal", entries(kMetal, "vertex float4 v(uint i [[vertex_id]]) { return 0; }\nfragment float4 f(V in [[stage_in]]) { return 1; }\nkernel void k(uint2 p [[thread_position_in_grid]]) {}\n", "a.metal"), "f, k compute 0x0x0");
    check("only a vertex shader", entries(kMetal, "vertex float4 v() { return 0; }", "a.metal"), "it has only a vertex shader: the sandbox runs fragment and compute shaders");

    // The text the compiler is given: the file's lines keep their numbers.
    const std::string plain = "#version 450\nlayout(location = 0) out vec4 c;\nvoid main() { c = vec4(1); }\n";
    const std::string old = "#version 120\nvarying vec2 uv;\nvoid main() { gl_FragColor = vec4(uv, 0, 1); }\n";
    const std::string toy = "// mine\nvoid mainImage(out vec4 c, in vec2 p) {\n    c = vec4(iTime) + texture(iChannel1, p);\n}\n";
    const ShaderEntry main{.name = "main"};
    const std::string a = shader_whole(kGlsl, plain, main), b = shader_whole(kGlsl, old, main), c = shader_whole(kGlsl, toy, main);
    check("its version first", a.substr(0, 13), "#version 450\n");
    check("its lines", line_said(a, 3), "void main() { c = vec4(1); }");
    check("an old one as 450", b.substr(0, 13), "#version 450\n");
    check("its own version a comment", std::to_string(b.contains("//#version 120")), "1");
    check("gl_FragColor given", std::to_string(b.contains("#define gl_FragColor")), "1");
    check("its lines too", line_said(b, 3), "void main() { gl_FragColor = vec4(uv, 0, 1); }");
    check("Shadertoy's inputs, those it uses", std::to_string(c.contains("float iTime;")) + std::to_string(c.contains("sampler2D iChannel1;")) + std::to_string(c.contains("iMouse")) + std::to_string(c.contains("iChannel0")), "1100");
    check("Shadertoy's lines", line_said(c, 3), "    c = vec4(iTime) + texture(iChannel1, p);");
    check("Shadertoy's y goes up", std::to_string(shader_toy(kGlsl, toy)) + std::to_string(shader_toy(kGlsl, plain)), "10");
    check("one it declares is left to it", std::to_string(shader_whole(kGlsl, "uniform float iTime;\n" + toy, main).contains("    float iTime;")), "0");
    const std::string metal = shader_whole(kMetal, "struct V { float4 p [[position]]; float2 uv; float3 n [[user(n)]]; };\nfragment float4 f(V in [[stage_in]]) { return 1; }\n", {.name = "f"});
    check("Metal's vertex shader gives what is taken", std::to_string(metal.contains("vertex blit_vertex_out blit_vertex")) + std::to_string(metal.contains("o.uv = float2(uv);")) + std::to_string(metal.contains("o.n = float3(float3(uv, 0));")) + std::to_string(metal.contains("o.p =")), "1110");

    // The files taken in.
    const std::map<std::string, std::string> files = {{"/s/common.glsl", "#include \"deep/noise.glsl\"\nfloat f() { return 1; }\n"}, {"/s/deep/noise.glsl", "float n;\n"}, {"/s/lib/look.slang", "import base;\n"}, {"/s/lib/base.slang", "struct B {};\n"}};
    const auto read = [&](const std::string& p, std::string* out) {
        const auto it = files.find(p);
        return it != files.end() && (*out = it->second, true);
    };
    const auto names = [&](ShaderLang lang, const std::string& path, const std::string& text, std::string* joined = nullptr) {
        std::string out;
        for (const std::string& s : shader_sources(lang, path, text, read, joined)) out += (out.empty() ? "" : " ") + s;
        return out;
    };
    std::string joined;
    check("#includes, theirs too", names(kGlsl, "/s/a.frag", "#include \"common.glsl\"\n// #include \"no.glsl\"\nvoid main() {}\n", &joined), "/s/a.frag /s/common.glsl /s/deep/noise.glsl");
    check("each in its place", std::to_string(joined.contains("float n;")) + std::to_string(joined.contains("#line 2 \"/s/a.frag\"\n")), "11");
    check("Slang's imports", names(kSlang, "/s/a.slang", "import lib.look;\nimport gone;\n"), "/s/a.slang /s/lib/look.slang /s/lib/base.slang");

    // The compilers.
    check("GLSL to Vulkan", way(kGlsl, kSpirv, {"glslang", "glslc"}) + "; " + way(kGlsl, kSpirv, {"glslc"}), "glslang; glslc");
    check("HLSL to Vulkan", way(kHlsl, kSpirv, {"DXC", "slangc", "glslang"}) + "; " + way(kHlsl, kSpirv, {"glslang", "slangc"}) + "; " + way(kHlsl, kSpirv, {"glslang"}), "DXC; slangc; glslang");
    check("Slang to each", way(kSlang, kSpirv, {"slangc"}) + "; " + way(kSlang, kMetal, {"slangc", "SPIRV-Cross"}), "slangc; slangc");
    check("GLSL to Metal", way(kGlsl, kMetal, {"glslc", "SPIRV-Cross"}), "glslc, SPIRV-Cross");
    check("Metal", way(kMetal, kMetal, {}) + "; " + way(kMetal, kSpirv, {"slangc", "SPIRV-Cross"}), "ready; no way");
    check("what to install", way(kGlsl, kSpirv, {}) + "; " + way(kGlsl, kMetal, {"glslang"}) + "; " + way(kHlsl, kSpirv, {}) + "; " + way(kSlang, kSpirv, {}), "missing glslang; missing SPIRV-Cross; missing glslang; missing slangc");
    for (const ShaderTool& t : shader_tools()) {
        const std::vector<std::string> args = t.args({.from = t.reads[0], .in = "/s/in", .out = "/t/out", .dir = "/s", .entry = {.name = "shade", .compute = true, .group = {1, 1, 1}}});
        check(std::string(t.name) + " is given both files", std::to_string(std::ranges::count(args, std::string("/s/in"))) + std::to_string(std::ranges::count(args, std::string("/t/out"))), "11");
        const bool named = t.reads[0] != kGlsl && t.reads[0] != kSpirv;
        check(std::string(t.name) + " is told where to start", std::to_string(!named || std::ranges::count(args, std::string("shade")) == 1), "1");
    }

    // The names they change in the Metal they write.
    const char* const text = "struct Look { float gain; float level; float x_1; }; float gain0;";
    check("slangc's and SPIRV-Cross's names", shader_own_name("gain_0", text) + " " + shader_own_name("level0", text) + " " + shader_own_name("x_1", text) + " " + shader_own_name("gain0", text) + " " + shader_own_name("Look_2.gain_0[3]", text) + " " + shader_own_name("other_0", text),
          "gain level x_1 gain0 Look.gain[3] other_0");

    if (!failed) std::printf("ok\n");
    return failed != 0;
}
