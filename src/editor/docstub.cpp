#include "docstub.hpp"
#include "strutil.hpp"

#include <algorithm>
#include <cctype>
#include <initializer_list>

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string trim(std::string_view s) { return std::string(str_trim(s, kIsSpace)); }

// What is between the ( at `open` and its ), split at the commas outside
// brackets and strings; `close` where it ends (npos if it does not).
std::vector<std::string> args_of(std::string_view s, size_t open, size_t* close) {
    std::vector<std::string> out;
    std::vector<char> in;  // the brackets it is in
    char quote = 0;
    size_t from = open + 1;
    bool value = false;  // (in a parameter's default value, where < and > may compare or shift)
    // Whether the < at `i` in a value opens a template's arguments: its > comes before anything closes, and a (, { or :: right after it.
    const auto opens = [&](size_t i) {
        int deep = 0;
        for (size_t k = i; k < s.size(); ++k) {
            if (s[k] == '<') ++deep;
            else if (std::string_view("()[]{};\"'").contains(s[k])) return false;
            else if (s[k] == '>' && --deep == 0) return k + 1 < s.size() && std::string_view("({:").contains(s[k + 1]);
        }
        return false;
    };
    for (size_t i = open; i < s.size(); ++i) {
        const char c = s[i];
        if (quote) {
            if (c == '\\') ++i;
            else if (c == quote) quote = 0;
            continue;
        }
        if (c == '"' || (c == '\'' && !digit_separator(s, i))) {
            quote = c;
        } else if (c == '(' || c == '[' || c == '{') {
            in.push_back(c);
        } else if (c == '<') {
            if (!value || opens(i)) in.push_back(c);
        } else if (c == ')' || c == ']' || c == '}' || c == '>') {
            if (c == '>' && i > 0 && (s[i - 1] == '-' || s[i - 1] == '=')) continue;  // (-> and =>)
            if (c == '>' && (in.empty() || in.back() != '<')) continue;              // (greater than)
            while (c != '>' && in.size() > 1 && in.back() == '<') in.pop_back();        // (a < that was no bracket)
            in.pop_back();
            if (in.empty()) {
                if (const std::string a = trim(s.substr(from, i - from)); !a.empty()) out.push_back(a);
                if (close) *close = i;
                return out;
            }
        } else if (c == '=' && in.size() == 1) {
            value = value || (i + 1 < s.size() && s[i + 1] != '>');
        } else if (c == ',' && in.size() == 1) {
            out.push_back(trim(s.substr(from, i - from)));
            from = i + 1;
            value = false;
        }
    }
    if (close) *close = std::string_view::npos;
    return out;
}

bool one_of(std::string_view w, std::initializer_list<std::string_view> words) {
    for (const std::string_view x : words)
        if (w == x) return true;
    return false;
}

// The last word of a C parameter's declaration, before its array brackets and default value.
std::string c_param_name(std::string p) {
    if (const size_t eq = p.find('='); eq != std::string::npos) p.resize(eq);
    while (!p.empty() && (p.back() == ' ' || p.back() == ']')) {
        if (p.back() == ']') p.resize(p.rfind('[') == std::string::npos ? 0 : p.rfind('['));
        else p.pop_back();
    }
    // (a function pointer: int (*cb)(int); a reference to an array: int (&row)[4], its [4] gone by now)
    if (const size_t star = std::min(p.find("(*"), p.find("(&")); star != std::string::npos) {
        size_t b = star + 2, e = b;
        while (e < p.size() && word_char(p[e])) ++e;
        return p.substr(b, e - b);
    }
    size_t e = p.size(), b = e;
    while (b > 0 && word_char(p[b - 1])) --b;
    if (b == e) return {};
    // (a type alone, `int` with no name: nothing to document by name)
    const std::string w = p.substr(b, e - b);
    std::string_view type = str_trim(std::string_view(p).substr(0, b), kIsSpace);
    while (type.starts_with("[[") && type.contains("]]")) type = str_trim(type.substr(type.find("]]") + 2), kIsSpace);
    if (type.ends_with("::")) return {};
    if (one_of(w, {"const", "volatile", "restrict", "__restrict", "__restrict__", "int", "char", "short", "long", "unsigned", "signed", "float", "double", "bool", "_Bool", "void", "auto", "wchar_t", "char8_t", "char16_t", "char32_t", "__int128"})) return {};
    // (Words that say no type by themselves: what is after them is it.)
    for (const std::string_view q : str_words(type))
        if (!one_of(q, {"const", "volatile", "struct", "class", "union", "enum", "typename", "register"})) return w;
    return {};
}

