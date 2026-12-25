#include "profnames.hpp"

#include <algorithm>
#include <cctype>
#include <regex>

namespace blit {

namespace {

// Where a name's "operator" starts (a word of its own), or npos.
size_t operator_at(std::string_view s) {
    constexpr std::string_view kWord = "operator";
    const auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    for (size_t at = s.find(kWord); at != std::string_view::npos; at = s.find(kWord, at + 1))
        if ((at == 0 || !word(s[at - 1])) && (at + kWord.size() == s.size() || !word(s[at + kWord.size()]))) return at;
    return std::string_view::npos;
}

// The operator a name's rest starts with, of those with a bracket in them:
// "<<" of "<<(std::ostream&, Body)" and of "<< <int>(...)", "<" of
// "<<int>(...)" (its template arguments right after it), "" none.
std::string_view bracket_operator(std::string_view rest) {
    for (const std::string_view op : {"<=>", "<<=", ">>=", "->*", "->", "()", "<<", ">>", "<=", ">=", "<", ">"}) {
        if (!rest.starts_with(op)) continue;
        if (op == "<<" && rest.size() > 2 && rest[2] != '(' && rest[2] != '<' && rest[2] != ' ' && rest[2] != '[') continue;
        return op;
    }
    return {};
}

}  // namespace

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
    for (size_t i = 0; i < name.size(); ++i) {
        const char c = name[i];
        if (c == '<') ++depth;
        else if (c == '>' && depth > 0) --depth;
        else if (c == '(' && depth == 0 && i > 0) {
            if (name.substr(0, i).ends_with("operator") && name.substr(i).starts_with("()")) {  // (operator()'s own brackets)
                ++i;
                continue;
            }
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
            } else if (d == 0 && ((c == ':' && i > 0 && in[i - 1] == ':') || c == '.')) return std::string(in.substr(i + 1, end - i - 1));
        }
        return std::string(in.substr(0, end));
    };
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
    if (const size_t lt = s.find('<'); lt != std::string::npos && lt > 0) s.resize(lt);
    return s;
}

std::string symbol_scoped_name(std::string_view whole) {
    std::string out;
    int angle = 0;
    for (size_t i = 0; i < whole.size(); ++i) {
        const char ch = whole[i];
        if (angle == 0 && (ch == '(' || ch == '<' || ch == '>' || ch == '-') && out.ends_with("operator") && operator_at(std::string_view(out).substr(out.size() > 8 ? out.size() - 9 : 0)) != std::string_view::npos) {
            if (const std::string_view op = bracket_operator(whole.substr(i)); !op.empty()) {
                out += op;
                i += op.size() - 1;
                continue;
            }
        }
        if (ch == '(' && angle == 0) {
            // (A name's own group, not its parameters: "main.(*Body).step", "(anonymous namespace)::step".)
            if (!out.empty() && !out.ends_with('.') && !out.ends_with("::") && !out.ends_with(' ')) break;
            int depth = 0;
            size_t end = i;
            for (; end < whole.size(); ++end)
                if (whole[end] == '(') ++depth;
                else if (whole[end] == ')' && --depth == 0) break;
            if (end + 1 >= whole.size() || (whole[end + 1] != '.' && whole[end + 1] != ':')) break;
            out += whole.substr(i, end + 1 - i);
            i = end;
            continue;
        }
        if (ch == '<') {
            ++angle;
            continue;
        }
        if (ch == '>' && angle > 0) {
            --angle;
            continue;
        }
        if (angle == 0) out += ch;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    // (What it returns, in front: "int main", "std::ostream& geo::operator<<".)
    size_t name = 0;
    int depth = 0;
    const size_t most = std::min(out.size(), operator_at(out));
    for (size_t i = 0; i < most; ++i)
        if (out[i] == '(') ++depth;
        else if (out[i] == ')') --depth;
        else if (out[i] == ' ' && depth == 0) name = i + 1;
    return out.substr(name);
}

std::string symbol_last_name(std::string_view whole) {
    std::string s = symbol_scoped_name(whole);
    if (const size_t op = operator_at(s); op != std::string::npos) return s.substr(op);
    if (s.find('.') != std::string::npos) {  // (seldom: a regular expression for each of a program's 100,000 symbols takes a second)
        static const std::regex clone(R"((\.(cold|part|constprop|isra|lto_priv|clone|localalias)(\.\d+)*)+$)");
        s = std::regex_replace(s, clone, "");
    }
    if (const size_t h = s.rfind("::h"); h != std::string::npos && s.size() - h == 19 && s.find_first_not_of("0123456789abcdef", h + 3) == std::string::npos) s.resize(h);
    if (const size_t m = s.find("_MOD_"); m != std::string::npos) s = s.substr(m + 5);
    size_t after = 0;
    for (const std::string_view sep : {"::", ".", "#", ":", "/", "$", "'"})
        if (const size_t at = s.rfind(sep); at != std::string::npos && at + sep.size() < s.size()) after = std::max(after, at + sep.size());
    s = s.substr(after);
    while (!s.empty() && (s.back() == ')' || s.back() == '*')) s.pop_back();  // ("main.(*Body)": the receiver's)
    s.erase(0, std::min(s.size(), s.find_first_not_of("(*")));
    return s;
}

}  // namespace blit
