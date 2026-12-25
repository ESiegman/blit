#include "hexfind.hpp"

#include <algorithm>
#include <cstring>

namespace blit {

namespace {

int digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

}  // namespace

bool hex_pattern_parse(std::string_view s, HexPattern* out, std::string* why) {
    *out = {};
    const auto put = [&](char byte, bool any) { out->bytes += byte, out->any += any ? '\1' : '\0'; };
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == ' ' || c == '\t' || c == ',') {
            ++i;
        } else if (c == '"' || c == '\'') {
            const size_t end = s.find(c, i + 1);
            if (end == std::string_view::npos) return *why = "the text has no closing quote", false;
            for (const char t : s.substr(i + 1, end - i - 1)) put(t, false);
            i = end + 1;
        } else if ((c == '0' || c == '\\') && i + 1 < s.size() && (s[i + 1] == 'x' || s[i + 1] == 'X')) {
            i += 2;
            if (i >= s.size() || digit(s[i]) < 0) return *why = "0x with no digits after it", false;
        } else if (c == '?') {
            if (i + 1 >= s.size() || s[i + 1] != '?') return *why = "any byte is ??, two of them", false;
            put(0, true), i += 2;
        } else if (digit(c) >= 0) {
            size_t end = i;
            while (end < s.size() && digit(s[end]) >= 0) ++end;
            if ((end - i) % 2) return *why = "a byte is two hex digits: \"" + std::string(s.substr(i, end - i)) + "\" has " + std::to_string(end - i), false;
            for (; i < end; i += 2) put(static_cast<char>(digit(s[i]) * 16 + digit(s[i + 1])), false);
        } else {
            size_t n = 1;
            while (i + n < s.size() && (static_cast<u8>(s[i + n]) & 0xC0) == 0x80) ++n;  // (a character whole)
            return *why = "\"" + std::string(s.substr(i, n)) + "\" is no hex digit (text goes in quotes)", false;
        }
    }
    if (out->any.find('\0') == std::string::npos) return *why = out->bytes.empty() ? "no bytes given" : "every byte of it is ??", false;
    return true;
}

u64 hex_pattern_find(std::string_view in, const HexPattern& p, u64 from, bool back) {
    const size_t n = p.bytes.size();
    if (!n || in.size() < n) return ~0ull;
    const size_t last = in.size() - n, known = p.any.find('\0');
    const auto here = [&](size_t at) {
        for (size_t k = known; k < n; ++k)
            if (!p.any[k] && in[at + k] != p.bytes[k]) return false;
        return true;
    };
    if (back) {
        for (size_t at = static_cast<size_t>(std::min<u64>(from, last)) + 1; at-- > 0;)
            if (here(at)) return at;
        return ~0ull;
    }
    for (u64 at = from; at <= last; ++at) {
        const void* const hit = std::memchr(in.data() + at + known, static_cast<u8>(p.bytes[known]), last - at + 1);
        if (!hit) return ~0ull;
        at = static_cast<u64>(static_cast<const char*>(hit) - in.data()) - known;
        if (here(at)) return at;
    }
    return ~0ull;
}

u64 hex_pattern_next(std::string_view in, const HexPattern& p, u64 at, bool back, bool* around) {
    *around = false;
    u64 found = back ? at ? hex_pattern_find(in, p, at - 1, true) : ~0ull : hex_pattern_find(in, p, at + 1);
    if (found != ~0ull) return found;
    *around = true;
    return hex_pattern_find(in, p, back ? ~0ull : 0, back);
}

}  // namespace blit