// The code by itself: comments made blanks, and what strings and characters
// say made underscores, so that no bracket or comma in them counts. A
// Rust lifetime ('a) is no string: its ' is made a blank.
std::string bare(std::string_view s, bool rust) {
    std::string out(s);
    const auto blank = [&](size_t from, size_t to, char with) {
        for (size_t k = from; k < std::min(to, out.size()); ++k)
            if (out[k] != '\n') out[k] = with;
    };
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        size_t end = i + 1;
        if (s.substr(i, 2) == "//") {
            end = std::min(s.find('\n', i), s.size());
            blank(i, end, ' ');
        } else if (s.substr(i, 2) == "/*") {
            const size_t close = s.find("*/", i + 2);
            end = close == std::string_view::npos ? s.size() : close + 2;
            blank(i, end, ' ');
        } else if (rust && c == '\'' && !(i + 2 < s.size() && (s[i + 1] == '\\' || s[i + 2] == '\'' || static_cast<unsigned char>(s[i + 1]) >= 0x80))) {
            out[i] = ' ';
        } else if (c == '"' || c == '\'' || (c == '`' && !rust)) {
            while (end < s.size() && s[end] != c && (c == '`' || rust || s[end] != '\n')) end += s[end] == '\\' ? 2 : 1;
            end = std::min(end + 1, s.size());
            blank(i, end, '_');
        }
        i = end;
    }
    return out;
}

size_t skip_blanks(std::string_view s, size_t i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return i;
}

// A name from `i` on ("" none): letters, digits, _, and `more`'s signs.
std::string_view word_at(std::string_view s, size_t i, std::string_view more = "") {
    size_t e = i;
    while (e < s.size() && (word_char(s[e]) || static_cast<unsigned char>(s[e]) >= 0x80 || more.contains(s[e]))) ++e;
    return i < s.size() ? s.substr(i, e - i) : std::string_view();
}

// Past the bracket at `i` and all in it (npos: it is not closed).
size_t past_bracket(std::string_view s, size_t i) {
    const bool angle = s[i] == '<';
    int depth = 0;
    for (; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '(' || c == '[' || c == '{' || (angle && c == '<')) ++depth;
        else if (c == ')' || c == ']' || c == '}' || (angle && c == '>' && s[i - 1] != '-' && s[i - 1] != '='))
            if (--depth == 0) return i + 1;
    }
    return std::string_view::npos;
}

// Past annotations ("@Name.More(...)", Rust's "#[...]") and the words of `words` in front of something.
size_t past_modifiers(std::string_view s, size_t i, std::initializer_list<std::string_view> words) {
    for (;;) {
        i = skip_blanks(s, i);
        if (i >= s.size()) return i;
        if (s[i] == '#' && i + 1 < s.size() && s[i + 1] == '[') {
            const size_t e = past_bracket(s, i + 1);
            if (e == std::string_view::npos) return s.size();
            i = e;
        } else if (s[i] == '@' && word_at(s, i + 1) != "interface") {
            i += 1 + word_at(s, i + 1, "$.").size();
            if (const size_t open = skip_blanks(s, i); open < s.size() && s[open] == '(') {
                const size_t e = past_bracket(s, open);
                if (e == std::string_view::npos) return s.size();
                i = e;
            }
        } else {
            const std::string_view w = word_at(s, i, "$-");
            if (w.empty() || !one_of(w, words)) return i;
            // (A method may be called one of them: get(), get<T>(), static = 1.)
            const size_t after = skip_blanks(s, i + w.size());
            if (after < s.size() && (std::string_view("(=:;?,").contains(s[after]) || (s[after] == '<' && after == i + w.size()))) return i;
            i = after;
        }
    }
}

// Where the type that starts at `i` ends: at a `{`, `;` or `=` outside
// brackets, or a line break after something that ends one.
size_t type_end(std::string_view s, size_t i) {
    i = skip_blanks(s, i);
    bool begun = false;  // (something of it, after which a { is the body's)
    for (; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '{' && begun) return i;
        if (c == ';' || c == ',' || c == ')' || c == '}') return i;
        if (c == '=') {
            if (i + 1 >= s.size() || s[i + 1] != '>') return i;
            // (The arrow of the function itself, unless what is before it is a function type's list: "(a) => T".)
            if (s[s.find_last_not_of(" \t\n\r", i - 1)] != ')') return i;
            ++i, begun = false;
        } else if (c == '(' || c == '[' || c == '{' || c == '<') {
            const size_t e = past_bracket(s, i);
            if (e == std::string_view::npos) return s.size();
            i = e - 1, begun = true;
        } else if (c == '|' || c == '&') {
            begun = false;
        } else if (!std::isspace(static_cast<unsigned char>(c))) {
            begun = true;
        }
    }
    return i;
}

// What a JavaScript function's body, from its `{` on, does of its own:
// what the functions inside it return or throw is theirs.
void js_body(std::string_view s, size_t open, DocSig* out) {
    std::vector<bool> braces;  // (each open one: a function's)
    int inner = 0;
    bool next = false;  // the next { is a function's
    for (size_t i = open; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '{') {
            braces.push_back(next && i != open);
            inner += braces.back() ? 1 : 0;
            next = false;
        } else if (c == '}') {
            inner -= braces.back() ? 1 : 0;
            braces.pop_back();
            if (braces.empty()) return;
        } else if (c == '=' && i + 1 < s.size() && s[i + 1] == '>') {
            const size_t to = skip_blanks(s, i + 2);
            next = to < s.size() && s[to] == '{';
            ++i;
        } else if (const std::string_view w = word_at(s, i, "$"); !w.empty()) {
            const bool member = i > 0 && s[i - 1] == '.';
            i += w.size() - 1;
            if (member) continue;
            if (w == "function") next = true;
            if (inner) continue;
            if (w == "throw") out->raises = true;
            if (w == "return") {
                size_t v = i + 1;
                while (v < s.size() && (s[v] == ' ' || s[v] == '\t')) ++v;
                if (v < s.size() && !std::string_view(";}\r\n").contains(s[v])) out->returns = true;
            }
        }
    }
}

}  // namespace

