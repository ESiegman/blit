#version 450
layout(binding = 0) uniform Inputs {
    vec2 resolution;
    vec4 mouse;
    float time;
};
layout(location = 0) out vec4 colour;
void main() { colour = vec4(gl_FragCoord.xy / resolution, mouse.z > 0 ? 1 : 0, 1) + fract(time) * 0; }
