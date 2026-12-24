// Captured pictures (gfxpicture.hpp). A format is read from its name: the
// three APIs all spell out which bits are what, so one reader of names serves
// them, and a format that no table here lists still works if it is spelled
// alike. The blocks (BC1 to BC7) are bcdec's (third_party/bcdec).
#include "gfxpicture.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>

#include "bcdec.h"

namespace blit {

namespace {

using Is = GfxFormat::Is;

bool digit(char c) { return c >= '0' && c <= '9'; }

// OpenGL's sized formats that aren't spelled out as the others are, each as
// RenderDoc has glGetTexImage give it.
std::string_view gl_spelled(std::string_view n) {
    static constexpr std::string_view kWords[][2] = {
        {"R3_G3_B2", "R3G3B2_UNORM_PACK8"},
        {"RGB4", "R4G4B4X4_UNORM_PACK16"},
        {"RGBA2", "R8G8B8A8_UNORM"},
        {"RGBA4", "R4G4B4A4_UNORM_PACK16"},
        {"RGB5", "R5G6B5_UNORM_PACK16"},
        {"RGB565", "R5G6B5_UNORM_PACK16"},
        {"RGB5_A1", "R5G5B5A1_UNORM_PACK16"},
        {"RGB10", "R10G10B10X2_UNORM_PACK32"},
        {"RGB10_A2", "A2B10G10R10_UNORM_PACK32"},
        {"RGB10_A2UI", "A2B10G10R10_UINT_PACK32"},
        {"R11F_G11F_B10F", "B10G11R11_UFLOAT_PACK32"},
        {"RGB9_E5", "E5B9G9R9_UFLOAT_PACK32"},
        {"SRGB8_ALPHA8", "R8G8B8A8_SRGB"},
        {"SRGB_ALPHA", "R8G8B8A8_SRGB"},
        {"SRGB8", "R8G8B8_SRGB"},
        {"SRGB", "R8G8B8_SRGB"},
        {"SR8_EXT", "R8_SRGB"},
        {"SRG8_EXT", "R8G8_SRGB"},
        {"ALPHA", "A8_UNORM"},
        {"ALPHA8_EXT", "A8_UNORM"},
        {"LUMINANCE", "L8_UNORM"},
        {"INTENSITY_EXT", "L8_UNORM"},
        {"LUMINANCE_ALPHA", "L8A8_UNORM"},
        {"BGRA", "B8G8R8A8_UNORM"},
        {"BGRA8_EXT", "B8G8R8A8_UNORM"},
        {"DEPTH_COMPONENT16", "D16_UNORM"},
        {"DEPTH_COMPONENT", "D32_UNORM"},
        {"DEPTH_COMPONENT24", "D32_UNORM"},
        {"DEPTH_COMPONENT32", "D32_UNORM"},
        {"DEPTH_COMPONENT32F", "D32_SFLOAT"},
        {"DEPTH24_STENCIL8", "D24S8_UNORM_PACK32"},
        {"DEPTH_STENCIL", "D32X32_SFLOAT"},
        {"DEPTH32F_STENCIL8", "D32X32_SFLOAT"},
        {"STENCIL_INDEX8", "S8_UINT"},
        {"STENCIL_INDEX", "S8_UINT"},
        {"COMPRESSED_RGB_S3TC_DXT1_EXT", "BC1_RGB_UNORM_BLOCK"},
        {"COMPRESSED_RGBA_S3TC_DXT1_EXT", "BC1_RGBA_UNORM_BLOCK"},
        {"COMPRESSED_RGBA_S3TC_DXT3_EXT", "BC2_UNORM_BLOCK"},
        {"COMPRESSED_RGBA_S3TC_DXT5_EXT", "BC3_UNORM_BLOCK"},
        {"COMPRESSED_SRGB_S3TC_DXT1_EXT", "BC1_RGB_SRGB_BLOCK"},
        {"COMPRESSED_SRGB_ALPHA_S3TC_DXT1_EXT", "BC1_RGBA_SRGB_BLOCK"},
        {"COMPRESSED_SRGB_ALPHA_S3TC_DXT3_EXT", "BC2_SRGB_BLOCK"},
        {"COMPRESSED_SRGB_ALPHA_S3TC_DXT5_EXT", "BC3_SRGB_BLOCK"},
        {"COMPRESSED_RED_RGTC1", "BC4_UNORM_BLOCK"},
        {"COMPRESSED_SIGNED_RED_RGTC1", "BC4_SNORM_BLOCK"},
        {"COMPRESSED_RG_RGTC2", "BC5_UNORM_BLOCK"},
        {"COMPRESSED_SIGNED_RG_RGTC2", "BC5_SNORM_BLOCK"},
        {"COMPRESSED_RGB_BPTC_UNSIGNED_FLOAT", "BC6H_UFLOAT_BLOCK"},
        {"COMPRESSED_RGB_BPTC_SIGNED_FLOAT", "BC6H_SFLOAT_BLOCK"},
        {"COMPRESSED_RGBA_BPTC_UNORM", "BC7_UNORM_BLOCK"},
        {"COMPRESSED_SRGB_ALPHA_BPTC_UNORM", "BC7_SRGB_BLOCK"},
    };
    for (const auto& w : kWords)
        if (n == w[0]) return w[1];
    return {};
}

// "RG16F", "RGBA8UI", "R8_SNORM", "RGB": letters, the bits of each, and what they are.
bool gl_plain(std::string_view n, std::string* out) {
    size_t i = 0;
    while (i < n.size() && std::string_view("RGBA").find(n[i]) != std::string_view::npos) ++i;
    const std::string_view letters = n.substr(0, i);
    if (letters != "R" && letters != "RG" && letters != "RGB" && letters != "RGBA" && n != "RED") return false;
    std::string bits;
    if (n == "RED") i = 3;
    while (i < n.size() && digit(n[i])) bits += n[i++];
    if (bits.empty()) bits = "8";
    const std::string_view rest = n.substr(i);
    const std::string_view kind = rest.empty() ? "UNORM" : rest == "F" ? "SFLOAT" : rest == "UI" ? "UINT" : rest == "I" ? "SINT" : rest == "_SNORM" ? "SNORM" : "";
    if (kind.empty()) return false;
    out->clear();
    for (const char c : letters) *out += c + bits;
    *out += "_" + std::string(kind);
    return true;
}

float half(u32 v) {
    const u32 e = v >> 10 & 31, m = v & 1023;
    const float s = v & 0x8000 ? -1.0f : 1.0f;
    if (e == 31) return m ? std::numeric_limits<float>::quiet_NaN() : s * std::numeric_limits<float>::infinity();
    return s * (e ? std::ldexp(1.0f + static_cast<float>(m) / 1024.0f, static_cast<int>(e) - 15) : std::ldexp(static_cast<float>(m), -24));
}

// An unsigned float with 5 bits of exponent, the rest its fraction (11 and 10 bits in all).
float small_float(u32 v, int bits) {
    const int frac = bits - 5;
    const u32 e = v >> frac, m = v & ((1u << frac) - 1);
    if (e == 31) return m ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
    const float part = static_cast<float>(m) / static_cast<float>(1u << frac);
    return e ? std::ldexp(1.0f + part, static_cast<int>(e) - 15) : std::ldexp(part, -14);
}

float value(const GfxFormat::Part& p, const u8* px) {
    u64 v = 0;
    std::memcpy(&v, px + p.at / 8, std::min<size_t>(8, (p.at % 8u + p.bits + 7u) / 8u));
    v >>= p.at % 8;
    if (p.bits < 64) v &= (u64{1} << p.bits) - 1;
    const auto as_signed = [&] { return static_cast<i64>(v << (64 - p.bits)) >> (64 - p.bits); };
    switch (p.is) {
        case Is::kUnorm: return static_cast<float>(static_cast<double>(v) / static_cast<double>(p.bits < 64 ? (u64{1} << p.bits) - 1 : ~u64{0}));
        case Is::kSnorm: return static_cast<float>(std::max(-1.0, static_cast<double>(as_signed()) / static_cast<double>((u64{1} << (p.bits - 1)) - 1)));
        case Is::kUint: return static_cast<float>(v);
        case Is::kSint: return static_cast<float>(as_signed());
        case Is::kFloat:
            if (p.bits == 16) return half(static_cast<u32>(v));
            if (p.bits == 32) return std::bit_cast<float>(static_cast<u32>(v));
            return static_cast<float>(std::bit_cast<double>(v));
        case Is::kUfloat: return small_float(static_cast<u32>(v), p.bits);
    }
    return 0;
}

int blocks(int px) { return (px + 3) / 4; }

// Which of the picture's channels a part goes to, by its letter.
struct Channels {
    int count = 0;
    bool grey = false;  // one value for red, green and blue
};

Channels channels_of(const GfxFormat& f) {
    const auto has = [&](char c) { return std::ranges::any_of(f.parts, [&](const GfxFormat::Part& p) { return p.what == c; }); };
    if (has('D') || has('S')) return {1, false};
    if (has('L')) return {has('A') ? 4 : 1, has('A')};
    if (has('A')) return {has('R') || has('G') || has('B') ? 4 : 1, false};
    return {has('B') ? 3 : has('G') && has('R') ? 2 : 1, false};
}

// `most`: the longest side wanted, more than that left out pixel by pixel (0: all of it).
bool decode(const GfxFormat& f, std::string_view bytes, int w, int h, TextureData* out, std::string* why, u64 row, int most) {
    if (w <= 0 || h <= 0 || w > 1 << 16 || h > 1 << 16) return *why = "no picture is " + std::to_string(w) + " by " + std::to_string(h), false;
    const u64 tight = gfx_row_bytes(f, w);
    if (!row) row = tight;
    const u64 rows = static_cast<u64>(f.block ? blocks(h) : h);
    if (row < tight || row > bytes.size() || (rows - 1) * row + tight > bytes.size())
        return *why = "its bytes are cut short: " + std::to_string(bytes.size()) + " of " + std::to_string((rows - 1) * std::max(row, tight) + tight), false;
    int step = 1;
    while (most > 0 && std::max(w, h) / step > most) ++step;
    const int ow = (w + step - 1) / step, oh = (h + step - 1) / step;
    const Channels to = f.block ? Channels{f.block == 4 ? 1 : f.block == 5 ? 2 : f.block == 6 ? 3 : 4, false} : channels_of(f);
    out->w = ow, out->h = oh, out->channels = to.count;
    out->px.assign(static_cast<size_t>(ow) * static_cast<size_t>(oh) * static_cast<size_t>(to.count), 0.0f);
    const auto* const from = reinterpret_cast<const u8*>(bytes.data());
    float* px = out->px.data();
    const auto n = static_cast<size_t>(to.count);
    if (f.block) {
        std::vector<float> line(static_cast<size_t>(blocks(w)) * 16 * n);  // a row of blocks, as each lies
        int have = -1;
        for (int y = 0; y < oh; ++y) {
            const int sy = y * step;
            if (have != sy / 4) {
                have = sy / 4;
                const u8* b = from + static_cast<u64>(have) * row;
                int needed = -1;
                for (int x = 0; x < ow; ++x) {
                    const int at = x * step / 4;
                    if (at == needed) continue;
                    needed = at;
                    const u8* const src = b + at * f.bytes;
                    float* const dst = line.data() + static_cast<size_t>(at) * 16 * n;
                    if (f.block == 4) bcdec_bc4_float(src, dst, 4, f.is_signed);
                    else if (f.block == 5) bcdec_bc5_float(src, dst, 8, f.is_signed);
                    else if (f.block == 6) bcdec_bc6h_float(src, dst, 12, f.is_signed);
                    else {
                        u8 raw[64];
                        if (f.block == 1) bcdec_bc1(src, raw, 16);
                        else if (f.block == 2) bcdec_bc2(src, raw, 16);
                        else if (f.block == 3) bcdec_bc3(src, raw, 16);
                        else bcdec_bc7(src, raw, 16);
                        for (size_t i = 0; i < 64; ++i) dst[i] = f.opaque && i % 4 == 3 ? 1.0f : static_cast<float>(raw[i]) / 255.0f;
                    }
                }
            }
            for (int x = 0; x < ow; ++x, px += n) {
                const int sx = x * step;
                std::copy_n(line.data() + (static_cast<size_t>(sx / 4) * 16 + static_cast<size_t>(sy % 4 * 4 + sx % 4)) * n, n, px);
            }
        }
    } else {
        // Where each part goes.
        std::vector<std::pair<GfxFormat::Part, size_t>> parts;
        for (const GfxFormat::Part& p : f.parts) {
            size_t c = 0;
            if (n > 1) c = p.what == 'G' ? 1 : p.what == 'B' ? 2 : p.what == 'A' ? 3 : 0;
            else if (!parts.empty()) continue;
            parts.emplace_back(p, c);
        }
        for (int y = 0; y < oh; ++y) {
            const u8* const line = from + static_cast<u64>(y * step) * row;
            for (int x = 0; x < ow; ++x, px += n) {
                const u8* const at = line + static_cast<u64>(x * step) * static_cast<u64>(f.bytes);
                if (f.shared) {
                    u32 v = 0;
                    std::memcpy(&v, at, 4);
                    for (u32 c = 0; c < 3; ++c) px[c] = std::ldexp(static_cast<float>(v >> c * 9 & 511), static_cast<int>(v >> 27) - 24);
                    continue;
                }
                for (const auto& [p, c] : parts) px[c] = value(p, at);
                if (to.grey) px[1] = px[2] = px[0];
            }
        }
    }
    out->format = f.name;
    const auto is_float = [](Is i) { return i == Is::kFloat || i == Is::kUfloat; };
    out->encoded = f.block ? f.block != 6 : !f.parts.empty() && !is_float(f.parts[0].is);
    texture_stats(out);
    return true;
}

}  // namespace

bool gfx_format(std::string_view name, GfxFormat* out, std::string* why) {
    *out = {};
    if (name.starts_with("VK_FORMAT_")) name.remove_prefix(10);
    if (name.starts_with("DXGI_FORMAT_")) name.remove_prefix(12);
    std::string spelled(name);
    if (name.starts_with("GL_")) {
        name.remove_prefix(3);
        spelled = name;
        if (const std::string_view s = gl_spelled(name); !s.empty()) spelled = s;
        else if (!gl_plain(name, &spelled)) spelled = name;
    }
    out->name = name;
    const std::string_view s = spelled;
    const auto no = [&] { return *why = out->name + " pictures are not read here", false; };
    if (s.starts_with("BC") && s.size() > 2 && digit(s[2])) {
        out->block = s[2] - '0';
        if (out->block < 1 || out->block > 7) return no();
        out->bytes = out->block == 1 || out->block == 4 ? 8 : 16;
        out->opaque = s.starts_with("BC1_RGB_");
        out->is_signed = s.contains("SNORM") || s.contains("SFLOAT") || s.contains("SF16");
        return true;
    }
    if (s.starts_with("ASTC") || s.starts_with("ETC") || s.starts_with("EAC") || s.starts_with("PVRTC") || s.starts_with("COMPRESSED") || s.contains("_422_")) return no();
    // Its parts, "R8G8B8A8", over as many words as spell them.
    struct Spelled {
        char c;
        int bits;
        std::string_view word;
    };
    std::vector<Spelled> parts;
    std::string_view kind, first_kind;
    int pack = 0;
    bool each = false;  // (PACK16 with a number before it: each word of 16 bits on its own)
    const bool planes = s.contains("PLANE");
    for (size_t from = 0; from <= s.size();) {
        const size_t end = std::min(s.find('_', from), s.size());
        const std::string_view w = s.substr(from, end - from);
        from = end + 1;
        if (const size_t p = w.find("PACK"); p != std::string_view::npos) {
            each = p > 0;
            for (const char c : w.substr(p + 4))
                if (digit(c)) pack = pack * 10 + (c - '0');
            continue;
        }
        std::vector<Spelled> here;
        size_t i = 0;
        while (i < w.size() && std::string_view("RGBADSLXE").find(w[i]) != std::string_view::npos && i + 1 < w.size() && digit(w[i + 1])) {
            const char c = w[i++];
            int bits = 0;
            while (i < w.size() && digit(w[i]) && bits < 100) bits = bits * 10 + (w[i++] - '0');
            here.push_back({c, bits, {}});
        }
        if (i == w.size() && !here.empty()) {
            if (planes && !parts.empty()) continue;  // (the brightness alone: the first plane)
            parts.insert(parts.end(), here.begin(), here.end());
        } else if (w == "UNORM" || w == "SNORM" || w == "UINT" || w == "SINT" || w == "SFLOAT" || w == "UFLOAT" || w == "FLOAT" || w == "SRGB" || w == "TYPELESS" || w == "SHAREDEXP" || w == "USCALED" || w == "SSCALED") {
            for (Spelled& p : parts)
                if (p.word.empty()) p.word = w;
            if (first_kind.empty()) first_kind = w;
            kind = w;
        }
    }
    if (parts.empty() || kind.empty()) return no();
    if (first_kind == "SHAREDEXP" || s.starts_with("E5B9G9R9")) {
        out->bytes = 4;
        out->shared = true;
        for (const char c : {'R', 'G', 'B'}) out->parts.push_back({c, static_cast<u8>(9 * out->parts.size()), 9, Is::kUfloat});
        return true;
    }
    // Vulkan keeps a depth and a stencil apart, the depth first; Direct3D together.
    const bool apart = name.contains("_S8_UINT") && !name.contains("FLOAT_S8X24") && s.contains("SFLOAT");
    int total = 0;
    for (const Spelled& p : parts) {
        if (p.bits < 1 || p.bits > 64) return no();
        if (apart && p.c == 'S') break;
        const std::string_view w = p.word;
        Is is = Is::kUnorm;
        if (w == "SNORM") is = Is::kSnorm;
        else if (w == "UINT" || w == "USCALED") is = Is::kUint;
        else if (w == "SINT" || w == "SSCALED") is = Is::kSint;
        else if (w == "SFLOAT" || w == "UFLOAT" || w == "FLOAT") is = p.bits < 16 ? Is::kUfloat : Is::kFloat;
        else if (w == "TYPELESS") is = p.bits >= 16 && p.bits != 24 ? Is::kFloat : Is::kUnorm;
        if (is == Is::kFloat && p.bits != 16 && p.bits != 32 && p.bits != 64) return no();
        if (is == Is::kUfloat && p.bits != 10 && p.bits != 11) return no();
        if (is == Is::kSnorm && p.bits < 2) return no();
        int at = total;
        if (pack && each) at = total / pack * pack + pack - total % pack - p.bits;  // (the first is the highest, in its word)
        else if (pack) at = pack - total - p.bits;
        total += p.bits;
        if (at < 0 || at + p.bits > 256 || at % 8 + p.bits > 64) return no();
        if (p.c != 'X' && p.c != 'E') out->parts.push_back({p.c, static_cast<u8>(at), static_cast<u8>(p.bits), is});
    }
    if (out->parts.empty()) return no();
    if (!pack && total == 24 && parts[0].c == 'D') total = 32;  // (24 bits of depth in 32)
    if (parts[0].c == 'D' && s.contains("D16_UNORM_S8")) total = 16;
    if (s.contains("S8X24")) total = 64;
    out->bytes = (pack && !each ? pack : total) / 8;
    if (out->bytes < 1 || out->bytes > 32) return no();
    // A depth's own part first: it is the one shown.
    std::ranges::stable_sort(out->parts, {}, [](const GfxFormat::Part& p) { return p.what != 'D'; });
    return true;
}

bool gfx_format_gl(std::string_view format, std::string_view type, GfxFormat* out, std::string* why) {
    const std::string both = std::string(format) + " as " + std::string(type);
    if (format.starts_with("GL_")) format.remove_prefix(3);
    if (type.starts_with("GL_")) type.remove_prefix(3);
    const bool whole = format.ends_with("_INTEGER");
    if (whole) format.remove_suffix(8);
    std::string_view letters = format == "RED" ? "R" : format == "ALPHA" ? "A" : format == "LUMINANCE" ? "L" : format == "LUMINANCE_ALPHA" ? "LA" : format == "DEPTH_COMPONENT" ? "D" : format == "STENCIL_INDEX" ? "S" : format == "DEPTH_STENCIL" ? "DS" : format;
    if (letters != "R" && letters != "G" && letters != "B" && letters != "A" && letters != "RG" && letters != "RGB" && letters != "BGR" && letters != "RGBA" && letters != "BGRA" && letters != "L" && letters != "LA" && letters != "D" && letters != "S" && letters != "DS")
        return *why = both + " pictures are not read here", false;
    std::string s;
    const auto spell = [&](int bits, std::string_view kind) {
        for (const char c : letters) s += c + std::to_string(bits);
        s += "_" + std::string(kind);
    };
    // Bits of each part, from the highest; _REV from the lowest.
    const auto packed = [&](std::initializer_list<int> bits, int in, bool rev) {
        std::vector<std::string> p;
        size_t i = 0;
        for (const int b : bits) p.push_back((i < letters.size() ? letters[i] : 'X') + std::to_string(b)), ++i;
        if (rev) std::ranges::reverse(p);
        for (const std::string& one : p) s += one;
        s += std::string(whole ? "_UINT_PACK" : "_UNORM_PACK") + std::to_string(in);
    };
    if (type == "UNSIGNED_BYTE") spell(8, whole || letters == "S" ? "UINT" : "UNORM");
    else if (type == "BYTE") spell(8, whole ? "SINT" : "SNORM");
    else if (type == "UNSIGNED_SHORT") spell(16, whole ? "UINT" : "UNORM");
    else if (type == "SHORT") spell(16, whole ? "SINT" : "SNORM");
    else if (type == "UNSIGNED_INT") spell(32, whole ? "UINT" : "UNORM");
    else if (type == "INT") spell(32, whole ? "SINT" : "SNORM");
    else if (type == "HALF_FLOAT" || type == "HALF_FLOAT_OES") spell(16, "SFLOAT");
    else if (type == "FLOAT") spell(32, "SFLOAT");
    else if (type == "UNSIGNED_BYTE_3_3_2") packed({3, 3, 2}, 8, false);
    else if (type == "UNSIGNED_BYTE_2_3_3_REV") packed({3, 3, 2}, 8, true);
    else if (type == "UNSIGNED_SHORT_5_6_5") packed({5, 6, 5}, 16, false);
    else if (type == "UNSIGNED_SHORT_5_6_5_REV") packed({5, 6, 5}, 16, true);
    else if (type == "UNSIGNED_SHORT_4_4_4_4") packed({4, 4, 4, 4}, 16, false);
    else if (type == "UNSIGNED_SHORT_4_4_4_4_REV") packed({4, 4, 4, 4}, 16, true);
    else if (type == "UNSIGNED_SHORT_5_5_5_1") packed({5, 5, 5, 1}, 16, false);
    else if (type == "UNSIGNED_SHORT_1_5_5_5_REV") packed({5, 5, 5, 1}, 16, true);
    else if (type == "UNSIGNED_INT_8_8_8_8") packed({8, 8, 8, 8}, 32, false);
    else if (type == "UNSIGNED_INT_8_8_8_8_REV") packed({8, 8, 8, 8}, 32, true);
    else if (type == "UNSIGNED_INT_10_10_10_2") packed({10, 10, 10, 2}, 32, false);
    else if (type == "UNSIGNED_INT_2_10_10_10_REV") packed({10, 10, 10, 2}, 32, true);
    else if (type == "UNSIGNED_INT_10F_11F_11F_REV") s = "B10G11R11_UFLOAT_PACK32";
    else if (type == "UNSIGNED_INT_5_9_9_9_REV") s = "E5B9G9R9_UFLOAT_PACK32";
    else if (type == "UNSIGNED_INT_24_8") s = "D24S8_UNORM_PACK32";
    else if (type == "FLOAT_32_UNSIGNED_INT_24_8_REV") s = "D32X32_SFLOAT";
    if (s.empty() || !gfx_format(s, out, why)) return *why = both + " pictures are not read here", false;
    return true;
}

u64 gfx_row_bytes(const GfxFormat& f, int w) { return static_cast<u64>(f.block ? blocks(w) : w) * static_cast<u64>(f.bytes); }
u64 gfx_picture_bytes(const GfxFormat& f, int w, int h) { return gfx_row_bytes(f, w) * static_cast<u64>(f.block ? blocks(h) : h); }

bool gfx_decode(const GfxFormat& f, std::string_view bytes, int w, int h, TextureData* out, std::string* why, u64 row) { return decode(f, bytes, w, h, out, why, row, 0); }

namespace {

int at_level(u64 size, int level) { return static_cast<int>(std::max<u64>(1, std::min<u64>(size, 1 << 20) >> level)); }

bool bad_place(GfxPictureAt* at, std::string* why) {
    at->levels = std::clamp(at->levels, 1, 32);
    at->layers = std::max(at->layers, 1);
    if (at->level >= 0 && at->level < at->levels && at->layer >= 0 && at->layer < at->layers) return false;
    *why = "it has no such level or layer";
    return true;
}

// Vulkan: all levels of each layer in turn, each at a multiple of 4 bytes, or of a block.
bool vulkan_picture(const GfxValue& made, const GfxValue& held, GfxPictureAt* at, TextureData* out, std::string* why, int most) {
    const GfxValue* const info = made.kid("CreateInfo");
    const GfxValue* const bytes = held.kid("Contents");
    if (!info || !bytes) return *why = "the capture keeps no contents for it", false;
    GfxFormat f;
    at->levels = static_cast<int>(info->num("mipLevels", 1));
    const u64 deep = std::max<u64>(1, info->num("extent.depth", 1)), layers = std::max<u64>(1, info->num("arrayLayers", 1));
    at->layers = static_cast<int>(std::min<u64>(deep > 1 ? deep >> std::clamp(at->level, 0, 31) : layers, 1 << 16));
    if (bad_place(at, why) || !gfx_format(info->word("format"), &f, why)) return false;
    if (at->layer && deep == 1 && (info->word("format").contains("S8_UINT") || info->word("format").contains("PLANE"))) return *why = "only the first layer of a picture with a stencil or in planes is read here", false;
    const u64 even = f.block ? static_cast<u64>(f.bytes) : 4;
    u64 from = 0;
    for (u64 layer = 0; layer < (deep > 1 ? 1 : layers); ++layer)
        for (int m = 0; m < at->levels; ++m) {
            const int w = at_level(info->num("extent.width"), m), h = at_level(info->num("extent.height"), m), d = at_level(deep, m);
            const u64 one = gfx_picture_bytes(f, w, h);
            from = (from + even - 1) / even * even;
            if (m == at->level && (deep > 1 || layer == static_cast<u64>(at->layer))) {
                if (deep > 1) from += one * static_cast<u64>(at->layer);
                if (from >= bytes->bytes.size()) return *why = "its bytes are cut short", false;
                return decode(f, bytes->bytes.substr(from), w, h, out, why, 0, most);
            }
            from += one * static_cast<u64>(d);
        }
    return false;
}

// OpenGL: a list of its levels, a cube map's six faces apart.
bool gl_held(const GfxValue& held, GfxPictureAt* at, TextureData* out, std::string* why, int most) {
    const GfxValue* const s = held.kid("TextureState");
    std::vector<std::string_view> parts;
    for (const GfxValue& k : held.kids)
        if (k.name == "SubresourceContents") {
            if (k.kind == GfxValue::Kind::kBytes) parts.push_back(k.bytes);
            for (const GfxValue& one : k.kids) parts.push_back(one.bytes);
        }
    if (!s || parts.empty()) return *why = "the capture keeps no contents for it", false;
    const std::string type = s->word("type");
    const bool faces = type == "GL_TEXTURE_CUBE_MAP";
    at->levels = static_cast<int>(s->num("mips", 1));
    const u64 deep = std::max<u64>(1, s->num("depth", 1));
    at->layers = faces ? 6 : static_cast<int>(std::min<u64>(type == "GL_TEXTURE_3D" ? std::max<u64>(1, deep >> std::clamp(at->level, 0, 31)) : deep, 1 << 16));
    GfxFormat f;
    if (bad_place(at, why) || !gfx_format(s->word("internalformat"), &f, why)) return false;
    const size_t part = static_cast<size_t>(at->level) * (faces ? 6 : 1) + static_cast<size_t>(faces ? at->layer : 0);
    if (part >= parts.size()) return *why = "the capture keeps no contents for that level", false;
    const int w = at_level(s->num("width"), at->level), h = type == "GL_TEXTURE_1D_ARRAY" ? at_level(s->num("height"), 0) : at_level(s->num("height"), at->level);
    const u64 from = faces ? 0 : gfx_picture_bytes(f, w, h) * static_cast<u64>(at->layer);
    if (from >= parts[part].size()) return *why = "its bytes are cut short", false;
    return decode(f, parts[part].substr(from), w, h, out, why, 0, most);
}

// OpenGL: what the program gave it before the frame, each part where it was put.
bool gl_given(const GfxFrame& f, const GfxResource& r, GfxPictureAt* at, TextureData* out, std::string* why, int most) {
    struct Given {
        GfxValue v;
        std::string_view name;
        u32 call;
    };
    std::vector<Given> given;
    std::string inner, sees;
    u64 w = 0, h = 0, deep = 1;
    bool faces = false, volume = false;
    const u32 first = f.order.empty() ? ~0u : f.order[0];
    for (const u32 c : r.calls) {
        const std::string_view name = f.of->calls[c].name;
        if (c >= first || !name.contains("Tex") || !(name.contains("Image") || name.contains("Storage"))) continue;
        Given g{{}, name, c};
        std::string bad;
        if (!f.of->read(c, &g.v, &bad)) continue;
        if (g.v.word("target").contains("CUBE_MAP")) faces = true;
        if (g.v.word("target") == "GL_TEXTURE_3D") volume = true;
        const bool whole = !name.contains("SubImage");
        if (whole && g.v.num("level") == 0 && g.v.kid("internalformat")) {
            inner = g.v.word("internalformat");
            w = g.v.num("width"), h = std::max<u64>(1, g.v.num("height", 1)), deep = std::max<u64>(1, g.v.num("depth", 1));
        }
        at->levels = std::max({at->levels, static_cast<int>(std::min<u64>(32, g.v.num("levels", 1))), static_cast<int>(std::min<u64>(31, g.v.num("level")) + 1)});
        given.push_back(std::move(g));
    }
    if (!w || given.empty()) return *why = "the capture keeps no contents for it", false;
    at->layers = faces ? 6 : static_cast<int>(std::min<u64>(volume ? std::max<u64>(1, deep >> std::clamp(at->level, 0, 31)) : deep, 1 << 16));
    if (bad_place(at, why)) return false;
    static constexpr std::string_view kFaces[] = {"POSITIVE_X", "NEGATIVE_X", "POSITIVE_Y", "NEGATIVE_Y", "POSITIVE_Z", "NEGATIVE_Z"};
    const int lw = at_level(w, at->level), lh = at_level(h, at->level);
    if (static_cast<u64>(lw) * static_cast<u64>(lh) > 1u << 28) return *why = "no picture is " + std::to_string(lw) + " by " + std::to_string(lh), false;
    TextureData all;
    bool some = false;
    *why = "the program gave it nothing before the frame";
    for (const Given& g : given) {
        const GfxValue* const px = g.v.kid("pixels");
        if (g.v.num("level") != static_cast<u64>(at->level)) continue;
        if (g.v.num("UnpackBufBound")) *why = "its pixels came from a buffer (" + std::string(g.name) + ")";
        if (!px || px->bytes.empty()) continue;
        if (faces && !g.v.word("target").ends_with(kFaces[at->layer])) continue;
        const i64 z = static_cast<i64>(g.v.num("zoffset")), slice = faces ? 0 : at->layer - z;
        if (slice < 0 || slice >= static_cast<i64>(std::max<u64>(1, g.v.num("depth", 1)))) continue;
        GfxFormat pf;
        const std::string how = g.v.word("format");
        if (!(g.v.kid("type") ? gfx_format_gl(how, g.v.word("type"), &pf, why) : gfx_format(how.empty() ? g.v.word("internalformat") : how, &pf, why))) continue;
        const i64 gw = static_cast<i64>(std::min<u64>(g.v.num("width"), 1 << 16)), gh = static_cast<i64>(std::min<u64>(std::max<u64>(1, g.v.num("height", 1)), 1 << 16));
        const u64 from = gfx_picture_bytes(pf, static_cast<int>(gw), static_cast<int>(gh)) * static_cast<u64>(slice);
        const i64 x = static_cast<i64>(g.v.num("xoffset")), y = static_cast<i64>(g.v.num("yoffset"));
        if (from >= px->bytes.size() || x < 0 || y < 0 || x + gw > lw || y + gh > lh) continue;
        TextureData part;
        // (The whole of it at once is the usual case, and can be made smaller as it is read.)
        const bool whole = gw == lw && gh == lh;
        if (!decode(pf, px->bytes.substr(from), static_cast<int>(gw), static_cast<int>(gh), &part, why, 0, whole ? most : 0)) continue;
        at->from = "as " + std::string(g.name) + " gave it";
        some = true;
        if (whole) {
            all = std::move(part);
            continue;
        }
        if (all.px.empty()) {
            all.w = lw, all.h = lh, all.channels = part.channels, all.encoded = part.encoded, all.format = part.format;
            all.px.assign(static_cast<size_t>(lw) * static_cast<size_t>(lh) * static_cast<size_t>(part.channels), 0.0f);
        }
        if (all.channels != part.channels || all.w != lw) continue;
        for (i64 row = 0; row < gh; ++row)
            std::copy_n(part.px.data() + row * gw * part.channels, gw * part.channels, all.px.data() + ((y + row) * lw + x) * part.channels);
    }
    if (!some) return false;
    all.format = inner.starts_with("GL_") ? inner.substr(3) : inner;
    texture_stats(&all);
    *out = std::move(all);
    return true;
}

// Direct3D: each part of it apart with its row's length (11), or all in one with rows at 256 and parts at 512 bytes (12).
bool d3d_picture(const GfxValue& made, const GfxValue& held, GfxPictureAt* at, TextureData* out, std::string* why, int most) {
    const GfxValue* const d = made.kid("Descriptor") ? made.kid("Descriptor") : made.kid("pDesc") ? made.kid("pDesc") : made.kid("desc");
    if (!d || !d->kid("Format")) return *why = "the capture doesn't say what picture it is", false;
    GfxFormat f;
    const bool volume = d->word("Dimension").ends_with("TEXTURE3D") || d->kid("Depth");
    const u64 deep = std::max<u64>(1, d->num("Depth", d->num("ArraySize", d->num("DepthOrArraySize", 1))));
    at->levels = static_cast<int>(std::max<u64>(1, d->num("MipLevels", 1)));
    at->layers = static_cast<int>(std::min<u64>(volume ? std::max<u64>(1, deep >> std::clamp(at->level, 0, 31)) : deep, 1 << 16));
    if (bad_place(at, why) || !gfx_format(d->word("Format"), &f, why)) return false;
    const auto size = [&](int level) { return std::pair(at_level(d->num("Width"), level), at_level(d->num("Height", 1), level)); };
    const auto rows = [&](int h) { return static_cast<u64>(f.block ? blocks(h) : h); };
    const auto [w, h] = size(at->level);
    if (const GfxValue* const all = held.kid("ResourceContents")) {
        u64 from = 0;
        for (int layer = 0; layer < (volume ? 1 : at->layers); ++layer)
            for (int m = 0; m < at->levels; ++m) {
                const auto [lw, lh] = size(m);
                const u64 row = (gfx_row_bytes(f, lw) + 255) / 256 * 256;
                from = (from + 511) / 512 * 512;
                if (m == at->level && (volume || layer == at->layer)) {
                    if (volume) from += row * rows(lh) * static_cast<u64>(at->layer);
                    if (from >= all->bytes.size()) return *why = "its bytes are cut short", false;
                    return decode(f, all->bytes.substr(from), w, h, out, why, row, most);
                }
                from += row * rows(lh) * (volume ? static_cast<u64>(at_level(deep, m)) : 1);
            }
        return false;
    }
    std::vector<std::string_view> parts;
    std::vector<u64> row, slice;
    for (const GfxValue& k : held.kids) {
        if (k.name == "SubresourceContents" && k.kind == GfxValue::Kind::kBytes) parts.push_back(k.bytes);
        if (k.name == "RowPitch") row.push_back(k.u);
        if (k.name == "DepthPitch") slice.push_back(k.u);
    }
    const size_t part = static_cast<size_t>(at->level) + (volume ? 0 : static_cast<size_t>(at->layer) * static_cast<size_t>(at->levels));
    if (part >= parts.size()) return *why = "the capture keeps no contents for it", false;
    const u64 from = volume && part < slice.size() ? slice[part] * static_cast<u64>(at->layer) : 0;
    if (from >= parts[part].size()) return *why = "its bytes are cut short", false;
    return decode(f, parts[part].substr(from), w, h, out, why, part < row.size() ? row[part] : 0, most);
}

}  // namespace

bool gfx_picture(const GfxFrame& f, u64 resource, GfxPictureAt* at, TextureData* out, std::string* why, int most) {
    resource = gfx_image_of(f, resource);
    const auto it = f.resources.find(resource);
    if (it == f.resources.end()) return *why = "the capture doesn't have it", false;
    const GfxResource& r = it->second;
    GfxValue made, held;
    const auto read = [&](u32 call, GfxValue* v) { return call != ~0u && f.of->read(call, v, why); };
    const bool has = read(r.held, &held);
    at->from = "as the frame started";
    if (f.of->api == "OpenGL") {
        std::string no, also;
        if ((has && gl_held(held, at, out, &no, most)) || gl_given(f, r, at, out, &also, most)) {
            // Its first row is the lowest.
            const auto line = static_cast<std::ptrdiff_t>(out->w) * out->channels;
            for (int a = 0, b = out->h - 1; a < b; ++a, --b) std::swap_ranges(out->px.begin() + a * line, out->px.begin() + (a + 1) * line, out->px.begin() + b * line);
            return true;
        }
        *why = has && !also.contains("format") && no.contains("not read") ? no : also;
        return false;
    }
    if (r.made == ~0u || !read(r.made, &made)) return *why = "the capture doesn't say what picture it is", false;
    if (!has) return *why = "the capture keeps no contents for it: the frame fills it before it is read, or it is the window's", false;
    return f.of->api == "Vulkan" ? vulkan_picture(made, held, at, out, why, most) : d3d_picture(made, held, at, out, why, most);
}

}  // namespace blit