bool docstub_js(std::string_view text, bool typed, DocSig* out) {
    *out = {};
    const std::string code = bare(text, false);
    const std::string_view s = code;
    size_t i = past_modifiers(s, 0, {"export", "default", "declare", "public", "private", "protected", "static", "abstract", "override", "readonly", "accessor", "async", "get", "set", "const", "let", "var"});
    const std::string_view before = s.substr(0, i);
    const auto had = [&](std::string_view w) {
        for (size_t at = before.find(w); at != std::string_view::npos; at = before.find(w, at + 1))
            if ((at == 0 || !word_char(before[at - 1])) && (at + w.size() >= before.size() || !word_char(before[at + w.size()]))) return true;
        return false;
    };
    const auto at = [&](size_t k) { return k < s.size() ? s[k] : '\0'; };
    bool arrow = false, sure = false;  // sure: a function, whatever comes after its parameters
    const auto past_function = [&] {  // "function", "async function*"
        if (word_at(s, i, "$") == "async" && word_at(s, skip_blanks(s, i + 5), "$") == "function") i = skip_blanks(s, i + 5);
        if (word_at(s, i, "$") != "function") return false;
        i = skip_blanks(s, i + 8);
        if (at(i) == '*') i = skip_blanks(s, i + 1);
        return sure = true;
    };
    if (past_function()) {
        out->name = word_at(s, i, "$");
        i = skip_blanks(s, i + out->name.size());
    } else {
        if (at(i) == '*') i = skip_blanks(s, i + 1);
        if (at(i) == '[') {  // ([Symbol.iterator]())
            const size_t e = past_bracket(s, i);
            if (e == std::string_view::npos) return false;
            out->name = s.substr(i, e - i);
            i = e;
        } else {
            out->name = word_at(s, i, "$#");
            i += out->name.size();
        }
        if (out->name.empty() || one_of(out->name, {"if", "for", "while", "switch", "catch", "return", "with", "await", "new", "throw", "typeof", "else", "do", "import", "class", "interface", "super", "yield", "case"})) return false;
        i = skip_blanks(s, i);
        if (at(i) == '?' || at(i) == '!') i = skip_blanks(s, i + 1);
        if (at(i) == ':' || at(i) == '=') {  // (a name given a function: const f = (a) => ..., f: function () ...)
            size_t to = i + 1;
            if (at(i) == ':') {  // (its type first, or an object's member)
                const size_t e = type_end(s, i + 1);
                if (at(e) == '=' && at(e + 1) != '>') to = e + 1;
            }
            i = skip_blanks(s, to);
            if (past_function()) {
                i += word_at(s, i, "$").size();
            } else {
                if (word_at(s, i, "$") == "async") i = skip_blanks(s, i + 5);
                arrow = true;
                if (const std::string_view one = word_at(s, i, "$"); !one.empty()) {  // (x => ...)
                    if (const size_t k = skip_blanks(s, i + one.size()); s.substr(std::min(k, s.size()), 2) == "=>") {
                        out->params.emplace_back(one);
                        const size_t body = skip_blanks(s, k + 2);
                        if (at(body) == '{') js_body(s, body, out);
                        else out->returns = true;
                        return true;
                    }
                    return false;
                }
            }
            i = skip_blanks(s, i);
        }
    }
    if (at(i) == '<') {
        const size_t e = past_bracket(s, i);
        if (e == std::string_view::npos) return false;
        i = skip_blanks(s, e);
    }
    if (at(i) != '(') return false;
    const size_t close = past_bracket(s, i);
    if (close == std::string_view::npos) return false;
    size_t place = 0;
    for (const std::string& given : args_of(s, i, nullptr)) {
        std::string_view p = std::string_view(given).substr(past_modifiers(given, 0, {"public", "private", "protected", "readonly", "override"}));
        const bool rest = p.starts_with("...");
        if (rest) p = p.substr(skip_blanks(p, 3));
        const std::string_view name = word_at(p, 0, "$");
        if (name == "this" && typed) continue;
        std::string n = name.empty() ? "param" + std::to_string(place) : std::string(name);
        ++place;
        // (Its default: an = that is no arrow's nor a comparison's, outside its own brackets.)
        bool optional = false;
        int depth = 0;
        for (size_t k = 0; k < p.size(); ++k) {
            if (std::string_view("([{").contains(p[k])) ++depth;
            else if (std::string_view(")]}").contains(p[k])) --depth;
            else if (depth == 0 && p[k] == '=' && (k + 1 >= p.size() || p[k + 1] != '>')) {
                optional = true;
                break;
            }
        }
        if (!typed && rest) n = "..." + n;
        else if (!typed && optional) n = "[" + n + "]";
        out->params.push_back(std::move(n));
    }
    i = skip_blanks(s, close);
    bool annotated = false;
    if (at(i) == ':') {
        const size_t e = type_end(s, i + 1);
        const std::string t = trim(s.substr(i + 1, e - i - 1));
        annotated = true;
        out->returns = !t.empty() && t != "void" && t != "never" && t != "undefined" && t != "Promise<void>" && !t.starts_with("asserts ");
        i = skip_blanks(s, e);
    }
    if (arrow) {
        if (s.substr(std::min(i, s.size()), 2) != "=>") return false;
        i = skip_blanks(s, i + 2);
        if (at(i) != '{') {
            if (!annotated) out->returns = word_at(s, i) != "void";  // (void: a type's, or thrown away)
            return true;
        }
    } else if (at(i) != '{') {  // (a call is no declaration)
        return sure || (typed && annotated);
    }
    const bool said = out->returns;
    js_body(s, i, out);
    if (annotated) out->returns = said;
    if (!annotated && had("get") && !sure) out->returns = true;
    if (out->name == "constructor" || (had("set") && !sure)) out->returns = false;
    return true;
}

