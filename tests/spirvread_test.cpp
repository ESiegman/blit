// What a SPIR-V shader wants given to it (spirvread.hpp), read from the ones
// in tests/shaders, and the vertex shader written to go with it.
#include <cstdio>
#include <cstring>
#include <string>

#include "spirvread.hpp"

using namespace blit;

static int failed = 0;
static std::string folder;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::vector<u32> file(const std::string& name) {
    std::vector<u32> out;
    if (FILE* const f = std::fopen((folder + "/" + name).c_str(), "rb")) {
        u32 w = 0;
        while (std::fread(&w, 4, 1, f) == 1) out.push_back(w);
        std::fclose(f);
    }
    return out;
}

static std::string told(const SpirvShader& s) {
    static constexpr const char* kKinds[] = {"uniforms", "storage", "sampled", "sampler", "combined", "image", "push"};
    std::string out = s.entry;
    for (const SpirvBinding& b : s.bindings) {
        out += "; " + std::string(kKinds[static_cast<int>(b.kind)]) + " " + std::to_string(b.set) + "." + std::to_string(b.binding) + " " + b.name;
        for (const SpirvValue& v : b.values) out += ", " + v.name + " " + v.type + std::to_string(v.count) + " at " + std::to_string(v.offset);
    }
    for (const SpirvStageIn& i : s.in) out += "; in " + std::to_string(i.location) + " " + i.type + std::to_string(i.count);
    return out;
}

static std::string read(const std::vector<u32>& words, const std::string& entry, bool compute) {
    SpirvShader s;
    std::string why;
    return spirv_read(words, entry, compute, &s, &why) ? told(s) : why;
}

int main(int argc, char** argv) {
    if (argc > 1) folder = argv[1];
    // glslang's, with a block of each kind of value and what comes from the vertex shader.
    check("a block's values", read(file("tint.spv"), "", false), "main; uniforms 0.0 Inputs, tint f3 at 0, level f1 at 12, flip u1 at 16");
    check("what the vertex shader gives", read(file("green.spv"), "main", false), "main; uniforms 0.0 Inputs, level f1 at 0, depth f1 at 4; in 0 f2");
    check("values aligned", read(file("moving.spv"), "", false), "main; uniforms 0.0 Inputs, resolution f2 at 0, mouse f4 at 16, time f1 at 32");
    // slangc's: a picture and its sampler apart, and one a compute shader writes.
    const std::string shown = read(file("picture-shown.spv"), "", false);
    check("a picture and a sampler", shown, "main; uniforms 0.0 look, gain f1 at 0; sampled 0.1 image; sampler 0.2 near; in 0 f2");
    SpirvShader s;
    std::string why;
    check("a compute shader", spirv_read(file("picture-ramp.spv"), "", true, &s, &why) ? told(s) : why, "main; uniforms 0.0 look, gain f1 at 0; image 0.3 result");
    check("its groups", std::to_string(s.local[0]) + " " + std::to_string(s.local[1]) + " " + std::to_string(s.local[2]), "8 8 1");

    // What is none.
    check("no such entry", read(file("tint.spv"), "other", false), "it has no fragment shader named other");
    check("not a compute shader", read(file("tint.spv"), "", true), "it has no compute shader");
    check("no SPIR-V", read({1, 2, 3, 4, 5, 6}, "", false), "it is not SPIR-V");
    check("nothing", read({}, "", false), "it is not SPIR-V");
    std::vector<u32> cut = file("tint.spv");
    cut.resize(cut.size() / 2);
    cut.back() = 0x00FF0000;
    check("cut short", read(cut, "", false), "the SPIR-V is cut short");
    // (Any part of one read without a fault, whatever it says.)
    const std::vector<u32> whole = file("picture-shown.spv");
    for (size_t n = 0; n < whole.size(); ++n) {
        (void)read({whole.begin(), whole.begin() + static_cast<long>(n)}, "", false);
        std::vector<u32> other = whole;
        other[n] ^= 0x00010001;
        (void)read(other, "", false);
    }

    // The vertex shader: a module of its own, with an output for each input.
    const std::vector<SpirvStageIn> in = {{0, 0, 'f', 2}, {3, 0, 'u', 1}};
    const std::vector<u32> v = spirv_vertex(in);
    check("SPIR-V", std::to_string(v.size() > 5 && v[0] == 0x07230203), "1");
    u32 outputs = 0, entries = 0, at = 5;
    for (; at < v.size() && v[at] >> 16; at += v[at] >> 16) {
        if ((v[at] & 0xFFFF) == 15) ++entries;
        if ((v[at] & 0xFFFF) == 71 && v[at + 2] == 30) ++outputs;  // OpDecorate Location
    }
    check("whole instructions", std::to_string(at), std::to_string(v.size()));
    check("an entry point", std::to_string(entries), "1");
    check("its outputs' places", std::to_string(outputs), "2");
    if (argc > 2)  // (written for spirv-val to read)
        if (FILE* const f = std::fopen(argv[2], "wb")) std::fwrite(v.data(), 4, v.size(), f), std::fclose(f);

    if (!failed) std::printf("ok\n");
    return failed != 0;
}
