#include "shell.hpp"

namespace blit {

std::string sh_quote_inside(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    return out;
}

std::string sh_quote(std::string_view s) { return "'" + sh_quote_inside(s) + "'"; }

std::string sh_word(std::string_view s, std::string_view also_plain) {
    bool plain = !s.empty();
    for (const char c : s)
        plain = plain && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == '/' || c == ':' ||
                          (c != '\0' && also_plain.find(c) != std::string_view::npos));
    return plain ? std::string(s) : sh_quote(s);
}

std::string sh_join(std::span<const std::string> words, std::string_view also_plain) {
    std::string out;
    for (const std::string& w : words) {
        if (!out.empty()) out += ' ';
        out += sh_word(w, also_plain);
    }
    return out;
}

}  // namespace blit
