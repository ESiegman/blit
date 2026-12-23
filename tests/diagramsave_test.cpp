// A diagram saved as a picture (diagramsave.hpp, pngwrite.hpp): a PNG's bytes read back
// as the pixels that went in, its parts' sums right; an SVG's shapes.
#include <zlib.h>

#include <cstdio>
#include <string>
#include <vector>

#include "diagramsave.hpp"
#include "pngwrite.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    got:  %s\n    want: %s\n", what, got.c_str(), want.c_str());
    ++failed;
}

static u32 be32(const std::string& s, size_t at) {
    u32 v = 0;
    for (size_t k = 0; k < 4; ++k) v = v << 8 | static_cast<u8>(s[at + k]);
    return v;
}

// A PNG of ours read back (rows as they are, or what they differ by from the left or from above): "WxH channels ok", or what is wrong.
static std::string back(const std::string& png, const std::vector<u8>& rgba) {
    if (!png.starts_with("\x89PNG\r\n\x1a\n")) return "no signature";
    std::string kinds, data;
    u32 w = 0, h = 0;
    size_t channels = 0;
    for (size_t at = 8; at + 12 <= png.size();) {
        const u32 n = be32(png, at);
        const std::string kind = png.substr(at + 4, 4);
        if (at + 12 + n > png.size()) return "a part runs over";
        if (be32(png, at + 8 + n) != static_cast<u32>(crc32(0, reinterpret_cast<const Bytef*>(png.data() + at + 4), n + 4))) return kind + "'s sum is wrong";
        if (kind == "IHDR") w = be32(png, at + 8), h = be32(png, at + 12), channels = png[at + 17] == 2 ? 3 : 4;
        if (kind == "IDAT") data += png.substr(at + 8, n);
        kinds += kind + " ";
        at += 12 + n;
    }
    std::string raw((w * channels + 1) * h, '\0');
    uLongf size = static_cast<uLongf>(raw.size());
    if (uncompress(reinterpret_cast<Bytef*>(raw.data()), &size, reinterpret_cast<const Bytef*>(data.data()), static_cast<uLong>(data.size())) != Z_OK || size != raw.size()) return "does not unpack";
    std::vector<u8> above(w * channels, 0);
    for (size_t y = 0; y < h; ++y) {
        const char filter = raw[y * (w * channels + 1)];
        if (filter < 0 || filter > 2) return "another filter";
        for (size_t x = 0; x < w * channels; ++x) {
            above[x] = static_cast<u8>((filter == 2 ? above[x] : filter == 1 && x >= channels ? above[x - channels] : 0) + static_cast<u8>(raw[y * (w * channels + 1) + 1 + x]));
            if (above[x] != rgba[(y * w + x / channels) * 4 + x % channels]) return "another pixel";
        }
    }
    return std::to_string(w) + "x" + std::to_string(h) + " " + std::to_string(channels) + " " + kinds;
}

int main() {
    std::vector<u8> px(31 * 17 * 4);
    for (size_t k = 0; k < px.size(); ++k) px[k] = k % 4 == 3 ? u8{255} : static_cast<u8>(k * 37 % 251);
    check("opaque", back(png_write(px.data(), 31, 17), px), "31x17 3 IHDR IDAT IEND ");
    // Pixels have their colours multiplied by their alpha; a PNG's have not.
    std::vector<u8> plain = px;
    px[4] = 40, px[5] = 20, px[6] = 0, px[7] = 40;
    plain[4] = 255, plain[5] = 128, plain[6] = 0, plain[7] = 40;
    check("with alpha", back(png_write(px.data(), 31, 17), plain), "31x17 4 IHDR IDAT IEND ");
    check("nothing", png_write(px.data(), 0, 5), "");

    Drawing d;
    d.w = 20.5f, d.h = 10;
    RasterPath p;
    p.move_to(1, 2), p.line_to(3.25f, 2), p.quad_to(4, 2, 4, 3), p.cubic_to(1, 1, 2, 2, 3, 3), p.close();
    d.shape(p, {1, 0, 0, 0.5f}, {0, 0, 1, 1}, 1.5f, {2, 1}, RasterStroke::kRound);
    DiagramFont font;
    DiagramPalette pal;
    check("an SVG", svg_text(d, font, pal),
          "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"20.5\" height=\"10\" viewBox=\"0 0 20.5 10\">\n<rect width=\"100%\" height=\"100%\" fill=\"#000000\"/>\n"
          "<path d=\"M1 2L3.25 2Q4 2 4 3C1 1 2 2 3 3Z\" fill=\"#ff0000\" fill-opacity=\"0.5\" stroke=\"#0000ff\" stroke-width=\"1.5\" stroke-dasharray=\"2 1\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>\n</svg>\n");
    if (!failed) std::printf("ok\n");
    return failed != 0;
}
