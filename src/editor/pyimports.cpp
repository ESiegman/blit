#include "pyimports.hpp"

#include <algorithm>
#include <cctype>
#include <optional>

namespace blit {

namespace {

bool ident(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }

std::string parent(const std::string& m) {
    const size_t dot = m.rfind('.');
    return dot == std::string::npos ? std::string() : m.substr(0, dot);
}

std::string leaf(const std::string& m) { return m.substr(m.rfind('.') == std::string::npos ? 0 : m.rfind('.') + 1); }

// `name` is `from`, or under it ("from.x"): how much of it is `from`'s.
bool under(std::string_view name, const std::string& from) { return name == from || (name.starts_with(from) && name.size() > from.size() && name[from.size()] == '.'); }

// A text's code: of the same length, its comments and what its strings say
// blanked (their quotes and the ends of lines kept), so that what is
// searched is code alone. An f-string's expressions are code ("{x.y:>{w}}":
// x.y and w), at any depth.
class CodeOnly {
public:
    explicit CodeOnly(std::string_view text) : s_(text) {
        while (k_ < s_.size()) code(false, 0);
    }
    std::string take() { return std::move(s_); }

private:
    static constexpr int kDeep = 50;  // (strings in expressions in strings: past this, all of one is text)

    void blank() {
        if (s_[k_] != '\n') s_[k_] = ' ';
        ++k_;
    }

    // Code to its end; or, `in_string`, an expression to the } it ends in
    // (left there), what is after its ! or : (conversion, format) blanked.
    void code(bool in_string, int deep) {
        int open = 0;
        while (k_ < s_.size()) {
            const char c = s_[k_];
            const char next = k_ + 1 < s_.size() ? s_[k_ + 1] : '\0';
            if (c == '#') {
                while (k_ < s_.size() && s_[k_] != '\n') blank();
            } else if (c == '"' || c == '\'') {
                string(deep);
            } else if (in_string && open == 0 && c == '}') {
                return;
            } else if (in_string && open == 0 && c == '!' && next != '=') {
                while (k_ < s_.size() && s_[k_] != ':' && s_[k_] != '}' && s_[k_] != '\n') blank();
            } else if (in_string && open == 0 && c == ':') {
                ++k_;
                return text('}', false, deep < kDeep, false, deep);
            } else if (in_string && open == 0 && c == '=' && shows()) {
                blank();
            } else {
                if (c == '(' || c == '[' || c == '{') ++open;
                else if (c == ')' || c == ']' || c == '}') --open;
                ++k_;
            }
        }
    }

    // Whether the = here is the last of an expression ("{x=}", "{x = !r}": its text shown with its value).
    bool shows() const {
        const size_t e = s_.find_first_not_of(" \t", k_ + 1);
        return e != std::string::npos && (s_[e] == '}' || s_[e] == ':' || s_[e] == '!') && s_[k_ - 1] != '=';
    }

    // A string, from its quote (what is before it says which kind).
    void string(int deep) {
        bool raw = false, f = false;
        size_t p = k_;
        while (p > 0 && k_ - p < 2 && std::isalpha(static_cast<unsigned char>(s_[p - 1]))) --p;
        if (p == 0 || !ident(s_[p - 1]))
            for (size_t i = p; i < k_; ++i) {
                const int c = std::tolower(static_cast<unsigned char>(s_[i]));
                raw |= c == 'r', f |= c == 'f' || c == 't';  // (t: a template's, 3.14)
            }
        const char quote = s_[k_];
        const bool triple = s_.compare(k_, 3, std::string(3, quote)) == 0;
        k_ += triple ? 3 : 1;
        text(quote, triple, f && deep < kDeep, raw, deep);
    }

