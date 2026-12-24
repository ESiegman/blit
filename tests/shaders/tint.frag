#version 450
layout(binding = 0) uniform Inputs {
    vec3 tint;    // = 1, 0.5, 0
    float level;  // [0, 1] = 1
    bool flip;
};
layout(location = 0) out vec4 colour;
void main() {
    vec3 c = tint * level;
    colour = vec4(flip ? vec3(1) - c : c, 1);
}