bool docstub_java(std::string_view text, DocSig* out) {
    *out = {};
    const std::string code = bare(text, false);
    const std::string_view s = code;
    size_t i = past_modifiers(s, 0, {"public", "private", "protected", "static", "final", "abstract", "synchronized", "native", "strictfp", "default", "sealed", "non-sealed"});
    if (i < s.size() && s[i] == '<') {
        const size_t e = past_bracket(s, i);
        if (e == std::string_view::npos) return false;
        for (const std::string& t : args_of(s, i, nullptr))
            if (const std::string_view w = word_at(t, past_modifiers(t, 0, {})); !w.empty()) out->types.emplace_back(w);
        i = past_modifiers(s, e, {});
    }
    // (What returns, then the name: a constructor has only that.)
    std::string type;
    for (;;) {
        const std::string_view w = word_at(s, i, "$.");
        if (w.empty() || one_of(w, {"if", "for", "while", "switch", "catch", "return", "new", "throw", "else", "do", "try", "assert", "class", "interface", "enum", "import", "package", "yield", "case", "super", "this"})) return false;
        i = skip_blanks(s, i + w.size());
        if (i < s.size() && s[i] == '(') {
            out->name = w;
            break;
        }
        if (!type.empty() && type != "record") return false;
        type = w;
        while (i < s.size() && (s[i] == '<' || s[i] == '[')) {
            const size_t e = past_bracket(s, i);
            if (e == std::string_view::npos) return false;
            i = skip_blanks(s, e);
        }
        i = past_modifiers(s, i, {});
        if (type == "record" && word_at(s, i, "$").size()) {  // (its generic parameters come after its name)
            const std::string_view name = word_at(s, i, "$");
            const size_t k = skip_blanks(s, i + name.size());
            if (k < s.size() && s[k] == '<') {
                const size_t e = past_bracket(s, k);
                if (e == std::string_view::npos) return false;
                for (const std::string& t : args_of(s, k, nullptr))
                    if (const std::string_view g = word_at(t, 0); !g.empty()) out->types.emplace_back(g);
                out->name = name;
                i = skip_blanks(s, e);
                break;
            }
        }
    }
    if (out->name.contains('.') || i >= s.size() || s[i] != '(') return false;
    const size_t close = past_bracket(s, i);
    if (close == std::string_view::npos) return false;
    for (const std::string& p : args_of(s, i, nullptr))
        if (std::string n = c_param_name(p.substr(past_modifiers(p, 0, {"final"}))); !n.empty()) out->params.push_back(std::move(n));
    i = skip_blanks(s, close);
    const std::string_view next = word_at(s, i);
    if (next == "throws") {
        const std::string_view list = s.substr(i + 6, std::min(s.find_first_of("{;", i), s.size()) - i - 6);
        for (size_t k = 0; k < list.size();) {
            const std::string_view w = word_at(list, k, "$.");
            if (!w.empty()) out->throws.emplace_back(w);
            k += std::max<size_t>(1, w.size());
        }
    } else if (next != "default" && next != "implements" && (i >= s.size() || (s[i] != '{' && (s[i] != ';' || type.empty())))) {
        return false;
    }
    out->returns = !type.empty() && type != "void" && type != "record";
    return true;
}

