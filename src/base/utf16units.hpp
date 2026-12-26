#pragma once
// Columns of UTF-8 text in UTF-16's units, as DAP and the language servers
// count them.
#include <string_view>

#include "utf8.hpp"

namespace blit {

// How many s has, and how many bytes its first `units` take (never half of
// a character, nor more than it has).
inline size_t utf16_units(std::string_view s) {
    size_t n = 0;
    for (const char c : s) n += static_cast<size_t>(!is_cont(static_cast<u8>(c))) + static_cast<size_t>(static_cast<u8>(c) >= 0xF0);
    return n;
}
inline size_t utf16_bytes(std::string_view s, size_t units) {
    size_t i = 0;
    for (size_t n = 0; i < s.size(); ++i) {
        const u8 c = static_cast<u8>(s[i]);
        if (is_cont(c)) continue;
        n += c >= 0xF0 ? 2 : 1;
        if (n > units) break;
    }
    return i;
}

}  // namespace blit
