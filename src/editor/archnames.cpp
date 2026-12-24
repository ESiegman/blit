#include "archnames.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <unordered_map>

namespace blit {

namespace {

bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool name_start(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }

struct Token {
    std::string_view s;
    u32 line;
};

// ---------------------------------------------------------------- C and C++

// A text's tokens: names, numbers, strings (as one), "::" and each other mark; its #defines are put in `macros`.
std::vector<Token> c_tokens(std::string_view t, std::vector<ArchName>* macros) {
    std::vector<Token> out;
    u32 line = 1;
    bool first = true;  // (on its line)
    for (size_t i = 0; i < t.size();) {
        const char c = t[i];
        if (c == '\n') {
            ++line, ++i, first = true;
            continue;
        }
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        if (c == '#' && first) {  // (a directive, with the lines it goes on over)
            size_t e = i;
            const u32 at = line;
            while (e < t.size() && (t[e] != '\n' || t[e - 1] == '\\')) line += t[e] == '\n', ++e;
            std::string_view d = t.substr(i + 1, e - i - 1);
            while (!d.empty() && (d[0] == ' ' || d[0] == '\t')) d.remove_prefix(1);
            if (d.starts_with("define")) {
                size_t k = 6;
                while (k < d.size() && (d[k] == ' ' || d[k] == '\t')) ++k;
                size_t j = k;
                while (j < d.size() && name_char(d[j])) ++j;
                // (one with no value is an include guard or a switch)
                if (j > k && d.substr(j).find_first_not_of(" \t\r") != std::string_view::npos) macros->push_back({std::string(d.substr(k, j - k)), "macro", at, {}});
            }
            i = e;
            continue;
        }
        first = false;
        size_t e = i + 1;
        if (name_char(c)) {
            while (e < t.size() && name_char(t[e])) ++e;
        } else if (c == '"' || c == '\'') {
            while (e < t.size() && t[e] != c && t[e] != '\n') e += t[e] == '\\' ? 2 : 1;
            e = std::min(e + 1, t.size());
        } else if (c == ':' && e < t.size() && t[e] == ':') {
            ++e;
        }
        out.push_back({t.substr(i, e - i), line});
        i = e;
    }
    return out;
}

// Past the bracket that closes the one at i (a token past the end, if none does).
size_t past(const std::vector<Token>& t, size_t i) {
    const char open = t[i].s[0], close = open == '(' ? ')' : open == '[' ? ']' : '}';
    int depth = 0;
    for (; i < t.size(); ++i) {
        if (t[i].s[0] == open) ++depth;
        else if (t[i].s[0] == close && --depth == 0) return i + 1;
    }
    return i;
}

// Past a template's <...>.
size_t past_angles(const std::vector<Token>& t, size_t i) {
    int depth = 0;
    while (i < t.size()) {
        const char c = t[i].s[0];
        if (c == '(' || c == '[' || c == '{') {
            i = past(t, i);
            continue;
        }
        if (c == '<') ++depth;
        else if (c == '>' && --depth == 0) return i + 1;
        else if (c == ';') return i;
        ++i;
    }
    return i;
}

std::vector<ArchName> c_names(const std::string& path, const std::string& text) {
    std::vector<ArchName> out;
    const std::string plain = arch_uncommented(path, text);
    const std::vector<Token> t = c_tokens(plain, &out);
    std::vector<bool> scopes;  // (each namespace or extern "C" open: whether what is in it is the file's own)
    auto hidden = [&] { return std::ranges::find(scopes, true) != scopes.end(); };
    auto add = [&](const Token& n, const char* kind, std::vector<std::string> also = {}) {
        if (!hidden() && name_start(n.s[0])) out.push_back({std::string(n.s), kind, n.line, std::move(also)});
    };
    auto word = [&](size_t i, std::string_view w) { return i < t.size() && t[i].s == w; };
    for (size_t i = 0; i < t.size();) {
        if (word(i, "}")) {
            if (!scopes.empty()) scopes.pop_back();
            ++i;
            continue;
        }
        if (word(i, ";")) {
            ++i;
            continue;
        }
        if (word(i, "export") || word(i, "inline") || word(i, "typename")) {
            ++i;
            if (word(i, "{")) scopes.push_back(false), ++i;  // (export { ... })
            continue;
        }
        if (word(i, "namespace")) {
            size_t k = i + 1;
            std::string name;
            while (k < t.size() && t[k].s != "{" && t[k].s != ";" && t[k].s != "=") name = std::string(t[k].s), ++k;
            if (word(k, "{")) {
                scopes.push_back(name.empty() || name == "detail" || name == "details" || name == "internal" || name == "impl" || name == "_");
                i = k + 1;
                continue;
            }
            while (k < t.size() && t[k].s != ";") ++k;
            i = k;
            continue;
        }
        if (word(i, "extern") && i + 2 < t.size() && t[i + 1].s[0] == '"' && t[i + 2].s == "{") {
            scopes.push_back(false);
            i += 3;
            continue;
        }
        if (word(i, "template")) {
            i = word(i + 1, "<") ? past_angles(t, i + 1) : i + 1;
            continue;
        }
        if (word(i, "requires")) {  // (a template's: up to what it is of)
            ++i;
            if (word(i, "(")) i = past(t, i);
            continue;
        }
        // One declaration: up to its ;, or to the } of a function's body.
        const size_t from = i;
        const bool type_def = word(i, "typedef"), use = word(i, "using"), concept_ = word(i, "concept");
        bool own = false;                  // (an operator, a friend, an assertion: no name)
        size_t last = t.size(), params = t.size(), body = t.size(), equals = t.size(), aggregate = t.size();
        size_t k = i;
        while (k < t.size()) {
            const std::string_view s = t[k].s;
            if (s == ";" || s == "}") break;
            if (s == "[" && word(k + 1, "[")) {
                k = past(t, k);
                continue;
            }
            if ((s == "__attribute__" || s == "alignas" || s == "__declspec" || s == "decltype" || s == "noexcept") && word(k + 1, "(")) {
                k = past(t, k + 1);
                continue;
            }
            if (s == "static_assert" || s == "asm" || s == "__asm__" || s == "operator" || s == "friend") own = true;
            if ((s == "class" || s == "struct" || s == "union" || s == "enum") && aggregate == t.size() && params == t.size() && equals == t.size()) aggregate = k;
            if (s == "=" && equals == t.size()) equals = k;
            if (s == "<" && k > from && name_start(t[k - 1].s[0])) {
                k = past_angles(t, k);
                continue;
            }
            if (s == "(") {
                if (params == t.size() && equals == t.size()) params = k;
                k = past(t, k);
                continue;
            }
            if (s == "{") {
                if (body == t.size()) body = k;
                k = past(t, k);
                const bool function = params < body && equals == t.size();
                if (function) break;
                continue;
            }
            if (s == "[") {
                k = past(t, k);
                continue;
            }
            if (name_start(s[0]) && params == t.size() && equals == t.size() && body == t.size()) last = k;
            else if (type_def && name_start(s[0])) last = k;
            ++k;
        }
        i = std::max(k + (k < t.size() && t[k].s == ";"), from + 1);
        if (own || (last == t.size() && aggregate == t.size())) continue;
        if (use || concept_) {
            if (equals < t.size() && from + 1 < t.size()) add(t[from + 1], "type");
            continue;
        }
        if (type_def) {
            // (typedef int (*name)(int);)
            if (params < t.size() && word(params + 1, "*") && params + 2 < t.size()) add(t[params + 2], "type");
            else if (last < t.size()) add(t[last], "type");
            continue;
        }
        if (aggregate < t.size() && body < t.size() && (params == t.size() || params > body)) {
            size_t n = aggregate + 1;
            if (word(n, "class") || word(n, "struct")) ++n;
            size_t name = t.size();
            for (; n < body && t[n].s != ":"; ++n) {
                if (t[n].s == "[" || t[n].s == "(") {
                    n = past(t, n) - 1;
                    continue;
                }
                if (t[n].s == "<") break;  // (a specialization's: the name before it)
                if (name_start(t[n].s[0]) && t[n].s != "final" && t[n].s != "alignas") name = n;
            }
            std::vector<std::string> values;
            if (t[aggregate].s == "enum" && !word(aggregate + 1, "class") && !word(aggregate + 1, "struct"))
                for (size_t v = body, end = past(t, body); v + 1 < end; ++v)
                    if ((v == body || t[v].s == ",") && name_start(t[v + 1].s[0])) values.push_back(std::string(t[v + 1].s));
            if (name < t.size()) add(t[name], t[aggregate].s == "class" || t[aggregate].s == "struct" ? "class" : "type", std::move(values));
            else
                for (const std::string& v : values) {
                    const Token one{v, t[aggregate].line};
                    add(one, "variable");
                }
            continue;
        }
        const bool only_static = path.ends_with(".c") && word(from, "static");
        if (last == t.size() || only_static) continue;
        if (params < t.size()) {
            if (last + 1 != params || last == from) continue;  // (operator==(...), a macro's call: no name of its own)
            if (last > from && t[last - 1].s == "::") continue;  // (a member's body, out of its class)
            if (last > from && t[last - 1].s == "~") continue;
            add(t[last], "function");
            continue;
        }
        if (aggregate < t.size() && aggregate + 1 >= last) continue;  // (struct X; is only said ahead)
        if (last > from && t[last - 1].s != "::") add(t[last], "variable");
    }
    return out;
}

// ---------------------------------------------------------------- Python

std::vector<ArchName> py_names(const std::string& path, const std::string& text) {
    std::vector<ArchName> out;
    const std::string t = arch_uncommented(path, text);
    std::set<std::string> all;
    bool listed = false;
    u32 line = 0;
    int depth = 0;  // (of brackets: a line inside them is no statement)
    for (size_t at = 0; at < t.size();) {
        const size_t e = std::min(t.find('\n', at), t.size());
        const std::string_view l = std::string_view(t).substr(at, e - at);
        ++line;
        const size_t start = at;
        at = e + 1;
        const bool top = depth == 0 && !l.empty() && name_start(l[0]);
        char quote = 0;
        for (size_t i = 0; i < l.size(); ++i) {
            if (quote) {
                if (l[i] == '\\') ++i;
                else if (l[i] == quote) quote = 0;
            } else if (l[i] == '"' || l[i] == '\'') quote = l[i];
            else if (l[i] == '(' || l[i] == '[' || l[i] == '{') ++depth;
            else if ((l[i] == ')' || l[i] == ']' || l[i] == '}') && depth > 0) --depth;
        }
        if (!top) continue;
        auto name_at = [&](size_t i) {
            while (i < l.size() && l[i] == ' ') ++i;
            size_t j = i;
            while (j < l.size() && name_char(l[j])) ++j;
            return std::string(l.substr(i, j - i));
        };
        std::string name;
        const char* kind = "variable";
        if (l.starts_with("def ")) name = name_at(4), kind = "function";
        else if (l.starts_with("async def ")) name = name_at(10), kind = "function";
        else if (l.starts_with("class ")) name = name_at(6), kind = "class";
        else {
            name = name_at(0);
            size_t i = name.size();
            while (i < l.size() && l[i] == ' ') ++i;
            const bool given = i < l.size() && ((l[i] == '=' && (i + 1 >= l.size() || l[i + 1] != '=')) || l[i] == ':');
            if (name == "__all__" && i < l.size()) {
                listed = true;
                const size_t open = t.find_first_of("[(", start), close = open == std::string::npos ? open : t.find_first_of("])", open);
                for (size_t q = open; q != std::string::npos && q < close;) {
                    q = t.find_first_of("\"'", q);
                    if (q == std::string::npos || q >= close) break;
                    const size_t end = t.find(t[q], q + 1);
                    if (end == std::string::npos) break;
                    all.insert(t.substr(q + 1, end - q - 1));
                    q = end + 1;
                }
                continue;
            }
            static const std::set<std::string> keywords = {"else", "try", "finally", "if", "for", "while", "with", "except", "return", "lambda", "match", "import", "from"};
            if (!given || keywords.contains(name)) continue;
        }
        if (!name.empty() && std::ranges::find(out, name, &ArchName::name) == out.end()) out.push_back({name, kind, line, {}});
    }
    std::erase_if(out, [&](const ArchName& n) { return listed ? !all.contains(n.name) : n.name.starts_with("_"); });
    return out;
}

std::set<std::string_view> words_of(const std::string& t) {
    std::set<std::string_view> out;
    for (size_t i = 0; i < t.size();) {
        if (t[i] == '#' || t[i] == '`') {  // (an #include's path names no function: ui/draw.h)
            size_t j = t.find_first_not_of(" \t", i + 1);
            if (j != std::string::npos && t.compare(j, 7, "include") == 0) i = std::min(t.find('\n', j), t.size());
            else ++i;
            continue;
        }
        if (!name_start(t[i])) {
            // (a number with its letters is no name)
            if (std::isdigit(static_cast<unsigned char>(t[i])))
                while (i < t.size() && name_char(t[i])) ++i;
            else ++i;
            continue;
        }
        size_t j = i;
        while (j < t.size() && name_char(t[j])) ++j;
        out.insert(std::string_view(t).substr(i, j - i));
        i = j;
    }
    return out;
}

bool uses(const std::set<std::string_view>& words, const ArchName& n) {
    return words.contains(n.name) || std::ranges::any_of(n.also, [&](const std::string& a) { return words.contains(a); });
}

}  // namespace

std::vector<ArchName> arch_names(const std::string& path, const std::string& text) {
    std::vector<ArchName> out;
    static constexpr std::string_view kNotC[] = {".m", ".v", ".sv", ".vh", ".svh"};
    if (path.ends_with(".py")) out = py_names(path, text);
    else if (!arch_source(path)) return out;
    else if (std::ranges::any_of(kNotC, [&](std::string_view e) { return path.ends_with(e); }))
        for (const std::string& m : arch_facts(path, text).modules) out.push_back({m, "module", 1, {}});
    else out = c_names(path, text);
    // (once each: a function declared for each of its overloads is one name)
    std::set<std::string> seen;
    std::erase_if(out, [&](const ArchName& n) { return !seen.insert(n.name).second; });
    return out;
}

std::vector<std::string> arch_used(const ArchFile& from, const ArchFile& to) {
    std::vector<std::string> out;
    const std::string plain = arch_uncommented(from.path, from.text);
    const std::set<std::string_view> words = words_of(plain);
    for (const ArchName& n : arch_names(to.path, to.text))
        if (uses(words, n)) out.push_back(n.name);
    return out;
}

std::vector<ArchShown> arch_shown(const std::vector<ArchFile>& files, const std::vector<ArchDep>& deps, const std::function<std::string(const std::string&)>& module_of) {
    std::unordered_map<std::string, size_t> ix;
    std::vector<std::string> module(files.size());
    for (size_t i = 0; i < files.size(); ++i) ix[files[i].path] = i, module[i] = module_of(files[i].path);
    std::vector<std::vector<size_t>> by(files.size());  // each file's users
    for (const ArchDep& d : deps) {
        const auto a = ix.find(d.from), b = ix.find(d.to);
        if (a != ix.end() && b != ix.end()) by[b->second].push_back(a->second);
    }
    std::vector<std::string> plain(files.size());
    std::vector<std::set<std::string_view>> words(files.size());
    std::vector<bool> read(files.size(), false);
    std::map<std::string, ArchShown> out;
    for (size_t i = 0; i < files.size(); ++i) {
        if (module[i].empty()) continue;
        ArchShown& m = out[module[i]];
        m.module = module[i];
        ArchShownFile f;
        std::set<std::string> modules;
        for (const size_t u : by[i])
            if (!module[u].empty() && module[u] != module[i]) f.users.push_back(files[u].path), modules.insert(module[u]);
        if (f.users.empty()) {
            ++m.own;
            continue;
        }
        f.path = files[i].path;
        std::ranges::sort(f.users);
        f.modules.assign(modules.begin(), modules.end());
        // Who can use its names: whoever includes it, and in C and C++ whoever includes those.
        std::vector<size_t> reach = by[i];
        std::set<size_t> seen(reach.begin(), reach.end());
        reach.assign(seen.begin(), seen.end());
        if (!f.path.ends_with(".py"))
            for (size_t k = 0; k < reach.size(); ++k)
                for (const size_t u : by[reach[k]])
                    if (u != i && seen.insert(u).second) reach.push_back(u);
        std::vector<ArchName> names = arch_names(f.path, files[i].text);
        for (const size_t u : reach) {
            if (names.empty()) break;
            if (module[u].empty() || module[u] == module[i]) continue;
            if (!read[u]) read[u] = true, plain[u] = arch_uncommented(files[u].path, files[u].text), words[u] = words_of(plain[u]);
            for (size_t k = 0; k < names.size();) {
                if (!uses(words[u], names[k])) {
                    ++k;
                    continue;
                }
                f.used.push_back(std::move(names[k]));
                names.erase(names.begin() + static_cast<std::ptrdiff_t>(k));
            }
        }
        f.unused = std::move(names);
        std::ranges::sort(f.used, {}, &ArchName::line);
        m.files.push_back(std::move(f));
    }
    std::vector<ArchShown> v;
    for (auto& [name, m] : out) {
        std::ranges::stable_sort(m.files, [](const ArchShownFile& a, const ArchShownFile& b) { return a.users.size() > b.users.size(); });
        v.push_back(std::move(m));
    }
    return v;
}

}  // namespace blit
