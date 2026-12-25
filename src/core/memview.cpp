#include "memview.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <format>

namespace blit {

std::string MemShape::type() const { return std::string(1, kind) + std::to_string(size * 8); }

bool mem_shape(std::string_view spec, MemShape* out, std::string* why) {
    while (!spec.empty() && spec.front() == ' ') spec.remove_prefix(1);
    while (!spec.empty() && spec.back() == ' ') spec.remove_suffix(1);
    const size_t sp = spec.find(' ');
    const std::string_view type = spec.substr(0, sp), dims = sp == std::string_view::npos ? std::string_view{} : spec.substr(sp + 1);
    MemShape s;
    struct Name {
        std::string_view name;
        char kind;
        u32 size;
    };
    static constexpr Name kNames[] = {{"i8", 'i', 1},  {"u8", 'u', 1},  {"i16", 'i', 2}, {"u16", 'u', 2},   {"i32", 'i', 4},   {"u32", 'u', 4},   {"i64", 'i', 8},
                                      {"u64", 'u', 8}, {"f32", 'f', 4}, {"f64", 'f', 8}, {"char", 'i', 1}, {"uchar", 'u', 1}, {"short", 'i', 2}, {"int", 'i', 4},
                                      {"float", 'f', 4}, {"double", 'f', 8}, {"byte", 'u', 1}};
    bool known = false;
    for (const Name& n : kNames)
        if (type == n.name) s.kind = n.kind, s.size = n.size, known = true;
    if (!known) return *why = "a type first: i8 u8 i16 u16 i32 u32 i64 u64 f32 f64", false;
    u32 n[3] = {16, 1, 1};
    int k = 0;
    for (size_t at = 0; at < dims.size() && k < 3;) {
        while (at < dims.size() && (dims[at] == ' ' || dims[at] == 'x' || dims[at] == 'X' || dims[at] == '*')) ++at;
        if (at >= dims.size()) break;
        char* end = nullptr;
        const std::string rest(dims.substr(at));
        const unsigned long v = std::strtoul(rest.c_str(), &end, 10);
        if (end == rest.c_str() || v == 0 || v > (1u << 20)) return *why = "the shape as width x height x channels: 640x480x3", false;
        n[k++] = static_cast<u32>(v);
        at += static_cast<size_t>(end - rest.c_str());
    }
    s.w = n[0], s.h = k > 1 ? n[1] : 1, s.c = k > 2 ? n[2] : 1;
    if (s.c > 4 && k > 2) return *why = "at most 4 channels", false;
    if (s.bytes() > (256ull << 20)) return *why = "more than 256 MB of it", false;
    *out = s;
    return true;
}

std::string mem_value(const MemShape& s, const u8* p, bool exact) {
    u64 raw = 0;
    for (u32 i = 0; i < s.size; ++i) raw |= static_cast<u64>(p[i]) << (8 * i);  // (little-endian)
    if (s.kind == 'f') {
        double v;
        float f = 0;
        if (s.size == 4) {
            const u32 r = static_cast<u32>(raw);
            std::memcpy(&f, &r, 4);
            v = f;
        } else {
            std::memcpy(&v, &raw, 8);
        }
        if (std::isnan(v)) return "nan";
        if (std::isinf(v)) return v < 0 ? "-inf" : "inf";
        if (exact) return s.size == 4 ? std::format("{}", f) : std::format("{}", v);
        return std::format("{:g}", v);
    }
    if (s.kind == 'i') {
        const u32 bits = s.size * 8;
        const i64 v = bits == 64 ? static_cast<i64>(raw) : static_cast<i64>(raw << (64 - bits)) >> (64 - bits);
        return std::to_string(v);
    }
    return std::to_string(raw);
}

std::string mem_npy(const MemShape& s, std::string_view bytes) {
    const std::string descr = s.size == 1 ? std::string("|") + s.kind + "1" : std::string("<") + s.kind + std::to_string(s.size);
    std::string shape = "(" + std::to_string(s.h) + ", " + std::to_string(s.w) + (s.c > 1 ? ", " + std::to_string(s.c) : std::string()) + ")";
    std::string head = "{'descr': '" + descr + "', 'fortran_order': False, 'shape': " + shape + ", }";
    // (The header padded with spaces to a multiple of 64 with its 10 bytes before it, a newline last.)
    while ((10 + head.size() + 1) % 64) head += ' ';
    head += '\n';
    std::string out("\x93NUMPY\x01\x00", 8);
    out += static_cast<char>(head.size() & 0xFF);
    out += static_cast<char>(head.size() >> 8);
    out += head;
    out.append(bytes.substr(0, s.bytes()));
    out.resize(10 + head.size() + s.bytes(), '\0');
    return out;
}

std::string mem_tsv(const MemShape& s, std::string_view bytes, u64 addr) {
    std::string out = "Address";
    for (u32 x = 0; x < s.w; ++x)
        for (u32 ch = 0; ch < s.c; ++ch) out += "\t" + std::to_string(x) + (s.c > 1 ? std::string(1, "rgba"[ch]) : std::string());
    out += '\n';
    const u64 row = static_cast<u64>(s.w) * s.c * s.size;
    for (u32 y = 0; y < s.h; ++y) {
        out += std::format("{:#x}", addr + y * row);
        for (u64 k = 0; k < static_cast<u64>(s.w) * s.c; ++k) {
            const u64 at = y * row + k * s.size;
            out += '\t';
            if (at + s.size <= bytes.size()) out += mem_value(s, reinterpret_cast<const u8*>(bytes.data() + at), true);
        }
        out += '\n';
    }
    return out;
}

}  // namespace blit
