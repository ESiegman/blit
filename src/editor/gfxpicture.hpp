#pragma once
// A captured picture's bytes as values (gfxpicture.cpp): the format from its
// name as the API has it (VK_FORMAT_B8G8R8A8_SRGB, DXGI_FORMAT_BC7_UNORM,
// GL_RGB10_A2), and where in a capture a texture's bytes are.
#include <string>
#include <string_view>

#include "common.hpp"
#include "gfxframe.hpp"
#include "texdata.hpp"

namespace blit {

// How a pixel, or a block of them, lies in memory.
struct GfxFormat {
    enum class Is : u8 { kUnorm, kSnorm, kUint, kSint, kFloat, kUfloat };
    struct Part {
        char what = 'R';  // R G B A, D(epth), S(tencil), L(uminance)
        u8 at = 0, bits = 0;
        Is is = Is::kUnorm;
    };
    std::string name;  // "B8G8R8A8_SRGB"
    int bytes = 0;     // of a pixel, or of a block
    int block = 0;     // 1 to 7: BC1 to BC7 (4 × 4 pixels); 0: pixels
    bool is_signed = false;  // (a block's)
    bool opaque = false;     // (a block's: its alpha means nothing)
    bool shared = false;     // three parts with one exponent (E5B9G9R9)
    std::vector<Part> parts;
};

// False, with why, for one not read here ("ASTC_4x4_SRGB_BLOCK is not read").
bool gfx_format(std::string_view name, GfxFormat* out, std::string* why);
// The one glGetTexImage's or glTexImage2D's format and type give ("GL_RGBA", "GL_UNSIGNED_BYTE").
bool gfx_format_gl(std::string_view format, std::string_view type, GfxFormat* out, std::string* why);
u64 gfx_row_bytes(const GfxFormat& f, int w);
u64 gfx_picture_bytes(const GfxFormat& f, int w, int h);

// One picture's values. `row`: from one row (of blocks) to the next, 0: no gaps.
bool gfx_decode(const GfxFormat& f, std::string_view bytes, int w, int h, TextureData* out, std::string* why, u64 row = 0);

struct GfxPictureAt {
    int level = 0, layer = 0;    // asked for
    int levels = 1, layers = 1;  // there are
    std::string from;            // "as the frame started", "as uploaded by glTexImage2D"
};
// A texture's picture as the capture has it, or why it has none.
// `most`: its longest side, more than that left out pixel by pixel (0: all of it).
bool gfx_picture(const GfxFrame& f, u64 resource, GfxPictureAt* at, TextureData* out, std::string* why, int most = 0);

}  // namespace blit