bool docstub_rust(std::string_view text, DocSig* out) {
    *out = {};
    const std::string code = bare(text, true);
    const std::string_view s = code;
    size_t i = skip_blanks(s, past_modifiers(s, 0, {}));
    if (word_at(s, i) == "pub") {
        i = skip_blanks(s, i + 3);
        if (i < s.size() && s[i] == '(') {  // (pub(crate))
            const size_t e = past_bracket(s, i);
            if (e == std::string_view::npos) return false;
            i = e;
        }
    }
    for (;;) {
        i = skip_blanks(s, i);
        const std::string_view w = word_at(s, i);
        if (w == "fn") break;
        // (extern "C": its name is underscores here.)
        if (!one_of(w, {"const", "async", "unsafe", "safe", "extern", "default"}) && (w.empty() || w.find_first_not_of('_') != std::string_view::npos)) return false;
        if (w == "unsafe") out->unsafe = true;
        i += w.size();
    }
    i = skip_blanks(s, i + 2);
    out->name = word_at(s, i, "#");
    if (out->name.empty()) return false;
    i = skip_blanks(s, i + out->name.size());
    if (i < s.size() && s[i] == '<') {
        const size_t e = past_bracket(s, i);
        if (e == std::string_view::npos) return false;
        i = skip_blanks(s, e);
    }
    if (i >= s.size() || s[i] != '(') return false;
    const size_t close = past_bracket(s, i);
    if (close == std::string_view::npos) return false;
    for (const std::string& given : args_of(s, i, nullptr)) {
        std::string_view p = std::string_view(given).substr(past_modifiers(given, 0, {"mut", "ref"}));
        const std::string_view name = word_at(p, 0, "#");
        // (self in any form has no type of its own to say; a pattern has no name.)
        if (name.empty() || name == "_" || name == "self" || p.find(':') == std::string_view::npos) continue;
        out->params.emplace_back(name);
    }
    i = skip_blanks(s, close);
    if (s.substr(std::min(i, s.size()), 2) == "->") {
        size_t e = i + 2;
        for (; e < s.size() && s[e] != '{' && s[e] != ';'; ++e) {
            if (s[e] == '[' || s[e] == '(') {
                const size_t past = past_bracket(s, e);
                if (past == std::string_view::npos) break;
                e = past - 1;
            } else if (std::isspace(static_cast<unsigned char>(s[e])) && word_at(s, e + 1) == "where") {
                break;
            }
        }
        const std::string t = trim(s.substr(i + 2, e - i - 2));
        out->returns = !t.empty() && t != "()" && t != "!";
        const std::string head = t.substr(0, t.find('<'));
        out->raises = head == "Result" || head.ends_with("::Result");
    }
    return true;
}

namespace {

// What is before a C or C++ function's name, without what does not say what
// it returns: a template's header, attributes and specifiers.
std::string c_returned(std::string before) {
    before = trim(before);
    for (const std::string_view access : {"public:", "private:", "protected:"})
        if (before.starts_with(access)) before = trim(std::string_view(before).substr(access.size()));
    while (before.starts_with("template")) {  // (its header gone past: to the > that closes its <)
        const size_t open = before.find('<'), end = open == std::string::npos ? open : past_bracket(before, open);
        if (end == std::string::npos) break;
        before = trim(std::string_view(before).substr(end));
    }
    for (size_t at; (at = before.find("[[")) != std::string::npos;) {
        const size_t end = before.find("]]", at);
        before.erase(at, end == std::string::npos ? end : end + 2 - at);
    }
    std::string out;
    for (size_t i = 0; i < before.size();) {
        const std::string_view w = word_at(before, i);
        if (one_of(w, {"static", "inline", "extern", "constexpr", "consteval", "virtual", "explicit", "friend", "__attribute__", "__declspec", "alignas", "decltype", "noexcept", "requires"})) {
            i += w.size();
            if (w == "decltype") out += w;  // (a type like any other)
            const size_t open = skip_blanks(before, i);
            if (open < before.size() && before[open] == '(' && w != "static") i = std::min(past_bracket(before, open), before.size());
            else if (open < before.size() && before[open] == '"') i = std::min(before.find('"', open + 1), before.size() - 1) + 1;  // (extern "C")
            continue;
        }
        if (w.empty()) {
            out += before[i++];
        } else {
            out += w;
            i += w.size();
        }
    }
    return trim(out);
}

// Whether what is before a function's name can be a type: names, :: and
// what a template is given, *, & and blanks; not a statement's start.
bool c_type(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        if (const std::string_view w = word_at(s, i); !w.empty()) {
            if (one_of(w, {"return", "else", "do", "throw", "delete", "new", "case", "goto", "co_return", "co_await", "co_yield", "not", "and", "or", "typedef", "using", "sizeof", "if", "while"})) return false;
            if (i == 0 && w[0] >= '0' && w[0] <= '9') return false;
            i += w.size();
        } else if (s[i] == '<') {
            const size_t end = past_bracket(s, i);
            if (end == std::string_view::npos) return false;
            i = end;
        } else if (s.substr(i, 2) == "::") {
            i += 2;
        } else if (s[i] == '*' || (s[i] == '&' && s.substr(i, 3) != "&& ") || std::isspace(static_cast<unsigned char>(s[i]))) {
            ++i;
        } else if (s.substr(i, 3) == "&& ") {
            i += 2;
        } else {
            return false;
        }
    }
    return true;
}

}  // namespace

