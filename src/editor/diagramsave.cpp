#include "diagramsave.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace blit {

namespace {

// Two decimals, and none it does not need.
std::string num(float v) {
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", static_cast<double>(std::isfinite(v) ? v : 0));
    std::string s = b;
    while (s.back() == '0') s.pop_back();
    if (s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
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

std::string svg_path(const RasterPath& p, float scale) {
    std::string out;
    size_t at = 0;
    for (const u8 v : p.verbs) {
        static constexpr const char* kNames[] = {"M", "L", "Q", "C", "Z"};
        static constexpr size_t kPoints[] = {1, 1, 2, 3, 0};
        if (v > RasterPath::kClose) continue;
        out += kNames[v];
        for (size_t k = 0; k < kPoints[v] * 2 && at < p.pts.size(); ++k) out += (k ? " " : "") + num(p.pts[at++] * scale);
    }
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
            out += "<path d=\"" + svg_path(words) + "\"" + paint("fill", it.fill) + "/>\n";
            continue;
        }
        if (it.path.empty()) continue;
        out += "<path d=\"" + svg_path(it.path) + "\"" + paint("fill", it.fill);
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
