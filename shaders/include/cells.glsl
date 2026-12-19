// blit: what the text view (grid.frag) and the popups (popup.frag) share:
// their bindings, the uniform block, and how a pixel reads its cell and the
// glyph in it. shaders/build.sh puts it in where a shader says
// #include "include/cells.glsl". Set/binding numbers follow SDL_GPU
// conventions: set 2 = sampled textures then storage buffers, set 3 =
// uniform buffers.

#include "include/round_box.glsl"

layout(set = 2, binding = 0) uniform sampler2D atlas;
layout(std430, set = 2, binding = 1) readonly buffer Cells { uint cells[]; };
layout(set = 2, binding = 2) uniform sampler2D colours;  // colour glyphs (emoji): the atlas's last rows, RGBA

layout(std140, set = 3, binding = 0) uniform Frame {
    vec4 bg;
    vec4 fg;
    vec4 sel;
    vec4 cur_color;
    vec4 thumb_color; // scroll thumb: rgb, and opacity in a
    vec4 cur_rect;    // x0 y0 x1 y1, px
    vec4 thumb_rect;  // x0 y0 x1 y1, px
    vec2 cell;        // cell size, px
    vec2 inv_cell;
    vec2 origin;      // grid position of pixel (0,0), px; >= 0 for the text layer
    vec2 inv_atlas;   // 1 / atlas size
    uint cols;
    uint rows;
    uint atlas_shift;  // log2(slots per atlas row)
    uint cell_base;    // where this layer's cells start in the buffer
    vec4 frame_rect;   // a popup's box: x0 y0 x1 y1, px
    vec4 border;       // its outline: rgb, and the width in px in a (0 = no outline)
    vec4 squiggle;     // the wavy underline: period, amplitude, thickness, middle above the cell bottom (px)
    vec4 guide;        // an indent line: its width in px in x
    vec4 tint_rect;    // x0 y0 x1 y1, px: washed with tint_color (where a dragged tab would land)
    vec4 tint_color;   // rgb, and how strongly in a
    vec4 radii;        // corner radii, px. Text: x of what is selected, y of the cursor, z of a search match,
                       // w of the tinted box. Popup: x of the box, y of a lit run of cells.
    vec4 shadow;       // a popup's shadow: x how far it reaches (px), y how dark, zw which way it falls (px)
    vec4 inset;        // a popup: xy how far inside its cells a lit run's rounded box is (px; y negative:
                       // outside), z the opacity of the whole popup, w how far a run at the grid's edge
                       // goes on into the margin
    vec4 fx;           // text: x how far it is dimmed toward the background, y above 0 while anything is
                       // selected, z pixels to a point
    vec4 palette[32];  // ink colours; a cell picks one with bits 16-20. 0 is plain text,
                       // 24-27 are the four kinds of diagnostic
    vec4 tones[8];     // a popup's other backgrounds for selected cells: a cell names one with bits 21-23 (0: none)
    vec4 colour_inv;   // 1 / the colour atlas's size
    uvec4 colour_at;   // x the first colour glyph's slot, y its row in the atlas
};

// The cell at a grid position, or `outside` where the grid has none.
uint cell_at(ivec2 q, uint outside) {
    if (q.x < 0 || q.y < 0 || q.x >= int(cols) || q.y >= int(rows)) return outside;
    return cells[cell_base + uint(q.y) * cols + uint(q.x)];
}

// A colour glyph's pixel (premultiplied), from the colour atlas.
vec4 colour_of(uint slot, vec2 in_cell) {
    vec2 xy = vec2(float(slot & ((1u << atlas_shift) - 1u)), float((slot >> atlas_shift) - colour_at.y));
    return textureLod(colours, (xy * cell + in_cell + 0.5) * colour_inv.xy, 0.0);
}

// How much of a pixel a glyph from the (coverage) atlas covers.
float glyph_coverage(uint slot, vec2 in_cell) {
    vec2 xy = vec2(float(slot & ((1u << atlas_shift) - 1u)), float(slot >> atlas_shift));
    return textureLod(atlas, (xy * cell + in_cell + 0.5) * inv_atlas, 0.0).r;
}
