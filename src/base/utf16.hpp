#pragma once
// UTF-16 text read into UTF-8: a file with a BOM of it, whole (for a
// search, which goes by UTF-8), and the units alone (encoding.cpp's).
#include <string>
#include <string_view>
#include <utility>

#include "utf8.hpp"

namespace blit {

inline bool utf16_bom(std::string_view s) { return s.starts_with("\xFF\xFE") || s.starts_with("\xFE\xFF"); }

// UTF-16's units (no BOM) as UTF-8, added to out; false if they are none
// (an odd number of bytes, half of a pair of surrogates).
inline bool utf16_decode(std::string_view bytes, bool le, std::string* out) {
    if (bytes.size() % 2) return false;
    out->reserve(out->size() + bytes.size() / 2 * 3 / 2);
    auto unit = [&](size_t i) {
        const u32 a = static_cast<u8>(bytes[i]), b = static_cast<u8>(bytes[i + 1]);
        return le ? a | b << 8 : a << 8 | b;
    };
    for (size_t i = 0; i < bytes.size(); i += 2) {
        u32 u = unit(i);
        if (u >= 0xD800 && u < 0xDC00) {
            if (i + 3 >= bytes.size()) return false;
            const u32 lo = unit(i + 2);
            if (lo < 0xDC00 || lo >= 0xE000) return false;
            u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
            i += 2;
        } else if (u >= 0xDC00 && u < 0xE000) {
            return false;
        }
        append_utf8(out, u);
    }
    return true;
}

// A file's bytes, if a BOM says they are UTF-16: made UTF-8, the BOM gone.
// False, and as they were, if they are not.
inline bool utf16_to_utf8(std::string* bytes) {
    if (!utf16_bom(*bytes)) return false;
    std::string out;
    if (!utf16_decode(std::string_view(*bytes).substr(2), bytes->starts_with("\xFF\xFE"), &out)) return false;
    *bytes = std::move(out);
    return true;
}

}  // namespace blit