    // What a string says, to its closing quote and past it; or a format, to
    // the } it ends in (`end`: left there).
    void text(char end, bool triple, bool f, bool raw, int deep) {
        while (k_ < s_.size()) {
            const char c = s_[k_];
            if (c == end && (!triple || s_.compare(k_, 3, std::string(3, end)) == 0)) {
                k_ += end == '}' ? 0 : triple ? 3 : 1;
                return;
            }
            if (c == '\n' && !triple) return;  // (not closed on its line)
            if (c == '\\' && k_ + 1 < s_.size()) {
                blank();
                if (f && s_[k_] == '{') continue;
                const bool named = f && !raw && s_[k_] == 'N' && k_ + 1 < s_.size() && s_[k_ + 1] == '{';  // (\N{DASH})
                blank();
                while (named && k_ < s_.size() && s_[k_] != '}' && s_[k_] != '\n') blank();
                if (named && k_ < s_.size()) blank();
                continue;
            }
            if (f && c == '{') {
                if (end != '}' && k_ + 1 < s_.size() && s_[k_ + 1] == '{') {
                    blank(), blank();
                    continue;
                }
                ++k_;
                code(true, deep + 1);
                if (k_ < s_.size() && s_[k_] == '}') ++k_;
                continue;
            }
            blank();
        }
    }

    std::string s_;
    size_t k_ = 0;
};

// A dotted name at `at` in `s` (after spaces): where it starts, and it.
size_t dotted(const std::string& s, size_t at, std::string* name) {
    while (at < s.size() && (s[at] == ' ' || s[at] == '\t')) ++at;
    size_t e = at;
    while (e < s.size() && (ident(s[e]) || s[e] == '.')) ++e;
    *name = s.substr(at, e - at);
    return at;
}

// Where in a text's code (CodeOnly's) a name is a function's parameter and
// not what the module calls so: in the def's or lambda's list, but for its
// defaults and annotations, and in its body.
class Params {
public:
    Params(const std::string& code, std::string_view name) : s_(code), name_(name), deep_(code.size() + 1, 0), hidden_(code.size() + 1, false) {
        int d = 0;
        for (size_t i = 0; i < s_.size(); ++i) {
            if (closes(s_[i]) && d > 0) --d;
            deep_[i] = d;
            if (opens(s_[i])) ++d;
        }
        deep_[s_.size()] = d;
        for (size_t k = 0; k < s_.size();) {
            const size_t e = word(k);
            if (e == k) {
                ++k;
                continue;
            }
            const std::string_view w = std::string_view(s_).substr(k, e - k);
            if (w == "def") def(k, e);
            else if (w == "lambda") lambda(e);
            k = e;
        }
    }
    bool hidden(size_t at) const { return hidden_[at]; }
    bool in_brackets(size_t at) const { return deep_[at] > 0; }

private:
    static bool opens(char c) { return c == '(' || c == '[' || c == '{'; }
    static bool closes(char c) { return c == ')' || c == ']' || c == '}'; }
    size_t word(size_t k) const {
        while (k < s_.size() && ident(s_[k])) ++k;
        return k;
    }
    void hide(size_t from, size_t to) { std::fill(hidden_.begin() + static_cast<std::ptrdiff_t>(from), hidden_.begin() + static_cast<std::ptrdiff_t>(std::min(to, s_.size())), true); }

    // A list of parameters from `k`, each at the depth `d`, to what ends it
    // (its end given): whether the name is one, that place hidden.
    bool list(size_t k, int d, char end, size_t* at) {
        bool has = false, first = true;
        int lambdas = 0;  // (in a default: its own : ends nothing)
        for (; k < s_.size(); ++k) {
            const char c = s_[k];
            if (deep_[k] < d || (deep_[k] == d && c == end && !lambdas)) break;
            if (deep_[k] > d) continue;
            if (c == ':' && lambdas) --lambdas;
            else if (c == ',' && !lambdas) first = true;
            else if (ident(c)) {
                const size_t e = word(k);
                const std::string_view w = std::string_view(s_).substr(k, e - k);
                if (w == "lambda") ++lambdas;
                else if (first && w == name_) has = true, hide(k, e);
                first = false;
                k = e - 1;
            }
        }
        *at = k;
        return has;
    }