bool docstub_c(std::string_view decl, DocSig* out, std::string_view record) {
    *out = {};
    // (to the parameters' parenthesis: the one after the name)
    size_t open = std::string_view::npos;
    std::string before;
    bool converts = false;  // (operator bool())
    size_t from = 0;        // (past a macro that says what returns, or how it is exported: CJSON_PUBLIC(char *) f(int a);)
    std::string macro;      // (what that is given)
    for (size_t i = 0; i < decl.size() && open == std::string_view::npos; ++i) {
        if (decl[i] == '{' || decl[i] == ';') break;
        size_t b = i;
        if (word_at(decl, i) == "operator" && (i == 0 || !word_char(decl[i - 1]))) {  // (its name goes on to its parameters: operator(), operator new[])
            size_t k = skip_blanks(decl, i + 8);
            if (k < decl.size() && decl[k] == '(') k = std::min(decl.find(')', k), decl.size());
            open = decl.find('(', k);
            if (open == std::string_view::npos) return false;
            out->name = trim(decl.substr(i, open - i));
            converts = k > i + 8 && !word_at(decl, k).empty() && !one_of(word_at(decl, k), {"new", "delete", "co_await"});
        } else if (decl[i] == '(' && i > 0) {
            size_t e = i;
            while (e > 0 && decl[e - 1] == ' ') --e;
            b = e;
            while (b > 0 && (word_char(decl[b - 1]) || decl[b - 1] == ':' || decl[b - 1] == '~')) --b;
            if (b == e) continue;  // (an attribute's or a cast's)
            const std::string name(decl.substr(b, e - b));
            if (one_of(name, {"if", "for", "while", "switch", "return", "sizeof", "__attribute__", "__declspec", "alignas", "decltype", "noexcept", "explicit", "requires", "catch"})) {
                i = std::min(past_bracket(decl, i), decl.size()) - 1;
                continue;
            }
            if (from == 0 && c_returned(std::string(decl.substr(0, b))).empty() && std::ranges::none_of(name, [](char c) { return c >= 'a' && c <= 'z'; })) {
                const size_t past = std::min(past_bracket(decl, i), decl.size());
                if (const std::string_view w = word_at(decl, skip_blanks(decl, past)); !w.empty() && !one_of(w, {"noexcept", "try", "requires"})) {
                    macro = trim(decl.substr(i + 1, past - i - 2));
                    from = past;
                    i = past - 1;
                    continue;
                }
            }
            open = i;
            out->name = name.substr(name.rfind(':') == std::string::npos ? 0 : name.rfind(':') + 1);
            if (out->name.empty()) return false;
        } else {
            continue;
        }
        while (b > 0 && (word_char(decl[b - 1]) || decl[b - 1] == ':') && decl[i] != '(') --b;  // (an operator's class: Box::operator==)
        before = c_returned(std::string(decl.substr(from, b - from)));
        if (from && before.empty()) before = macro.empty() ? "void" : macro;
        out->returns = converts || (!before.empty() && before != "void" && out->name[0] != '~');
    }
    if (open == std::string_view::npos || !c_type(before)) return false;
    size_t close = 0;
    for (const std::string& p : args_of(decl, open, &close)) {
        if (p == "void" || p == "..." ) continue;
        if (const std::string n = c_param_name(p); !n.empty()) out->params.push_back(n);
    }
    if (close == std::string_view::npos) return false;
    // With no type before it, a constructor or a destructor, or a call: what
    // a call has after it is no body, and what it is given is no parameter.
    const size_t next = skip_blanks(decl, close + 1);
    const bool ends = next >= decl.size() || decl[next] == ';';
    if (before.empty() && !converts && out->name[0] != '~') {
        const std::string_view w = word_at(decl, next);
        const bool body = !ends && (decl[next] == '{' || (decl[next] == ':' && !decl.substr(next).starts_with("::")) || (decl[next] == '=' && !decl.substr(next).starts_with("==")) || w == "noexcept" || w == "try" || w == "requires");
        if (!body && !(ends && !record.empty() && out->name == record)) return false;
    }
    if (ends && !before.empty())  // (a variable's: Box b(1, "x");)
        for (const std::string& p : args_of(decl, open, nullptr))
            if (std::string_view("0123456789\"'-!&*").contains(p[0])) return false;
    // (a trailing return type: auto f(int) -> int)
    if (const std::string_view rest = decl.substr(close + 1); rest.find("->") != std::string_view::npos) {
        const std::string t = trim(rest.substr(rest.find("->") + 2, rest.find_first_of("{;") - rest.find("->") - 2));
        out->returns = t != "void" && !t.empty();
    }
    return true;
}

