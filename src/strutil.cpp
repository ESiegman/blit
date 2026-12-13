#include "strutil.hpp"

#include <cstdio>

namespace blit {

std::string_view str_trim_left(std::string_view s, std::string_view set) {
    const size_t a = s.find_first_not_of(set);
    return a == std::string_view::npos ? std::string_view() : s.substr(a);
}

std::string_view str_trim_right(std::string_view s, std::string_view set) {
    const size_t b = s.find_last_not_of(set);
    return b == std::string_view::npos ? std::string_view() : s.substr(0, b + 1);
}

std::string_view str_trim(std::string_view s, std::string_view set) { return str_trim_right(str_trim_left(s, set), set); }

std::vector<std::string_view> str_split(std::string_view s, char sep) {
    std::vector<std::string_view> out;
    for (size_t at = 0;;) {
        const size_t end = s.find(sep, at);
        out.push_back(s.substr(at, end == std::string_view::npos ? std::string_view::npos : end - at));
        if (end == std::string_view::npos) return out;
        at = end + 1;
    }
}

std::string str_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::string_view path_base(std::string_view path) {
    const size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

std::string_view path_dir(std::string_view path) {
    const size_t slash = path.rfind('/');
    if (slash == std::string_view::npos) return {};
    return slash == 0 ? path.substr(0, 1) : path.substr(0, slash);
}

std::string hex_u64(u64 v, int digits) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "0x%0*llx", digits, static_cast<unsigned long long>(v));
    return buf;
}

}  // namespace blit