    void def(size_t k, size_t e) {
        const int d = deep_[k];
        while (e < s_.size() && (deep_[e] > d || s_[e] != '(')) {
            if (deep_[e] == d && s_[e] == '\n') return;  // (no list: not a function)
            ++e;
        }
        size_t at = e;
        if (e >= s_.size() || !list(e + 1, d + 1, '\0', &at)) return;
        while (at < s_.size() && (deep_[at] > d || s_[at] != ':')) ++at;  // (past what it returns)
        if (at < s_.size()) hide(at + 1, body(line_of(k), at + 1));
    }

    size_t line_of(size_t k) const { return k == 0 ? 0 : s_.rfind('\n', k - 1) + 1; }

    // Where the body of the def on the line at `line` ends: its line's end,
    // or the first line no further in than it.
    size_t body(size_t line, size_t k) const {
        const size_t in = s_.find_first_not_of(" \t", line) - line;
        bool more = true;  // (nothing after the : yet)
        while (k < s_.size()) {
            const char c = s_[k];
            if ((c == '"' || c == '\'') && s_.compare(k, 3, std::string(3, c)) == 0) {  // (its lines are not the code's)
                const size_t end = s_.find(std::string(3, c), k + 3);
                if (end == std::string::npos) return s_.size();
                k = end + 3, more = false;
                continue;
            }
            if (c != '\n' || deep_[k] > deep_[line] || (k > 0 && s_[k - 1] == '\\')) {
                more &= c == ' ' || c == '\t' || c == '\r' || c == '\n';
                ++k;
                continue;
            }
            if (!more) return k;
            const size_t next = s_.find_first_not_of(" \t\r\n", k);
            if (next == std::string::npos) return s_.size();
            break;
        }
        // (Line after line, those within brackets or a string part of the one they began on.)
        for (bool start = true; k < s_.size();) {
            const char c = s_[k];
            if (start && c != ' ' && c != '\t' && c != '\r' && c != '\n') {
                if (k - line_of(k) <= in) return line_of(k);
                start = false;
            }
            if ((c == '"' || c == '\'') && s_.compare(k, 3, std::string(3, c)) == 0) {
                const size_t end = s_.find(std::string(3, c), k + 3);
                if (end == std::string::npos) return s_.size();
                k = end + 3;
                continue;
            }
            if (c == '\n' && deep_[k] <= deep_[line] && (k == 0 || s_[k - 1] != '\\')) start = true;
            ++k;
        }
        return s_.size();
    }

    void lambda(size_t e) {
        const int d = deep_[e];
        size_t at = e;
        if (!list(e, d, ':', &at) || at >= s_.size() || s_[at] != ':') return;
        size_t k = at + 1;
        int lambdas = 0;
        for (; k < s_.size() && deep_[k] >= d; ++k) {
            const char c = s_[k];
            if (deep_[k] > d) continue;
            if (c == ',' || (c == '\n' && d == 0 && s_[k - 1] != '\\') || (c == ':' && !lambdas)) break;
            if (c == ':') --lambdas;
            if (ident(c)) {
                const size_t w = word(k);
                lambdas += std::string_view(s_).substr(k, w - k) == "lambda";
                k = w - 1;
            }
        }
        hide(at + 1, k);
    }

