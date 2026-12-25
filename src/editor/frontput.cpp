#include "frontput.hpp"

#include <algorithm>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;

std::string_view line_at(std::string_view text, size_t at, size_t* next) {
    const size_t nl = text.find('\n', at);
    *next = nl == kNone ? text.size() : nl + 1;
    return text.substr(at, *next - at);
}

// The key a line of front matter starts ("" none: a line under one, a comment).
std::string key_of(std::string_view line) {
    if (line.empty() || line[0] == ' ' || line[0] == '\t' || line[0] == '#' || line[0] == '-') return {};
    const size_t colon = line.find(':');
    return colon == kNone ? std::string() : str_lower(str_trim(line.substr(0, colon)));
}

}  // namespace

std::string_view front_lines(std::string_view text, size_t* body) {
    *body = 0;
    size_t at = 0;
    if (str_trim_right(line_at(text, 0, &at)) != "---" || !text.contains('\n')) return {};
    const size_t from = at;
    while (at < text.size()) {
        const size_t here = at;
        const std::string_view l = str_trim_right(line_at(text, at, &at));
        if (l == "---" || l == "...") return *body = at, text.substr(from, here - from);
        // (As notes read it: a rule with text under it is no front matter.)
        if (!l.empty() && l[0] != ' ' && l[0] != '\t' && l[0] != '#' && !l.starts_with("- ") && l != "-" && !l.contains(':')) return {};
    }
    return {};
}

std::string front_put(std::string_view text, std::string_view key, std::string_view lines) {
    size_t body = 0;
    const std::string_view front = front_lines(text, &body);
    const std::string name = str_lower(key);
    std::string out;
    bool put = lines.empty(), inside = false;
    for (size_t at = 0; at < front.size();) {
        const std::string_view line = line_at(front, at, &at);
        if (const std::string k = key_of(line); !k.empty()) {
            inside = k == name;
            if (inside && !put) out += lines, put = true;
        } else if (inside && !line.empty() && line[0] == '#') {
            inside = false;  // (a comment by the margin is not the key's)
        }
        if (!inside) out += line;
    }
    if (!put) out += lines;
    const std::string_view rest = text.substr(body);
    if (body == 0 && lines.empty()) return std::string(text);
    if (str_trim(out).empty()) return std::string(rest.substr(rest.starts_with('\n') ? 1 : 0));
    return "---\n" + out + "---\n" + (body == 0 && !rest.empty() ? "\n" : "") + std::string(rest);
}

std::string front_value(std::string_view v) {
    const bool plain = !v.empty() && v == str_trim(v) && std::string_view("-?:,[]{}#&*!|>'\"%@`").find(v[0]) == kNone && !v.contains(": ") && !v.contains(" #") && !v.ends_with(':') &&
                       v.find_first_of("\n\t\"\\,[]{}") == kNone;
    if (plain) return std::string(v);
    std::string out = "\"";
    for (const char c : v) {
        if (c == '"' || c == '\\') out += '\\';
        out += c == '\n' || c == '\t' ? ' ' : c;
    }
    return out + "\"";
}

}  // namespace blit
