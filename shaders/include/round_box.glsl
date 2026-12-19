// blit: shared by the fragment shaders (shaders/build.sh puts it in where
// one says #include "include/round_box.glsl").

// How far a point is outside a box with rounded corners (negative: inside).
// q is measured from the middle of the box.
float round_box(vec2 q, vec2 half_size, float r) {
    vec2 d = abs(q) - half_size + r;
    return length(max(d, 0.0)) + min(max(d.x, d.y), 0.0) - r;
}