    const std::string& s_;
    std::string_view name_;
    std::vector<int> deep_;  // (how many brackets each place is in; a bracket itself, those around it)
    std::vector<bool> hidden_;
};

// Whether a name that ends at `e` is given a value there ("x = 1", or "x=1" in a call).
bool assigned(const std::string& s, size_t e) {
    while (e < s.size() && s[e] == ' ') ++e;
    return e < s.size() && s[e] == '=' && (e + 1 >= s.size() || s[e + 1] != '=');
}

}  // namespace

std::string python_module_name(const std::string& root, const std::string& path) {
    if (!path.starts_with(root + "/")) return {};
    std::string rel = path.substr(root.size() + 1);
    if (rel.ends_with("/")) rel.pop_back();
    if (rel.starts_with("src/")) rel = rel.substr(4);
    if (rel.ends_with("/__init__.py")) rel.resize(rel.size() - 12);
    else if (rel.ends_with(".py")) rel.resize(rel.size() - 3);
    for (char& c : rel) {
        if (c == '/') c = '.';
        else if (!ident(c)) return {};
    }
    return rel;
}

std::vector<PyImportEdit> python_import_edits(std::string_view text, const std::string& self, const std::string& from, const std::string& to) {
    std::vector<PyImportEdit> out;
    if (from.empty() || to.empty() || from == to) return out;
    const std::string from_parent = parent(from), to_parent = parent(to), from_leaf = leaf(from), to_leaf = leaf(to);
    const std::string self_pkg = parent(self);
    const std::string only = CodeOnly(text).take();
    std::vector<std::string> code;
    std::vector<size_t> starts;  // (where each line does in the text)
    for (size_t at = 0; at <= only.size();) {
        const size_t nl = std::min(only.find('\n', at), only.size());
        starts.push_back(at);
        code.push_back(only.substr(at, nl - at));
        at = nl + 1;
    }
    bool bound = false;  // (it imports `from` by its leaf, not as another name: the leaf's uses follow)
    bool whole = false;  // (it imports `from` itself, or one under it, by its whole name: its uses, "from.x", follow)
    std::vector<bool> imports(code.size(), false);
    for (size_t i = 0; i < code.size(); ++i) {
        const std::string& s = code[i];
        size_t at = s.find_first_not_of(" \t");
        if (at == std::string::npos) continue;
        if (s.compare(at, 7, "import ") == 0) {  // import a.b [as c], d
            imports[i] = true;
            for (size_t k = at + 7; k < s.size();) {
                std::string name;
                const size_t start = dotted(s, k, &name);
                size_t e = start + name.size();
                if (under(name, from)) {
                    out.push_back({static_cast<u32>(i), static_cast<u32>(start), static_cast<u32>(from.size()), to});
                    size_t after = e;
                    while (after < s.size() && s[after] == ' ') ++after;
                    if (s.compare(after, 3, "as ") != 0) whole = true;
                }
                const size_t comma = s.find(',', e);
                if (comma == std::string::npos) break;
                k = comma + 1;
            }
        } else if (s.compare(at, 5, "from ") == 0) {  // from a.b import c, d (or, over lines, in brackets)
            imports[i] = true;
            std::string name;
            const size_t start = dotted(s, at + 5, &name);
            size_t dots = 0;
            while (dots < name.size() && name[dots] == '.') ++dots;
            if (dots == 0 && under(name, from)) {
                out.push_back({static_cast<u32>(i), static_cast<u32>(start), static_cast<u32>(from.size()), to});
                continue;
            }
            // (from .x, from ..x: in the package each dot after the first goes one up from, where the module's own is known.)
            std::string package = self_pkg;
            bool known = dots == 0 || !self.empty();
            for (size_t up = 1; up < dots && known; ++up) known = !package.empty(), package = parent(package);
            if (!known) continue;
            const std::string rest = name.substr(dots);
            const std::string absolute = dots == 0 ? name : package.empty() || rest.empty() ? package + rest : package + "." + rest;
            if (dots > 0 && under(absolute, from) && !under(package, from)) {  // (.a.old: .a.new; not one within what is renamed, which says nothing of its name)
                const size_t base = package.empty() ? 0 : package.size() + 1;
                const u32 len = static_cast<u32>(from.size() - base);
                if (package.empty() || (under(to, package) && to != package)) out.push_back({static_cast<u32>(i), static_cast<u32>(start + dots), len, to.substr(base)});
                else out.push_back({static_cast<u32>(i), static_cast<u32>(start), static_cast<u32>(dots) + len, to});  // (it has left the package: by its whole name)
                continue;
            }
            // from parent import leaf: the leaf renamed, where the parent is the same.
            if (absolute != from_parent || from_parent != to_parent) continue;
            const size_t imp = s.find(" import ", start + name.size());
            if (imp == std::string::npos) continue;
            const bool open = s.find('(', imp) != std::string::npos && s.find(')', imp) == std::string::npos;
            for (size_t j = i; j < code.size(); ++j) {
                const std::string& t = code[j];
                for (size_t k = j == i ? imp + 8 : 0; k < t.size();) {
                    while (k < t.size() && !ident(t[k])) ++k;
                    size_t e = k;
                    while (e < t.size() && ident(t[e])) ++e;
                    if (e > k && t.compare(k, e - k, from_leaf) == 0 && e - k == from_leaf.size() && (k == 0 || t[k - 1] != '.')) {
                        out.push_back({static_cast<u32>(j), static_cast<u32>(k), static_cast<u32>(from_leaf.size()), to_leaf});
                        size_t after = e;
                        while (after < t.size() && t[after] == ' ') ++after;
                        if (t.compare(after, 3, "as ") != 0) bound = true;
                    }
                    // (as x: x is its own name, not the module's)
                    if (t.compare(k, e - k, "as") == 0 && e - k == 2) {
                        k = e;
                        while (k < t.size() && !ident(t[k])) ++k;
                        while (k < t.size() && ident(t[k])) ++k;
                        continue;
                    }
                    k = e;
                }
                if (!open || code[j].find(')') != std::string::npos) break;
                imports[j] = true;
            }
        }
    }
    if (!whole && !bound) return out;
    const std::string name = whole ? from.substr(0, from.find('.')) : from_leaf;
    const Params params(only, name);
    std::optional<Params> leaf_params;  // (both ways, of a module in a package: the leaf's own)
    if (whole && bound && name != from_leaf) leaf_params.emplace(only, from_leaf);
    // (Whether what is at k, ending at e, is another thing of that name: a parameter, or an argument given by it, "x=1" in a call.)
    const auto other = [&](const Params& p, size_t line, size_t k, size_t e) { return p.hidden(starts[line] + k) || (p.in_brackets(starts[line] + k) && assigned(code[line], e)); };
    if (whole)  // its uses: "from." in the code (or `from` itself, not as "from=" in a call), not part of a longer name
        for (size_t i = 0; i < code.size(); ++i) {
            if (imports[i]) continue;
            const std::string& s = code[i];
            for (size_t k = s.find(from); k != std::string::npos; k = s.find(from, k + 1)) {
                const size_t e = k + from.size();
                if ((k == 0 || (!ident(s[k - 1]) && s[k - 1] != '.')) && (e >= s.size() || !ident(s[e])) && !other(params, i, k, e))
                    out.push_back({static_cast<u32>(i), static_cast<u32>(k), static_cast<u32>(from.size()), to});
            }
        }
    if (bound && !(whole && from == from_leaf))  // the leaf's uses: a name of its own (not "x.leaf", nor "leaf=" in a call)
        for (size_t i = 0; i < code.size(); ++i) {
            if (imports[i]) continue;
            const std::string& s = code[i];
            for (size_t k = 0; k < s.size();) {
                while (k < s.size() && !ident(s[k])) ++k;
                size_t e = k;
                while (e < s.size() && ident(s[e])) ++e;
                if (e - k == from_leaf.size() && s.compare(k, e - k, from_leaf) == 0 && (k == 0 || s[k - 1] != '.') && !other(leaf_params ? *leaf_params : params, i, k, e))
                    out.push_back({static_cast<u32>(i), static_cast<u32>(k), static_cast<u32>(from_leaf.size()), to_leaf});
                k = e;
            }
        }
    return out;
}

}  // namespace blit
