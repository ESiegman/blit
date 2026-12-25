#include "npy.hpp"

#include <algorithm>
#include <bit>
#include <cstdlib>
#include <cstring>

namespace blit {

std::string npy_shape_text(const std::vector<u64>& shape) {
    std::string s = "(";
    for (size_t i = 0; i < shape.size(); ++i) s += (i ? ", " : "") + std::to_string(shape[i]);
    return s + (shape.size() == 1 ? ",)" : ")");
}

u64 NpyHeader::count() const {
    u64 n = 1;
    for (const u64 d : shape) n *= d;
    return n;
}

bool npy_header(std::string_view b, NpyHeader* out, std::string* why, NpyCheck check) {
    if (b.size() < 10 || std::memcmp(b.data(), "\x93NUMPY", 6) != 0) return *why = "not a NumPy array (.npy)", false;
    const int major = static_cast<u8>(b[6]);
    size_t hlen = 0, at = 0;
    if (major == 1) hlen = static_cast<u8>(b[8]) | static_cast<size_t>(static_cast<u8>(b[9])) << 8, at = 10;
    else if (b.size() >= 12) hlen = static_cast<u8>(b[8]) | static_cast<size_t>(static_cast<u8>(b[9])) << 8 | static_cast<size_t>(static_cast<u8>(b[10])) << 16 | static_cast<size_t>(static_cast<u8>(b[11])) << 24, at = 12;
    if (!at || at + hlen > b.size()) return *why = "the .npy's header is cut short", false;
    const std::string header(b.substr(at, hlen));
    // {'descr': '<f4', 'fortran_order': False, 'shape': (480, 640, 3), }
    auto value_of = [&](const char* key) -> std::string {
        const size_t k = header.find(key);
        if (k == std::string::npos) return {};
        size_t s = header.find(':', k);
        if (s == std::string::npos) return {};
        ++s;
        while (s < header.size() && header[s] == ' ') ++s;
        if (s >= header.size()) return {};
        if (header[s] == '\'') return header.substr(s + 1, header.find('\'', s + 1) - s - 1);
        if (header[s] == '(') return header.substr(s + 1, header.find(')', s) - s - 1);
        if (header[s] == '[') return "[";  // (a structured type: a list of fields)
        return header.substr(s, header.find_first_of(",}", s) - s);
    };
    NpyHeader h;
    h.descr = value_of("'descr'");
    if (h.descr == "[") return *why = "an array of named fields (a structured type), which is not read", false;
    h.fortran = value_of("'fortran_order'").starts_with("True");
    const std::string shape = value_of("'shape'");
    for (size_t s = 0; s < shape.size();) {
        while (s < shape.size() && (shape[s] == ' ' || shape[s] == ',')) ++s;
        if (s >= shape.size()) break;
        h.shape.push_back(std::strtoull(shape.c_str() + s, nullptr, 10));
        while (s < shape.size() && shape[s] != ',') ++s;
    }
    if (header.find("'shape'") == std::string::npos) return *why = "the .npy's header gives no shape", false;
    if (h.descr.size() < 2) return *why = "the .npy's header names no type", false;
    const char order = h.descr[0];
    h.kind = h.descr[1];
    h.size = static_cast<u32>(std::atoi(h.descr.c_str() + 2));
    const bool little = std::endian::native == std::endian::little;
    h.swap = (order == '>' && little) || (order == '<' && !little);
    if (h.kind == 'U') h.size *= 4;  // (UCS-4: a character's four bytes)
    if (check != NpyCheck::kAnyType || !h.size) {
        const auto sized = [&](std::initializer_list<u32> sizes) { return std::ranges::find(sizes, h.size) != sizes.end(); };
        const bool number = h.kind == 'f' || h.kind == 'i' || h.kind == 'u' || h.kind == 'b' || h.kind == 'c', text = h.kind == 'U' || h.kind == 'S';
        if (!number && !text) return *why = "an array of " + h.descr + " (Python objects, dates or another type that is not read)", false;
        if (h.kind == 'f' ? !sized({2, 4, 8}) : h.kind == 'b' ? h.size != 1 : h.kind == 'c' ? !sized({8, 16}) : text ? !h.size : !sized({1, 2, 4, 8}))
            return *why = "an array of " + h.descr + ", which is not read", false;
    }
    h.data_at = at + hlen;
    // (A size of 0 aside, which makes the array empty whatever the others
    // are: its strides are still products of them.)
    u64 most = h.size;
    for (const u64 d : h.shape)
        if (d && __builtin_mul_overflow(most, d, &most)) return *why = "an array of shape " + h.shape_text() + ": more than a file can hold", false;
    const u64 n = h.count();
    if (check != NpyCheck::kHeader && n && (b.size() - h.data_at) / h.size < n) return *why = "the .npy is cut short: " + std::to_string(b.size() - h.data_at) + " bytes for " + std::to_string(n) + " values", false;
    *out = std::move(h);
    return true;
}

std::string npy_descr(char kind, u32 size, bool swap) {
    const bool little = (std::endian::native == std::endian::little) != swap;
    return std::string(size == 1 ? "|" : little ? "<" : ">") + kind + std::to_string(size);
}

std::string npy_write(std::string_view descr, const std::vector<u64>& shape, std::string_view values) {
    std::string head = "{'descr': '" + std::string(descr) + "', 'fortran_order': False, 'shape': " + npy_shape_text(shape) + ", }";
    head.append(63 - (10 + head.size()) % 64, ' ');  // (to a multiple of 64 with its 10 bytes before it, a newline last)
    head += '\n';
    std::string out("\x93NUMPY\x01\x00", 8);
    out.reserve(10 + head.size() + values.size());
    out += static_cast<char>(head.size() & 0xff);
    out += static_cast<char>(head.size() >> 8);
    out += head;
    out += values;
    return out;
}

std::string npy_write(const std::vector<u64>& shape, const std::vector<float>& values) {
    return npy_write(npy_descr('f', 4), shape, {reinterpret_cast<const char*>(values.data()), values.size() * sizeof(float)});
}

}  // namespace blit
