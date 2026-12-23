#include "diagramsave.hpp"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace blit {

namespace {

void be32(std::string* out, u32 v) {
    for (int k = 24; k >= 0; k -= 8) *out += static_cast<char>((v >> k) & 0xFF);
}

void chunk(std::string* out, const char* kind, const std::string& data) {
    be32(out, static_cast<u32>(data.size()));
    const size_t from = out->size();
    *out += kind;
    *out += data;
    be32(out, static_cast<u32>(crc32(0, reinterpret_cast<const Bytef*>(out->data() + from), static_cast<uInt>(out->size() - from))));
}

// Two decimals, and none it does not need.
std::string num(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", static_cast<double>(std::isfinite(v) ? v : 0));
    std::string s = b;
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}

std::string path_data(const RasterPath& p) {
    std::string out;
    size_t at = 0;
    for (const u8 v : p.verbs) {
        static constexpr const char* kNames[] = {"M", "L", "Q", "C", "Z"};
        static constexpr size_t kPoints[] = {1, 1, 2, 3, 0};
        if (v > RasterPath::kClose) continue;
        out += kNames[v];
        for (size_t k = 0; k < kPoints[v] * 2 && at < p.pts.size(); ++k) out += (k ? " " : "") + num(p.pts[at++]);
    }
    return out;
}

std::string paint(const char* what, DiagramColour c) {
    if (c.none()) return std::string(" ") + what + "=\"none\"";
    auto byte = [](float v) { return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255)); };
    char b[64];
    std::snprintf(b, sizeof b, " %s=\"#%02x%02x%02x\"", what, byte(c.r), byte(c.g), byte(c.b));
    std::string s = b;
    if (c.a < 1) s += std::string(" ") + what + "-opacity=\"" + num(c.a) + "\"";
    return s;
}

}  // namespace

std::string png_bytes(const u8* rgba, int w, int h) {
    if (w <= 0 || h <= 0) return {};
    const size_t n = static_cast<size_t>(w) * static_cast<size_t>(h);
    bool opaque = true;
    for (size_t k = 0; k < n && opaque; ++k) opaque = rgba[k * 4 + 3] == 255;
    const size_t channels = opaque ? 3 : 4, row = static_cast<size_t>(w) * channels;
    // Each row as what it differs from the one above by: a diagram's rows are mostly the same.
    std::string raw((row + 1) * static_cast<size_t>(h), '\0');
    for (size_t y = 0; y < static_cast<size_t>(h); ++y) {
        raw[y * (row + 1)] = 2;
        for (size_t x = 0; x < static_cast<size_t>(w); ++x)
            for (size_t c = 0; c < channels; ++c) {
                const size_t at = (y * static_cast<size_t>(w) + x) * 4 + c;
                const u8 up = y ? rgba[at - static_cast<size_t>(w) * 4] : u8{0};
                raw[y * (row + 1) + 1 + x * channels + c] = static_cast<char>(static_cast<u8>(rgba[at] - up));
            }
    }
    uLongf size = compressBound(static_cast<uLong>(raw.size()));
    std::string packed(size, '\0');
    if (compress2(reinterpret_cast<Bytef*>(packed.data()), &size, reinterpret_cast<const Bytef*>(raw.data()), static_cast<uLong>(raw.size()), 6) != Z_OK) return {};
    packed.resize(size);
    std::string out = "\x89PNG\r\n\x1a\n";
    std::string head;
    be32(&head, static_cast<u32>(w)), be32(&head, static_cast<u32>(h));
    head += '\x08';
    head += static_cast<char>(opaque ? 2 : 6);
    head.append(3, '\0');
    chunk(&out, "IHDR", head);
    chunk(&out, "IDAT", packed);
    chunk(&out, "IEND", {});
    return out;
}

std::string svg_text(const Drawing& d, const DiagramFont& font, const DiagramPalette& pal) {
    std::string out = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" + num(d.w) + "\" height=\"" + num(d.h) + "\" viewBox=\"0 0 " + num(d.w) + " " + num(d.h) + "\">\n";
    out += "<rect width=\"100%\" height=\"100%\"" + paint("fill", {pal.bg[0], pal.bg[1], pal.bg[2], 1}) + "/>\n";
    for (const DiagramItem& it : d.items) {
        if (it.kind == DiagramItem::kText) {
            RasterPath words;
            font.outline(it.text, it.x, it.y, it.size, it.bold, &words);
            if (words.empty()) continue;
            if (it.italic)  // (leaning, as diagram_paint has it)
                for (size_t k = 0; k + 1 < words.pts.size(); k += 2) words.pts[k] += (it.y - words.pts[k + 1]) * 0.2f;
            out += "<path d=\"" + path_data(words) + "\"" + paint("fill", it.fill) + "/>\n";
            continue;
        }
        if (it.path.empty()) continue;
        out += "<path d=\"" + path_data(it.path) + "\"" + paint("fill", it.fill);
        if (!it.stroke.none() && it.width > 0) {
            out += paint("stroke", it.stroke) + " stroke-width=\"" + num(it.width) + "\"";
            if (!it.dash.empty()) {
                out += " stroke-dasharray=\"";
                for (size_t k = 0; k < it.dash.size(); ++k) out += (k ? " " : "") + num(it.dash[k]);
                out += "\"";
            }
            if (it.cap != RasterStroke::kButt) out += it.cap == RasterStroke::kRound ? " stroke-linecap=\"round\"" : " stroke-linecap=\"square\"";
            if (it.join != RasterStroke::kMiter) out += it.join == RasterStroke::kRoundJoin ? " stroke-linejoin=\"round\"" : " stroke-linejoin=\"bevel\"";
        }
        out += "/>\n";
    }
    return out + "</svg>\n";
}

}  // namespace blit
