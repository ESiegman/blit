#version 450
layout(binding = 0) uniform Inputs {
    float level;  // [0, 1] = 1
    float depth;  // [0, 10] = 5
};
layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 colour;
void main() { colour = vec4(uv.x < 0.5 ? 0 : depth / 10, level, 0, 1); }
