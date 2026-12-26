#include "strutil.hpp"
#include "utf8.hpp"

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

bool digit_separator(std::string_view s, size_t at) {
    const auto word = [](char c) { return (c >= '0' && c <= '9') || ((c | 0x20) >= 'a' && (c | 0x20) <= 'z') || c == '_'; };
    if (at == 0 || at + 1 >= s.size() || !word(s[at - 1]) || !word(s[at + 1])) return false;
    size_t b = at;  // (where the number would start: past its own separators and points, not u8'a' or L'a')
    while (b > 0 && (word(s[b - 1]) || ((s[b - 1] == '\'' || s[b - 1] == '.') && b > 1 && word(s[b - 2])))) --b;
    return s[b] >= '0' && s[b] <= '9';
}

std::vector<std::string> str_owned(const std::vector<std::string_view>& parts) { return {parts.begin(), parts.end()}; }

std::string str_lower(std::string_view s) {
    std::string out(s);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::string str_sentence(std::string_view name) {
    std::string out = str_lower(name);
    for (char& c : out)
        if (c == '-' || c == '_') c = ' ';
    if (!out.empty() && out[0] >= 'a' && out[0] <= 'z') out[0] = static_cast<char>(out[0] - 'a' + 'A');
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

std::string path_join(std::string_view dir, std::string_view name) {
    std::string out(dir);
    if (!dir.ends_with('/')) out += '/';
    return out += name;
}

std::string_view path_below(std::string_view path, std::string_view dir) {
    if (dir.empty() || !path.starts_with(dir)) return {};
    if (dir.back() == '/') return path.substr(dir.size());
    return path.size() > dir.size() && path[dir.size()] == '/' ? path.substr(dir.size() + 1) : std::string_view();
}

bool path_within(std::string_view path, std::string_view dir) { return !path_below(path, dir).empty(); }

namespace {
// How much of `s`, wider than a line, goes on this one: whole characters (at
// least one past `from`, where its last word starts), to a slash of that
// word's if that leaves the line at least half full. 0: none of the word fits.
size_t wrap_cut(std::string_view s, size_t from, const std::function<bool(std::string_view)>& fits) {
    constexpr size_t kLongest = 2048;  // (bytes looked at: no line is so long)
    std::vector<size_t> ends;          // where each character ends, a mark on one with it
    Joiner joined;
    for (size_t at = 0; at < s.size() && at < kLongest;) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at);
        const bool goes_on = joined.extends(d.cp) && !ends.empty();
        at += d.len;
        if (goes_on) ends.back() = at;
        else ends.push_back(at);
    }
    const auto first = std::ranges::upper_bound(ends, from);
    const auto past = std::partition_point(first, ends.end(), [&](size_t end) { return fits(s.substr(0, end)); });
    if (past == first) return from || first == ends.end() ? 0 : *first;
    const size_t cut = *(past - 1), slash = s.substr(0, cut).rfind('/');
    return slash != std::string_view::npos && slash >= from && slash + 1 >= cut / 2 ? slash + 1 : cut;
}
}  // namespace

bool str_wrap(std::string_view line, size_t most, const std::function<bool(std::string_view)>& fits, std::vector<std::string>* out) {
    std::string cur;
    const auto put = [&](std::string_view s) {
        if (out->size() >= most) return false;
        out->emplace_back(s);
        return true;
    };
    for (const std::string_view word : str_split(line, ' ')) {
        const size_t from = cur.empty() ? 0 : cur.size() + 1;
        std::string with = cur.empty() ? std::string(word) : cur + " " + std::string(word);
        if (fits(with)) {
            cur = std::move(with);
            continue;
        }
        if (fits(word)) {
            if (!cur.empty() && !put(cur)) return false;
            cur = word;
            continue;
        }
        std::string_view rest = with;
        for (size_t start = from; !rest.empty() && !fits(rest); start = 0) {
            const size_t cut = wrap_cut(rest, start, fits);
            if (!put(cut ? rest.substr(0, cut) : std::string_view(cur))) return false;
            rest.remove_prefix(cut ? cut : start);
        }
        cur = std::string(rest);
    }
    return put(cur);
}

std::string hex_u64(u64 v, int digits) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "0x%0*llx", digits, static_cast<unsigned long long>(v));
    return buf;
}

}  // namespace blit