bool docstub_python(std::string_view def, std::string_view body, DocSig* out) {
    *out = {};
    std::string d = trim(def);
    if (d.starts_with("async ")) d = trim(std::string_view(d).substr(6));
    if (!d.starts_with("def ")) return false;
    const size_t open = d.find('(');
    if (open == std::string::npos) return false;
    out->name = trim(std::string_view(d).substr(4, open - 4));
    size_t close = 0;
    for (std::string p : args_of(d, open, &close)) {
        if (const size_t c = p.find(':'); c != std::string::npos) p.resize(c);
        if (const size_t e = p.find('='); e != std::string::npos) p.resize(e);
        p = trim(p);
        if (p.empty() || p == "self" || p == "cls" || p == "/" || p == "*") continue;
        out->params.push_back(p);
    }
    if (close == std::string::npos) return false;
    const std::string rest = d.substr(close + 1);
    if (const size_t arrow = rest.find("->"); arrow != std::string::npos) {
        const std::string t = trim(std::string_view(rest).substr(arrow + 2, rest.rfind(':') - arrow - 2));
        out->returns = t != "None" && !t.empty();
    } else {  // (no annotation: whether its body returns a value)
        for (size_t at = body.find("return"); at != std::string_view::npos; at = body.find("return", at + 6)) {
            const bool word = (at == 0 || !word_char(body[at - 1])) && (at + 6 >= body.size() || !word_char(body[at + 6]));
            size_t v = at + 6;
            while (v < body.size() && body[v] == ' ') ++v;
            if (word && v < body.size() && body[v] != '\n' && body[v] != '#' && body.compare(v, 4, "None") != 0) out->returns = true;
        }
    }
    for (size_t at = body.find("raise "); at != std::string_view::npos; at = body.find("raise ", at + 6))
        if (at == 0 || !word_char(body[at - 1])) out->raises = true;
    return true;
}

bool docstub_python_def(std::string_view text, PyDefSpan* out) {
    *out = {};
    const size_t indent = std::min(text.find_first_not_of(" \t"), text.size());
    if (!text.substr(indent).starts_with("def ") && !text.substr(indent).starts_with("async def ")) return false;
    // A statement at a time (its brackets, strings and "\\" line ends gone
    // past): the first is the def's own, the body those further in than it.
    size_t at = 0, line = 0;
    bool first = true;
    while (at < text.size()) {
        const size_t start = at;
        const size_t in = std::min(text.find_first_not_of(" \t", at), text.size()) - at;
        const char lead = start + in < text.size() ? text[start + in] : '\n';
        const bool blank = lead == '\n' || lead == '\r', comment = lead == '#';
        if (!first && !blank && !comment && in <= indent) break;
        std::string code;  // (without its comments, a blank for each line's end)
        int depth = 0;
        for (bool over = false; at < text.size() && !over;) {
            const char c = text[at];
            if (c == '#') {
                at = std::min(text.find('\n', at), text.size());
            } else if (c == '"' || c == '\'') {
                const bool three = text.substr(at, 3) == std::string(3, c);
                const std::string_view quote = text.substr(at, three ? 3 : 1);
                const size_t from = at;
                for (at += quote.size(); at < text.size() && text.substr(at, quote.size()) != quote; ++at) {
                    if (!three && text[at] == '\n') break;  // (left open: it ends with its line)
                    if (text[at] == '\\' && at + 1 < text.size()) ++at;
                    if (text[at] == '\n') ++line;
                }
                if (at < text.size() && text[at] != '\n') at += quote.size();
                at = std::min(at, text.size());
                code += text.substr(from, at - from);
            } else if (c == '\n') {
                over = depth == 0 && !trim(code).ends_with('\\');
                if (!over) {
                    ++line;
                    if (trim(code).ends_with('\\')) code.resize(code.rfind('\\'));
                    code += ' ';
                }
                ++at;
            } else {
                if (c == '(' || c == '[' || c == '{') ++depth;
                else if ((c == ')' || c == ']' || c == '}') && depth > 0) --depth;
                code += c;
                ++at;
            }
        }
        if (first) {
            out->def = trim(code);
            out->colon = line;
            out->end = line + 1;
            if (depth > 0 || !out->def.ends_with(':')) return false;
            first = false;
        } else if (!blank && (!comment || in > indent)) {
            out->end = line + 1;
        }
        ++line;
    }
    return !first;
}

bool docstub_matlab(std::string_view line, DocSig* out) {
    *out = {};
    std::string l = trim(line);
    if (!l.starts_with("function")) return false;
    l = trim(std::string_view(l).substr(8));
    if (const size_t eq = l.find('='); eq != std::string::npos && l.find('(') > eq) {
        std::string outs = trim(std::string_view(l).substr(0, eq));
        if (outs.starts_with('[')) outs = outs.substr(1, outs.rfind(']') == std::string::npos ? std::string::npos : outs.rfind(']') - 1);
        std::string w;
        for (const char c : outs + " ") {
            if (word_char(c) || c == '~') w += c;
            else if (!w.empty()) out->outputs.push_back(w), w.clear();
        }
        l = trim(std::string_view(l).substr(eq + 1));
    }
    const size_t open = l.find('(');
    out->name = trim(std::string_view(l).substr(0, open));
    if (out->name.empty()) return false;
    if (open != std::string::npos)
        for (const std::string& p : args_of(l, open, nullptr))
            if (!p.empty() && p != "~") out->params.push_back(p);
    out->returns = !out->outputs.empty();
    return true;
}

