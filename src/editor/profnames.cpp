#include "profnames.hpp"

#include "framename.hpp"

namespace blit {

std::string prof_short_name(std::string_view whole) {
    if (whole.find('/') != std::string_view::npos || whole.find(": ") != std::string_view::npos) return std::string(whole);  // (a path, a build's step: whole)
    if (whole.starts_with('[') && whole.ends_with(']')) return std::string(whole);  // (perf's name for where it is, "[libc.so.6]": whole, its dots not a scope's)
    std::string s(whole);
    for (size_t at = s.find("[abi:"); at != std::string::npos; at = s.find("[abi:", at)) {
        const size_t end = s.find(']', at);
        if (end == std::string::npos) break;
        s.erase(at, end + 1 - at);
    }
    std::string_view name = s;
    int depth = 0;
    size_t op = std::string_view::npos;  // (where the name's own "operator<<", "operator()" starts)
    for (size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (const size_t marks = depth == 0 ? operator_marks(name, i) : 0) {  // (an operator's own brackets)
            op = i - 8;
            i += marks - 1;
        } else if (c == '<') ++depth;
        else if (c == '>' && depth > 0) --depth;
        else if (c == '(' && depth == 0 && i > 0) {
            name = name.substr(0, i);
            break;
        }
    }
    // (The last scope's name in front of a place in it: without its template arguments.)
    auto scope_before = [](std::string_view in) {
        int d = 0;
        size_t end = in.size();
        for (size_t i = in.size(); i-- > 0;) {
            const char c = in[i];
            if (c == '>') {
                if (d++ == 0) end = i;
            } else if (c == '<' && d > 0) {
                if (--d == 0) end = i;
            } else if (d == 0 && ((c == ':' && i > 0 && in[i - 1] == ':') || c == '.' || (c == ' ' && !in.substr(i).starts_with(" namespace)")))) return std::string(in.substr(i + 1, end - i - 1));
        }
        return std::string(in.substr(0, end));
    };
    if (op != std::string_view::npos) return (name.substr(0, op).ends_with("::") ? scope_before(name.substr(0, op - 2)) + "::" : std::string()) + std::string(name.substr(op));
    depth = 0;
    for (size_t i = name.size(); i-- > 0;) {
        const char c = name[i];
        if (c == '>') ++depth;
        else if (c == '<' && depth > 0) --depth;
        else if (depth == 0 && ((c == ':' && i > 0 && name[i - 1] == ':') || c == '.')) {
            const std::string_view last = name.substr(i + 1);
            if (last.starts_with("operator") && c == ':' && i > 1) return scope_before(name.substr(0, i - 1)) + "::" + std::string(last);
            return std::string(last);
        }
    }
    return std::string(name);
}

std::string prof_tidy_name(std::string_view whole) {
    std::string s(whole);
    for (size_t at = s.find("[abi:"); at != std::string::npos; at = s.find("[abi:", at)) {
        const size_t end = s.find(']', at);
        if (end == std::string::npos) break;
        s.erase(at, end + 1 - at);
    }
    for (size_t at = s.find("::__1::"); at != std::string::npos; at = s.find("::__1::", at)) s.erase(at, 5);
    for (size_t at = s.find(", std::allocator<"); at != std::string::npos; at = s.find(", std::allocator<", at)) {
        // (", std::allocator<T>" of a container of T: the default, said by nothing)
        size_t end = at + 17;
        int depth = 1;
        for (; end < s.size() && depth; ++end) depth += s[end] == '<' ? 1 : s[end] == '>' ? -1 : 0;
        if (depth) break;
        s.erase(at, end - at);
    }
    return s;
}

std::string prof_bare_name(std::string_view name) {
    std::string s(prof_short_name(name));
    size_t lt = s.find('<', 1);
    if (const size_t marks = lt == std::string::npos ? 0 : operator_marks(s, lt)) lt = s.find('<', lt + marks);
    if (lt != std::string::npos) s.resize(lt);
    while (s.ends_with(' ')) s.pop_back();  // ("operator<< <int>")
    return s;
}

}  // namespace blit
