#pragma once
// The inputs of a shader being tried (appshader.cpp), as its tab shows and
// changes them: the values and pictures the shader declares (shadergpu.h
// tells them), which of them are given by blit (the time, the picture's
// size, the mouse, by their names), what the shader's own text says of the
// rest (a start, a range, a colour), and each as bytes for the GPU. Pure.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "shaderlang.hpp"

namespace blit {

// What blit gives by itself.
enum class ShaderAuto : u8 { kNone, kTime, kDelta, kFrame, kRate, kSize, kMouse, kDate };

struct ShaderMoment {
    double time = 0, delta = 0, rate = 0;  // seconds, seconds, frames a second
    i64 frame = 0;
    int w = 0, h = 0;                 // the picture's size
    double mouse[4] = {0, 0, 0, 0};   // Shadertoy's: where it is held (px), and where it was pressed (negative: let go)
    double date[4] = {0, 0, 0, 0};    // year, month (from 0), day, seconds of it
};

struct ShaderInput {
    bool picture = false;
    int slot = 0;       // its block's, or the picture's
    u32 offset = 0;
    char type = 'f';    // 'f', 'i', 'u', 'b'
    int count = 1;
    std::string name;   // as the shader has it
    // From here on, what is made of it.
    ShaderAuto is = ShaderAuto::kNone;
    bool automatic = false;  // given by blit (until it is changed)
    bool on_off = false, colour = false, ranged = false;
    double low = 0, high = 1;
    double start[4] = {0, 0, 0, 0}, v[4] = {0, 0, 0, 0};
    std::string file;  // a picture's ("": the checkerboard)

    bool changed() const;
};

// What it is, by its name and the shader's text: `float speed; // [0, 10] = 2`
// is from 0 to 10 and starts at 2; `float3 tint = float3(1, 0.5, 0);` starts
// there and is a colour. Its value is set to its start.
void shader_input_read(ShaderInput& in, std::string_view text);
// Inputs told anew (the shader compiled again): the values, pictures and
// what was set by hand of those that are still there, by name and shape. A
// value left at its start follows the text's.
void shader_inputs_keep(std::vector<ShaderInput>& now, const std::vector<ShaderInput>& before);
// Two values of one name (in two blocks) told apart by their blocks' names.
void shader_inputs_named(std::vector<ShaderInput>& in, const std::vector<std::pair<int, std::string>>& blocks);

// Its value for the GPU, blit's own at that moment.
std::string shader_input_bytes(const ShaderInput& in, const ShaderMoment& now);
// Its value in words: "0.5", "1, 0.5, 0", "on", "#ff8000".
std::string shader_input_text(const ShaderInput& in);
// One typed: numbers, on or off, a colour as #rrggbb. False: it is not one.
bool shader_input_parse(std::string_view typed, ShaderInput& in);
// Moved by so many steps (a hundredth of its range; whole numbers by one),
// its numbers together, kept in its range where the text gives one.
void shader_input_step(ShaderInput& in, double steps);
// How far along its range its first number is, 0 to 1, and set from that.
double shader_input_part(const ShaderInput& in);
void shader_input_set_part(ShaderInput& in, double part);

}  // namespace blit
