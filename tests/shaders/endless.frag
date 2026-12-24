#version 450
layout(binding = 0) uniform Inputs {
    int forever;  // [0, 1] = 0
};
layout(location = 0) out vec4 colour;
void main() {
    uint x = uint(gl_FragCoord.x);
    for (uint i = 0u; forever != 0 || i < 4u; ++i) x = x * 1664525u + i;
    colour = vec4(0, 0, 1, float(x));
}
