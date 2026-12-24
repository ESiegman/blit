#version 450
layout(push_constant) uniform Push { vec4 place; vec4 tint; } push;
layout(location = 0) in vec2 at;
layout(location = 1) in vec2 uv;
layout(location = 0) out vec2 to_uv;
void main() { to_uv = uv; gl_Position = vec4(at * push.place.xy + push.place.zw, 0.5, 1.0); }
