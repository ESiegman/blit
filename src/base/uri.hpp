#pragma once
// Addresses: %XX written and read, a file's path as a file:// address and
// back, and a web address found where it is written in a text. The first few
// are whole here, with no .cpp: the agent uses them, which links none of base's.
#include <string>
#include <string_view>

namespace blit {

// What an address may have in a name as it is, beside letters and digits
// (RFC 3986's unreserved); and in a path, whose parts a / divides.
inline constexpr std::string_view kUriName = "-._~";
inline constexpr std::string_view kUriPath = "-._~/";

namespace uri_detail {
inline int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
inline void put(std::string* out, char c) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    const auto u = static_cast<unsigned char>(c);
    *out += {'%', kHex[u >> 4], kHex[u & 15]};
}
}  // namespace uri_detail

// Every byte but ASCII letters, digits and those of `keep` as %XX. (wide: a
// byte past ASCII is left as it is too, for a link that is also read as text.)
inline std::string percent_encoded(std::string_view s, std::string_view keep = kUriName, bool wide = false) {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || keep.find(c) != std::string_view::npos || (wide && static_cast<unsigned char>(c) >= 0x80)) out += c;
        else uri_detail::put(&out, c);
    }
    return out;
}

// Only the bytes of `these` as %XX, with % itself and what is no character
// to see (a line's end): for a place where the rest may stand as it is.
inline std::string percent_escaped(std::string_view s, std::string_view these) {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        if (c == '%' || static_cast<unsigned char>(c) < 0x20 || c == 0x7F || these.find(c) != std::string_view::npos) uri_detail::put(&out, c);
        else out += c;
    }
    return out;
}

// %XX read back; a % with no two hex digits after it is only a %.
inline std::string percent_decoded(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && uri_detail::hex(s[i + 1]) >= 0 && uri_detail::hex(s[i + 2]) >= 0) {
            out += static_cast<char>(uri_detail::hex(s[i + 1]) * 16 + uri_detail::hex(s[i + 2]));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

// A whole path as an address: "/a b/c" is "file:///a%20b/c".
inline std::string file_uri(std::string_view path) { return "file://" + percent_encoded(path, kUriPath); }
// And back, whatever machine it names ("file://localhost/a%20b"); "" when it is not a file://.
inline std::string file_uri_path(std::string_view uri) {
    if (!uri.starts_with("file://")) return {};
    uri.remove_prefix(7);
    const size_t root = uri.find('/');
    return root == std::string_view::npos ? std::string() : percent_decoded(uri.substr(root));
}

// ---- an address written out in a text

// The address that starts at text[at], or nothing: a web page's or a file's
// (https://, http://, file://), or one written without that (www.). It ends at a blank, a
// quote or a bracket that is not its own, and without the full stop or comma
// of the sentence around it: "(see https://a.b/c_(d).)" has "https://a.b/c_(d)".
std::string_view web_uri_at(std::string_view text, size_t at);
// The address that text[at] is in (or just after), or nothing. (Not a www. one.)
std::string_view web_uri_over(std::string_view text, size_t at);
// A word without the sentence's marks at its end and the brackets around it.
std::string_view uri_trimmed(std::string_view word);
// Where the ( at text[open] is closed, past the pairs in between: the end of
// a Markdown link's address (npos: it is not).
size_t link_close(std::string_view text, size_t open);

}  // namespace blit
