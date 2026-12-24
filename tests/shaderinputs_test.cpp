// A shader's inputs as its live tab shows and changes them
// (shaderinputs.hpp): what they are by their names and the shader's text,
// their values typed, moved and kept, and their bytes for the GPU.
#include <cstdio>
#include <cstring>
#include <string>

#include "shaderinputs.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static ShaderInput input(const char* name, char type, int count, const char* text) {
    ShaderInput in;
    in.name = name, in.type = type, in.count = count;
    shader_input_read(in, text);
    return in;
}
static std::string told(const ShaderInput& in) {
    char b[64];
    std::snprintf(b, sizeof b, " %g..%g", in.low, in.high);
    return in.automatic ? "automatic" : shader_input_text(in) + (in.on_off ? "" : b) + (in.colour ? " colour" : "");
}

static std::string typed(const char* what, ShaderInput& in) {
    const bool took = shader_input_parse(what, in);
    return (took ? "" : "no: ") + shader_input_text(in);
}

int main() {
    // Starts, ranges and kinds, in each language's words.
    check("a range and a start", told(input("level", 'f', 1, "uniform float level; // [0, 10] = 2")), "2 0..10");
    check("a range with dots", told(input("level", 'f', 1, "    float level;  // 0.5..4")), "1 0.5..4");
    check("an initialiser", told(input("speed", 'f', 1, "uniform float speed = 3.5;")), "3.5 0..7");
    check("a colour by its name", told(input("tint", 'f', 3, "    float3 tint = float3(1, 0.5, 0);")), "#ff8000 0..1 colour");
    check("one said to be", told(input("sky", 'f', 3, "vec3 sky; // colour")), "#ffffff 0..1 colour");
    check("on and off", told(input("flip", 'u', 1, "    bool flip;")), "off");
    check("on at the start", told(input("flip", 'u', 1, "bool flip = true;")), "on");
    check("a whole number", told(input("steps", 'i', 1, "int steps; // [1, 64] = 8")), "8 1..64");
    check("nothing said", told(input("gain", 'f', 1, "")), "1 0..2");
    check("another's comment is not its", told(input("a", 'f', 1, "float ab; // [0, 9] = 9\nfloat a;")), "1 0..2");
    check("below zero", told(input("bias", 'f', 1, "float bias; // [-1, 1] = 0")), "0 -1..1");
    // What blit gives.
    for (const char* name : {"time", "iTime", "u_time", "uTime", "iMouse", "u_resolution"})
        check(name, told(input(name, 'f', std::string_view(name).contains("ime") ? 1 : 2, "")), "automatic");
    check("a time that is no number of seconds", told(input("time", 'f', 4, "")).contains("automatic") ? "automatic" : "not", "not");

    // Typed.
    ShaderInput level = input("level", 'f', 1, "float level; // [0, 1] = 1");
    check("a number", typed(" 0.25 ", level), "0.25");
    check("no number", typed("much", level), "no: 0.25");
    ShaderInput tint = input("tint", 'f', 3, "vec3 tint;");
    check("a colour", typed("#0f8", tint), "#00ff88");
    check("three numbers", typed("1, 0, 0", tint), "#ff0000");
    check("two are not three", typed("1, 0", tint), "no: #ff0000");
    ShaderInput flip = input("flip", 'u', 1, "bool flip;");
    check("on", typed("on", flip), "on");
    // Moved.
    shader_input_step(level, 10);
    check("ten steps", shader_input_text(level), "0.35");
    shader_input_step(level, 100);
    check("no further than its range", shader_input_text(level), "1");
    shader_input_set_part(level, 0.5);
    check("its slider's middle", shader_input_text(level), "0.5");
    ShaderInput steps = input("steps", 'i', 1, "int steps; // [1, 64] = 8");
    shader_input_step(steps, -3);
    check("whole numbers by one", shader_input_text(steps), "5");
    ShaderInput time = input("time", 'f', 1, "");
    shader_input_step(time, 1);
    check("one of blit's taken by hand", time.automatic ? "automatic" : "by hand", "by hand");

    // Kept as the shader is compiled again.
    std::vector<ShaderInput> before = {level, steps, input("gone", 'f', 1, "")};
    std::vector<ShaderInput> now = {input("steps", 'i', 1, "int steps; // [1, 4] = 2"), input("level", 'f', 1, "float level; // [0, 1] = 0.1"), input("speed", 'f', 1, "float speed = 7;")};
    shader_inputs_keep(now, before);
    check("changed ones kept, in their new range", told(now[0]) + ", " + told(now[1]) + ", " + told(now[2]), "4 1..4, 0.5 0..1, 7 0..14");
    before = {input("speed", 'f', 1, "float speed = 7;")}, now = {input("speed", 'f', 1, "float speed = 9;")};
    shader_inputs_keep(now, before);
    check("one at its start follows the text's", shader_input_text(now[0]), "9");
    std::vector<ShaderInput> two = {input("gain", 'f', 1, ""), input("gain", 'f', 1, "")};
    two[1].slot = 1;
    shader_inputs_named(two, {{0, "a"}, {1, "b"}});
    check("two of a name", two[0].name + " " + two[1].name, "a.gain b.gain");

    // Bytes.
    const auto floats = [](const std::string& b) {
        std::string out;
        for (size_t i = 0; i + 4 <= b.size(); i += 4) {
            float f = 0;
            std::memcpy(&f, b.data() + i, 4);
            char s[24];
            std::snprintf(s, sizeof s, "%s%g", i ? " " : "", static_cast<double>(f));
            out += s;
        }
        return out;
    };
    ShaderMoment at;
    at.time = 2.5, at.w = 640, at.h = 480, at.mouse[0] = 3, at.frame = 7;
    check("the time", floats(shader_input_bytes(input("iTime", 'f', 1, ""), at)), "2.5");
    check("the size", floats(shader_input_bytes(input("iResolution", 'f', 3, ""), at)), "640 480 1");
    check("the mouse", floats(shader_input_bytes(input("mouse", 'f', 4, ""), at)), "3 0 0 0");
    check("a value", floats(shader_input_bytes(level, at)), "0.5");
    i32 frame = 0;
    const std::string b = shader_input_bytes(input("iFrame", 'i', 1, ""), at);
    if (b.size() == 4) std::memcpy(&frame, b.data(), 4);
    check("the frame", std::to_string(frame), "7");
    check("a Metal bool is a byte", std::to_string(shader_input_bytes(input("flip", 'b', 1, "bool flip = true;"), at).size()), "1");

    if (!failed) std::printf("ok\n");
    return failed != 0;
}
