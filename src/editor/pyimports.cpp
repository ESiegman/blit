#include "pyimports.hpp"

#include <cctype>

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

// A line's code: its bytes up to a comment, strings blanked (their quotes
// kept), so that what is searched is code alone. `quote`: a triple-quoted
// string open from the line before (its quote), and after.
std::string code_of(std::string_view l, char* quote) {
    std::string out(l);
    for (size_t k = 0; k < out.size(); ++k) {
        if (*quote) {
            if (out.compare(k, 3, std::string(3, *quote)) == 0) {
                *quote = 0;
                k += 2;
            } else {
                out[k] = ' ';
            }
            continue;
        }
        const char c = out[k];
        if (c == '#') {
            out.resize(k);
            break;
        }
        if (c == '"' || c == '\'') {
            if (out.compare(k, 3, std::string(3, c)) == 0) {
                *quote = c;
                k += 2;
                continue;
            }
            for (++k; k < out.size() && out[k] != c; ++k) {
                if (out[k] == '\\' && k + 1 < out.size()) out[k++] = ' ';
                out[k] = ' ';
            }
        }
    }
    return out;
}

// A dotted name at `at` in `s` (after spaces): where it starts, and it.
size_t dotted(const std::string& s, size_t at, std::string* name) {
    while (at < s.size() && (s[at] == ' ' || s[at] == '\t')) ++at;
    size_t e = at;
    while (e < s.size() && (ident(s[e]) || s[e] == '.')) ++e;
    *name = s.substr(at, e - at);
    return at;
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
    std::vector<std::string> lines;
    for (size_t at = 0; at <= text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        lines.emplace_back(text.substr(at, nl - at));
        at = nl + 1;
    }
    std::vector<std::string> code(lines.size());
    char quote = 0;
    for (size_t i = 0; i < lines.size(); ++i) code[i] = code_of(lines[i], &quote);
    bool bound = false;  // (it imports `from` by its leaf, not as another name: the leaf's uses follow)
    bool whole = false;  // (it imports `from` itself, by its whole name: its uses, "from.x", follow)
    std::vector<bool> imports(lines.size(), false);
    for (size_t i = 0; i < lines.size(); ++i) {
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
                    if (name == from && s.compare(after, 3, "as ") != 0) whole = true;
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
            // (from .x import: in the module's own package, where it is known.)
            const std::string absolute = dots == 0 ? name : dots == 1 && !self.empty() ? (self_pkg.empty() ? name.substr(1) : self_pkg + (name.size() > 1 ? name : std::string())) : std::string();
            if (dots == 0 && under(name, from)) {
                out.push_back({static_cast<u32>(i), static_cast<u32>(start), static_cast<u32>(from.size()), to});
                continue;
            }
            if (dots == 1 && name.size() > 1 && under(absolute, from) && from_parent == to_parent) {  // (.old: .new, the same package's)
                out.push_back({static_cast<u32>(i), static_cast<u32>(start + 1), static_cast<u32>(from_leaf.size()), to_leaf});
                continue;
            }
            // from parent import leaf: the leaf renamed, where the parent is the same.
            if (absolute != from_parent || from_parent != to_parent) continue;
            const size_t imp = s.find(" import ", start + name.size());
            if (imp == std::string::npos) continue;
            const bool open = s.find('(', imp) != std::string::npos && s.find(')', imp) == std::string::npos;
            for (size_t j = i; j < lines.size(); ++j) {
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
    if (whole)  // its uses: "from." in the code, not part of a longer name
        for (size_t i = 0; i < lines.size(); ++i) {
            if (imports[i]) continue;
            const std::string& s = code[i];
            for (size_t k = s.find(from + "."); k != std::string::npos; k = s.find(from + ".", k + 1))
                if (k == 0 || (!ident(s[k - 1]) && s[k - 1] != '.')) out.push_back({static_cast<u32>(i), static_cast<u32>(k), static_cast<u32>(from.size()), to});
        }
    if (bound)  // the leaf's uses: a name of its own (not "x.leaf", nor "leaf=" in a call)
        for (size_t i = 0; i < lines.size(); ++i) {
            if (imports[i]) continue;
            const std::string& s = code[i];
            for (size_t k = 0; k < s.size();) {
                while (k < s.size() && !ident(s[k])) ++k;
                size_t e = k;
                while (e < s.size() && ident(s[e])) ++e;
                size_t after = e;
                while (after < s.size() && s[after] == ' ') ++after;
                const bool keyword = after < s.size() && s[after] == '=' && (after + 1 >= s.size() || s[after + 1] != '=');
                if (e - k == from_leaf.size() && s.compare(k, e - k, from_leaf) == 0 && (k == 0 || s[k - 1] != '.') && !keyword)
                    out.push_back({static_cast<u32>(i), static_cast<u32>(k), static_cast<u32>(from_leaf.size()), to_leaf});
                k = e;
            }
        }
    return out;
}

}  // namespace blit
