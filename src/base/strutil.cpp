#include "strutil.hpp"

#include <algorithm>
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

std::vector<std::string_view> str_lines(std::string_view s, bool keep_cr) {
    std::vector<std::string_view> out = str_whole_lines(s);
    for (std::string_view& l : out) {
        if (l.ends_with('\n')) l.remove_suffix(1);
        if (!keep_cr && l.ends_with('\r')) l.remove_suffix(1);
    }
    return out;
}

std::vector<std::string_view> str_whole_lines(std::string_view s) {
    std::vector<std::string_view> out;
    for (size_t at = 0; at < s.size();) {
        const size_t nl = s.find('\n', at);
        const size_t end = nl == std::string_view::npos ? s.size() : nl + 1;
        out.push_back(s.substr(at, end - at));
        at = end;
    }
    return out;
}

std::vector<std::string_view> str_words(std::string_view s, std::string_view set) {
    std::vector<std::string_view> out;
    for (size_t at = 0; (at = s.find_first_not_of(set, at)) != std::string_view::npos;) {
        const size_t end = std::min(s.find_first_of(set, at), s.size());
        out.push_back(s.substr(at, end - at));
        at = end;
    }
    return out;
}

std::vector<std::string> str_owned(const std::vector<std::string_view>& parts) { return {parts.begin(), parts.end()}; }

std::string str_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::string str_upper(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    return out;
}

bool wild_match(std::string_view pattern, std::string_view s, bool any_case) {
    const auto low = [&](char c) { return any_case && c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    // (star: the last * read; what follows it is tried further on in s each time it fails.)
    size_t p = 0, i = 0, star = std::string_view::npos, back = 0;
    while (i < s.size()) {
        if (p < pattern.size() && pattern[p] == '*') star = p++, back = i;
        else if (p < pattern.size() && (pattern[p] == '?' || low(pattern[p]) == low(s[i]))) ++p, ++i;
        else if (star != std::string_view::npos) p = star + 1, i = ++back;
        else return false;
    }
    return pattern.find_first_not_of('*', p) == std::string_view::npos;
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