std::string docstub_text(std::string_view lang, const DocSig& s, std::string_view style) {
    int stop = 1;
    auto tab = [&](std::string_view hint) { return "${" + std::to_string(stop++) + ":" + std::string(hint) + "}"; };
    std::string t;
    if (lang == "python") {
        t = "\"\"\"" + tab("Summary.") + "\n";
        if (style == "sphinx") {
            if (!s.params.empty() || s.returns) t += "\n";
            for (const std::string& p : s.params) t += ":param " + p + ": " + tab("") + "\n";
            if (s.returns) t += ":return: " + tab("") + "\n";
            if (s.raises) {
                t += ":raises " + tab("Exception");
                t += ": " + tab("") + "\n";
            }
        } else if (style == "numpy") {
            if (!s.params.empty()) {
                t += "\nParameters\n----------\n";
                for (const std::string& p : s.params) {
                    t += p + " : " + tab("type");
                    t += "\n    " + tab("Description.") + "\n";
                }
            }
            if (s.returns) {
                t += "\nReturns\n-------\n" + tab("type");
                t += "\n    " + tab("Description.") + "\n";
            }
            if (s.raises) {
                t += "\nRaises\n------\n" + tab("Exception");
                t += "\n    " + tab("When.") + "\n";
            }
        } else {  // google
            if (!s.params.empty()) {
                t += "\nArgs:\n";
                for (const std::string& p : s.params) t += "    " + p + ": " + tab("Description.") + "\n";
            }
            if (s.returns) t += "\nReturns:\n    " + tab("Description.") + "\n";
            if (s.raises) {
                t += "\nRaises:\n    " + tab("Exception");
                t += ": " + tab("When.") + "\n";
            }
        }
        return t + "\"\"\"$0";
    }
    if (lang == "matlab") {
        std::string up = s.name;
        for (char& c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        std::string args;
        for (const std::string& p : s.params) {
            std::string u = p;
            for (char& c : u) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            args += (args.empty() ? "" : ", ") + u;
        }
        t = "%" + up + " " + tab("One line: what it does.") + "\n";
        t += "%   " + (s.outputs.empty() ? std::string() : (s.outputs.size() == 1 ? s.outputs[0] : "[" + [&] {
                 std::string o;
                 for (const std::string& x : s.outputs) o += (o.empty() ? "" : ", ") + x;
                 return o;
             }() + "]") + " = ") + up + "(" + args + ") " + tab("More about it.") + "\n";
        if (!s.params.empty()) {
            t += "%\n%   Inputs:\n";
            for (const std::string& p : s.params) t += "%     " + p + " - " + tab("") + "\n";
        }
        if (!s.outputs.empty()) {
            t += "%\n%   Outputs:\n";
            for (const std::string& o : s.outputs) t += "%     " + o + " - " + tab("") + "\n";
        }
        t.pop_back();
        return t + "$0";
    }
    if (lang == "rust") {
        t = "/// " + tab("Summary.") + "\n";
        if (!s.params.empty()) {
            t += "///\n/// # Arguments\n///\n";
            for (const std::string& p : s.params) t += "/// * `" + p + "` - " + tab("") + "\n";
        }
        if (s.returns && !s.raises) t += "///\n/// # Returns\n///\n/// " + tab("Description.") + "\n";
        if (s.raises) t += "///\n/// # Errors\n///\n/// " + tab("When it fails.") + "\n";
        if (s.unsafe) t += "///\n/// # Safety\n///\n/// " + tab("What the caller must see to.") + "\n";
        t.pop_back();
        return t + "$0";
    }
    if (lang == "javascript" || lang == "typescript" || lang == "java") {
        const auto type = [&](std::string_view hint) { return lang == "javascript" ? "{" + tab(hint) + "} " : std::string(); };
        const auto named = [](const std::string& n) {  // (a $ is a name's here, a stop's in a snippet)
            std::string x;
            for (const char c : n) x += c == '$' ? std::string("\\$") : std::string(1, c);
            return x;
        };
        t = "/**\n * " + tab("Summary.") + "\n";
        if (!s.params.empty() || !s.types.empty() || !s.throws.empty() || s.returns || s.raises) t += " *\n";
        for (const std::string& p : s.types) t += " * @param <" + named(p) + "> " + tab("") + "\n";
        for (const std::string& p : s.params) {
            const bool rest = p.starts_with("...");
            t += " * @param " + type(rest ? "...*" : "*");
            t += named(rest ? p.substr(3) : p) + " " + tab("") + "\n";
        }
        if (s.returns) {
            t += lang == "java" ? " * @return " : " * @returns ";
            t += type("*");
            t += tab("") + "\n";
        }
        if (s.raises) {
            t += " * @throws ";
            t += type("Error");
            t += tab("") + "\n";
        }
        for (const std::string& x : s.throws) t += " * @throws " + named(x) + " " + tab("") + "\n";
        return t + " */$0";
    }
    // Doxygen (C, C++ and the like)
    t = "/**\n * @brief " + tab("Summary.") + "\n";
    if (!s.params.empty() || s.returns) t += " *\n";
    for (const std::string& p : s.params) t += " * @param " + p + " " + tab("") + "\n";
    if (s.returns) t += " * @return " + tab("") + "\n";
    return t + " */$0";
}

}  // namespace blit
