#pragma once
// What a GPU kernel does with the memory it is given, read from the
// compiler's own text for the GPU: LLVM's IR (HIP, and CUDA by clang) or
// PTX (CUDA by nvcc). For each pointer among its parameters, those inside a
// struct or a lambda too, and each managed variable it names: whether it is
// read, written or both, and at which source line. Part of blit's race
// recorder (blit_gpurace.cpp), compiled into the program under test, so it
// needs no more than C++17 and its library; tests/gpurace_test.cpp reads
// what the real compilers wrote with it.
//
// It is no compiler: a value is followed from the parameter through whatever
// is worked out from it, whichever operation that is, and a pointer that
// goes where it cannot be followed (a call) counts as read and written.
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace blit_gpurace {

struct Place {
    std::string file;
    unsigned line = 0;
};

// One pointer a kernel is given.
struct Touch {
    int arg = 0;         // the parameter (-1: the variable named `global`)
    unsigned offset = 0; // of the pointer in it, bytes (a struct's member)
    std::string global;
    bool read = false, write = false, atomic = false;  // (atomic: every access that was seen is one)
    Place read_at, write_at;
};

using Kernels = std::map<std::string, std::vector<Touch>>;

namespace code {

inline std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.remove_prefix(1);
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.remove_suffix(1);
    return s;
}
inline bool has(std::string_view s, std::string_view what) { return s.find(what) != s.npos; }
inline bool starts(std::string_view s, std::string_view what) { return s.substr(0, what.size()) == what; }
inline bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '$'; }

// A list cut at its commas, those inside brackets and quotes left.
inline std::vector<std::string_view> pieces(std::string_view s) {
    std::vector<std::string_view> out;
    int depth = 0;
    bool quoted = false;
    size_t from = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        const char c = i < s.size() ? s[i] : ',';
        if (c == '"') quoted = !quoted;
        if (quoted && i < s.size()) continue;
        if (c == '(' || c == '[' || c == '{' || c == '<') ++depth;
        if (c == ')' || c == ']' || c == '}' || c == '>') --depth;
        if (i == s.size() || (c == ',' && depth == 0)) {
            if (const std::string_view p = trim(s.substr(from, i - from)); !p.empty()) out.push_back(p);
            from = i + 1;
        }
    }
    return out;
}
// The bracket that ends the one at `open`.
inline size_t closes(std::string_view s, size_t open) {
    int depth = 0;
    bool quoted = false;
    for (size_t i = open; i < s.size(); ++i) {
        if (s[i] == '"') quoted = !quoted;
        if (quoted) continue;
        if (s[i] == '(' || s[i] == '[' || s[i] == '{') ++depth;
        if ((s[i] == ')' || s[i] == ']' || s[i] == '}') && --depth == 0) return i;
    }
    return s.npos;
}
// The names in a text that start with `mark` ('%', '@' or '!'), in order.
inline std::vector<std::string> names(std::string_view s, char mark) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != mark) continue;
        size_t e = i + 1;
        if (e < s.size() && s[e] == '"') e = std::min(s.find('"', e + 1), s.size() - 1) + 1;
        else while (e < s.size() && word_char(s[e])) ++e;
        if (e > i + 1) out.emplace_back(s.substr(i, e - i));
        i = e - 1;
    }
    return out;
}
inline bool number(std::string_view s, long* out) {
    const std::string t(trim(s));
    char* e = nullptr;
    *out = std::strtol(t.c_str(), &e, 10);
    return !t.empty() && e == t.c_str() + t.size();
}
// A header of the compiler's or the vendor's, not the program's own code.
inline bool system_file(std::string_view f) {
    for (const std::string_view s : {"/opt/", "/usr/", "/lib"})
        if (starts(f, s)) return true;
    return f.empty() || has(f, "/lib/clang/") || has(f, "/targets/x86_64-linux/") || has(f, "/rocm/");
}

// Where a value came from: a pointer read out of a parameter, or the
// address of the parameter itself (one passed as a whole struct), at an
// offset. `deep` 0 the address, 1 the pointer.
struct Origin {
    int arg = 0;
    long offset = 0;
    int deep = 1;
    std::string global;
    bool operator<(const Origin& o) const { return std::tie(arg, offset, deep, global) < std::tie(o.arg, o.offset, o.deep, o.global); }
};
using Origins = std::set<Origin>;

class Kernel {
public:
    void access(const Origins& from, bool write, bool both, bool atomic, const Place& at) {
        for (const Origin& o : from) {
            if (o.deep != 1) continue;
            Touch* t = nullptr;
            for (Touch& x : touches)
                if (x.arg == o.arg && x.offset == static_cast<unsigned>(o.offset) && x.global == o.global) t = &x;
            if (!t) {
                touches.push_back({});
                t = &touches.back();
                t->arg = o.arg, t->offset = static_cast<unsigned>(o.offset), t->global = o.global, t->atomic = atomic;
            }
            t->atomic = t->atomic && atomic;
            if (write || both) {
                t->write = true;
                if (!t->write_at.line) t->write_at = at;
            }
            if (!write || both) {
                t->read = true;
                if (!t->read_at.line) t->read_at = at;
            }
        }
    }
    void add(const std::string& name, const Origins& from) {
        Origins& to = values[name];
        const size_t had = to.size();
        if (had < 16) to.insert(from.begin(), from.end());
        grew = grew || to.size() != had;
    }
    Origins of(const std::string& name) const {
        const auto at = values.find(name);
        return at == values.end() ? Origins() : at->second;
    }
    std::map<std::string, Origins> values;
    std::vector<Touch> touches;
    bool grew = false;
};

// ---- LLVM's IR

struct Ir {
    std::map<std::string, std::string, std::less<>> types, notes;  // "%struct.View": "{ ptr, ptr, i32 }"; "!12": what it says
    std::set<std::string> kernels;                                  // (named so by !nvvm.annotations)
    std::set<std::string> managed;                                  // "counter", of those with a "counter.managed"

    // A type's size and alignment, as both GPUs' targets lay it out.
    std::pair<long, long> size(std::string_view t, int depth = 0) const {
        t = trim(t);
        if (depth > 32) return {8, 8};
        if (starts(t, "ptr addrspace(3)") || starts(t, "ptr addrspace(5)")) return {4, 4};
        if (starts(t, "ptr") || (!t.empty() && t.back() == '*')) return {8, 8};
        if (!t.empty() && t[0] == 'i') {
            const long bits = std::atol(std::string(t.substr(1)).c_str());
            const long bytes = bits <= 8 ? 1 : bits <= 16 ? 2 : bits <= 32 ? 4 : bits <= 64 ? 8 : 16;
            return {bytes, bytes};
        }
        if (t == "half" || t == "bfloat") return {2, 2};
        if (t == "float") return {4, 4};
        if (t == "double") return {8, 8};
        if (!t.empty() && t[0] == '%') {
            const auto at = types.find(t);
            return at == types.end() ? std::pair<long, long>{8, 8} : size(at->second, depth + 1);
        }
        if (!t.empty() && (t[0] == '[' || (t[0] == '<' && t.size() > 1 && t[1] != '{'))) {
            const size_t x = t.find(" x ");
            if (x == t.npos) return {8, 8};
            const auto [one, align] = size(t.substr(x + 3, t.size() - x - 4), depth + 1);
            const long n = std::atol(std::string(t.substr(1, x - 1)).c_str());
            return {n * one, t[0] == '<' ? n * one : align};
        }
        long at = 0, most = 1;
        for (const std::string_view m : members(t)) {
            const auto [n, align] = size(m, depth + 1);
            const long a = t[0] == '<' ? 1 : align;
            at = (at + a - 1) / a * a + n;
            most = std::max(most, a);
        }
        return {(at + most - 1) / most * most, most};
    }
    static std::vector<std::string_view> members(std::string_view t) {
        const size_t open = t.find('{'), close = t.rfind('}');
        return open == t.npos || close == t.npos || close < open ? std::vector<std::string_view>() : pieces(t.substr(open + 1, close - open - 1));
    }
    // How far into a value of `type` the constant indices of a
    // getelementptr go; false: one of them is not a constant (the offset of
    // what holds it, then).
    bool walk(std::string_view type, const std::vector<std::string_view>& index, long* offset) const {
        std::string t(trim(type));
        for (size_t i = 0; i < index.size(); ++i) {
            const size_t space = index[i].rfind(' ');
            long n = 0;
            if (space == std::string_view::npos || !number(index[i].substr(space + 1), &n)) return false;
            if (i == 0) {
                *offset += n * size(t).first;
                continue;
            }
            while (!t.empty() && t[0] == '%') {
                const auto at = types.find(t);
                if (at == types.end()) return false;
                t = at->second;
            }
            if (t.empty()) return false;
            if (t[0] == '[') {
                const size_t x = t.find(" x ");
                if (x == t.npos) return false;
                t = std::string(trim(std::string_view(t).substr(x + 3, t.size() - x - 4)));
                *offset += n * size(t).first;
                continue;
            }
            const std::string own = t;
            const std::vector<std::string_view> all = members(own);
            if (n < 0 || static_cast<size_t>(n) >= all.size()) return false;
            long at = 0;
            for (size_t m = 0; m <= static_cast<size_t>(n); ++m) {
                const auto [bytes, align] = size(all[m]);
                const long a = own[0] == '<' ? 1 : align;
                at = (at + a - 1) / a * a;
                if (m == static_cast<size_t>(n)) break;
                at += bytes;
            }
            *offset += at;
            t = std::string(trim(all[static_cast<size_t>(n)]));
        }
        return true;
    }

    std::string_view field(std::string_view note, std::string_view key) const {
        const size_t at = note.find(std::string(key) + ": ");
        if (at == note.npos) return {};
        std::string_view v = note.substr(at + key.size() + 2);
        if (!v.empty() && v[0] == '"') return v.substr(1, std::min(v.find('"', 1), v.size()) - 1);
        size_t e = 0;
        while (e < v.size() && v[e] != ',' && v[e] != ')') ++e;
        return trim(v.substr(0, e));
    }
    std::string_view note(std::string_view id) const {
        const auto at = notes.find(id);
        return at == notes.end() ? std::string_view() : std::string_view(at->second);
    }
    // Where an instruction's "!dbg !12" is: in the kernel itself where it was
    // inlined there, further in while that is a header not the program's own.
    Place place(std::string_view line) const {
        const size_t d = line.rfind("!dbg !");
        if (d == line.npos) return {};
        size_t e = d + 6;
        while (e < line.size() && std::isdigit(static_cast<unsigned char>(line[e]))) ++e;
        std::vector<Place> chain;
        for (std::string_view at = line.substr(d + 5, e - d - 5); !at.empty() && chain.size() < 64;) {
            const std::string_view loc = note(at);
            Place p;
            p.line = static_cast<unsigned>(std::atol(std::string(field(loc, "line")).c_str()));
            std::string_view scope = note(field(loc, "scope")), file;
            for (int i = 0; i < 64 && !scope.empty() && (file = field(scope, "file")).empty(); ++i) scope = note(field(scope, "scope"));
            const std::string_view f = note(file), name = field(f, "filename"), dir = field(f, "directory");
            p.file = name.empty() || name[0] == '/' || dir.empty() ? std::string(name) : std::string(dir) + "/" + std::string(name);
            chain.push_back(p);
            at = field(loc, "inlinedAt");
        }
        for (size_t i = chain.size(); i-- > 0;)
            if (chain[i].line && !system_file(chain[i].file)) return chain[i];
        return chain.empty() ? Place() : chain.back();
    }
};

inline void read_ir_kernel(const Ir& ir, std::string_view head, const std::vector<std::string_view>& body, Kernels* out) {
    const size_t at = head.find('@');
    const size_t open = at == head.npos ? at : head.find('(', at);
    const size_t close = open == head.npos ? open : closes(head, open);
    if (close == head.npos) return;
    std::string name(head.substr(at + 1, open - at - 1));
    if (name.size() > 1 && name[0] == '"') name = name.substr(1, name.size() - 2);
    Kernel k;
    int arg = 0;
    for (const std::string_view p : pieces(head.substr(open + 1, close - open - 1))) {
        const std::vector<std::string> n = names(p, '%');
        if (!n.empty() && starts(p, "ptr")) k.add(n.back(), {{arg, 0, has(p, "byref(") || has(p, "byval(") ? 0 : 1, {}}});
        // (A struct in a register: its pointers are taken out by index.)
        ++arg;
    }
    // What a text's names come from; the managed variables it names too: the
    // variable is a pointer to the memory, "NAME.managed" the memory.
    const auto from = [&](std::string_view text) {
        Origins all;
        for (const std::string& n : names(text, '%')) {
            const Origins o = k.of(n);
            all.insert(o.begin(), o.end());
        }
        for (std::string g : names(text, '@')) {
            g.erase(0, 1);
            const bool memory = g.size() > 8 && g.compare(g.size() - 8, 8, ".managed") == 0;
            if (memory) g.resize(g.size() - 8);
            if (ir.managed.count(g)) all.insert({-1, 0, memory ? 1 : 0, g});
        }
        return all;
    };
    for (int pass = 0; pass < 8; ++pass) {
        k.grew = false;
        k.touches.clear();
        for (std::string_view line : body) {
            line = trim(line);
            if (line.empty() || line[0] == ';' || line[0] == '#') continue;
            std::string to;
            std::string_view op = line;
            if (line[0] == '%') {
                const size_t eq = line.find(" = ");
                if (eq == line.npos) continue;
                to = std::string(line.substr(0, eq)), op = trim(line.substr(eq + 3));
            }
            const size_t notes = op.find(", !");
            const std::string_view what = op.substr(0, notes);
            for (const std::string_view lead : {"tail ", "musttail ", "notail "})
                if (starts(op, lead)) op.remove_prefix(lead.size());
            if (starts(op, "load ")) {
                const std::vector<std::string_view> p = pieces(what);
                if (p.size() < 2) continue;
                Origins pointer;
                for (Origin o : from(p[1])) {
                    if (o.deep == 1) k.access({o}, false, false, has(op, "load atomic"), ir.place(line));
                    else if (has(p[0], " ptr") || has(p[0], " i64")) o.deep = 1, pointer.insert(o);
                }
                if (!pointer.empty()) k.add(to, pointer);
            } else if (starts(op, "store ")) {
                const std::vector<std::string_view> p = pieces(what);
                if (p.size() < 2) continue;
                k.access(from(p[1]), true, false, has(op, "store atomic"), ir.place(line));
                k.access(from(p[0]), false, true, false, ir.place(line));  // (kept somewhere: not followed)
            } else if (starts(op, "atomicrmw ") || starts(op, "cmpxchg ")) {
                const std::vector<std::string_view> p = pieces(what);
                if (!p.empty()) k.access(from(p[0]), false, true, true, ir.place(line));
            } else if (starts(op, "call ")) {
                const size_t f = what.find('@'), a = f == what.npos ? what.find('(') : what.find('(', f);
                const size_t z = a == what.npos ? a : closes(what, a);
                if (z == what.npos) continue;
                const std::string_view callee = f == what.npos ? std::string_view() : what.substr(f, a - f);
                const std::vector<std::string_view> p = pieces(what.substr(a + 1, z - a - 1));
                if (starts(callee, "@llvm.lifetime") || starts(callee, "@llvm.dbg") || starts(callee, "@llvm.assume")) continue;
                const bool copy = starts(callee, "@llvm.memcpy") || starts(callee, "@llvm.memmove");
                for (size_t i = 0; i < p.size(); ++i) {
                    if (starts(p[i], "metadata")) continue;
                    const Origins o = from(p[i]);
                    if (copy && i == 1) {
                        k.access(o, false, false, false, ir.place(line));
                        // (The parameter's struct copied to the kernel's own memory.)
                        Origins whole;
                        for (const Origin& x : o)
                            if (x.deep == 0) whole.insert(x);
                        for (const std::string& n : names(p[0], '%'))
                            if (!whole.empty()) k.add(n, whole);
                    } else if ((copy || starts(callee, "@llvm.memset")) && i == 0) {
                        k.access(o, true, false, false, ir.place(line));
                    } else {
                        k.access(o, false, !has(p[i], "readonly"), false, ir.place(line));
                    }
                }
            } else if (!to.empty() && starts(op, "getelementptr")) {
                std::string_view rest = what.substr(13);
                size_t skip = 0;  // (inbounds, nuw, inrange(...))
                for (const std::string_view w : {" inbounds", " nuw", " nusw"})
                    if (const size_t p = rest.find(w); p != rest.npos && p < 24) skip = std::max(skip, p + w.size());
                const std::vector<std::string_view> p = pieces(rest.substr(skip));
                if (p.size() < 2) continue;
                Origins o;
                for (Origin x : from(p[1])) {
                    if (x.deep == 0) (void)ir.walk(p[0], {p.begin() + 2, p.end()}, &x.offset);
                    o.insert(x);
                }
                if (!o.empty()) k.add(to, o);
            } else if (!to.empty() && !starts(op, "icmp") && !starts(op, "fcmp") && !starts(op, "alloca")) {
                if (const Origins o = from(what); !o.empty()) k.add(to, o);
            }
        }
        if (!k.grew) break;
    }
    // (What the compiler itself worked out of a whole pointer parameter.)
    arg = 0;
    for (const std::string_view p : pieces(head.substr(open + 1, close - open - 1))) {
        for (Touch& t : k.touches)
            if (t.arg == arg && starts(p, "ptr") && !has(p, "byref(") && !has(p, "byval(")) {
                if (has(p, " readonly ")) t.write = false, t.read = true;
                if (has(p, " writeonly ")) t.read = false, t.write = true;
            }
        ++arg;
    }
    (*out)[name] = std::move(k.touches);
}

inline void read_ir(std::string_view text, Kernels* out) {
    Ir ir;
    struct Body {
        std::string_view head;
        std::vector<std::string_view> lines;
    };
    std::vector<Body> bodies;
    bool in = false;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view line = text.substr(at, nl - at);
        at = nl + 1;
        if (starts(line, "define ")) in = true, bodies.push_back({line, {}});
        else if (starts(line, "}")) in = false;
        else if (in) bodies.back().lines.push_back(line);
        else if (!line.empty() && (line[0] == '%' || line[0] == '!' || line[0] == '@')) {
            const size_t eq = line.find(" = ");
            if (eq == line.npos) continue;
            const std::string name(line.substr(0, eq));
            const std::string_view what = line.substr(eq + 3);
            if (line[0] == '%') ir.types[name] = std::string(trim(what.substr(starts(what, "type ") ? 5 : 0)));
            else if (line[0] == '!') ir.notes[name] = std::string(what);
            else if (name.size() > 9 && name.compare(name.size() - 8, 8, ".managed") == 0) ir.managed.insert(name.substr(1, name.size() - 9));
            if (line[0] == '!' && has(what, "!\"kernel\""))
                for (const std::string& k : names(what, '@')) ir.kernels.insert(k);
        }
    }
    for (const Body& b : bodies) {
        const size_t at = b.head.find('@');
        const std::string_view before = b.head.substr(0, at);
        bool kernel = has(before, "amdgpu_kernel") || has(before, "ptx_kernel");
        if (!kernel && at != b.head.npos && !ir.kernels.empty())
            if (const std::vector<std::string> n = names(b.head, '@'); !n.empty()) kernel = ir.kernels.count(n[0]) > 0;
        if (kernel) read_ir_kernel(ir, b.head, b.lines, out);
    }
}

// ---- PTX

inline void read_ptx(std::string_view text, Kernels* out) {
    std::map<long, std::string> files;
    std::set<std::string> managed;
    std::vector<std::string_view> lines;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view line = trim(text.substr(at, nl - at));
        at = nl + 1;
        if (starts(line, ".file")) {
            const std::string own(line.substr(5));
            char* e = nullptr;
            const long n = std::strtol(own.c_str(), &e, 10);
            const size_t q = own.find('"');
            if (q != own.npos) files[n] = own.substr(q + 1, own.find('"', q + 1) - q - 1);
        }
        if (has(line, ".attribute(.managed)") && !line.empty()) {  // ".global .attribute(.managed) .align 4 .u32 counter[4];"
            size_t e = std::min(line.find_first_of("=;"), line.size());
            if (const size_t b = line.substr(0, e).rfind('['); b != line.npos && has(line.substr(b, e - b), "]")) e = b;
            std::string_view n = trim(line.substr(0, e));
            size_t s = n.size();
            while (s > 0 && word_char(n[s - 1])) --s;
            managed.emplace(n.substr(s));
        }
        lines.push_back(line);
    }
    for (size_t i = 0; i < lines.size(); ++i) {
        const size_t e = lines[i].find(".entry ");
        if (e == std::string_view::npos) continue;
        std::string name;
        for (const char c : trim(lines[i].substr(e + 7))) {
            if (!word_char(c)) break;
            name += c;
        }
        while (i < lines.size() && lines[i] != "{" && !(lines[i].size() > 1 && lines[i].back() == '{')) ++i;
        const size_t first = i + 1;
        size_t last = first;
        for (int depth = 1; last < lines.size(); ++last) {
            if (lines[last] == "{") ++depth;
            if (lines[last] == "}" && --depth == 0) break;
        }
        Kernel k;
        const std::string param = name + "_param_";
        // The parameter "NAME_param_2+8" is, and how far into it.
        const auto origin = [&](std::string_view inside, Origin* o) {
            if (!starts(inside, param)) return false;
            char* end = nullptr;
            const std::string rest(inside.substr(param.size()));
            o->arg = static_cast<int>(std::strtol(rest.c_str(), &end, 10));
            o->offset = *end == '+' ? std::strtol(end + 1, nullptr, 10) : 0;
            return true;
        };
        const auto from = [&](std::string_view t) {
            Origins all;
            for (const std::string& n : names(t, '%')) {
                const Origins o = k.of(n);
                all.insert(o.begin(), o.end());
            }
            for (const std::string& g : managed) {
                const size_t at = t.find(g);
                if (at != t.npos && (at == 0 || !word_char(t[at - 1])) && (at + g.size() == t.size() || !word_char(t[at + g.size()]))) all.insert({-1, 0, 1, g});
            }
            return all;
        };
        for (int pass = 0; pass < 8; ++pass) {
            k.grew = false;
            k.touches.clear();
            Place at;
            for (size_t l = first; l < last; ++l) {
                std::string_view s = lines[l];
                if (starts(s, ".loc")) {  // ".loc 1 7 5, function_name $L__info_string0, inlined_at 1 30 1"
                    const auto place = [&](std::string_view t) {
                        const std::string own(t);
                        char* end = nullptr;
                        const long file = std::strtol(own.c_str(), &end, 10), line = std::strtol(end, &end, 10);
                        const auto f = files.find(file);
                        return Place{f == files.end() ? std::string() : f->second, static_cast<unsigned>(line)};
                    };
                    at = place(s.substr(4));
                    if (const size_t in = s.find("inlined_at "); in != s.npos)
                        if (const Place outer = place(s.substr(in + 11)); outer.line && !system_file(outer.file)) at = outer;
                    continue;
                }
                if (!s.empty() && s[0] == '@') s = trim(s.substr(std::min(s.find(' '), s.size())));  // (a guard)
                const size_t space = s.find_first_of(" \t");
                if (space == s.npos || s[0] == '.' || s[0] == '/') continue;
                const std::string_view op = s.substr(0, space);
                std::string_view rest = trim(s.substr(space));
                if (!rest.empty() && rest.back() == ';') rest.remove_suffix(1);
                const std::vector<std::string_view> p = pieces(rest);
                const auto inside = [&](size_t n) {
                    if (n >= p.size()) return std::string_view();
                    const size_t a = p[n].find('['), z = p[n].rfind(']');
                    return a == std::string_view::npos || z == std::string_view::npos ? std::string_view() : p[n].substr(a + 1, z - a - 1);
                };
                const bool own_memory = has(op, ".local") || has(op, ".shared") || has(op, ".const") || has(op, ".param");
                if (starts(op, "ld.param")) {
                    if (Origin o; origin(inside(1), &o) && has(op, "64") && !has(op, ".f64"))
                        for (const std::string& r : names(p[0], '%')) k.add(r, {o});
                } else if (starts(op, "ld")) {
                    if (!own_memory) k.access(from(inside(1)), false, false, false, at);
                } else if (starts(op, "st.param")) {
                    if (p.size() > 1) k.access(from(p[1]), false, true, false, at);  // (given to a function: not followed)
                } else if (starts(op, "st")) {
                    if (!own_memory) k.access(from(inside(0)), true, false, false, at);
                    if (p.size() > 1) k.access(from(p[1]), false, true, false, at);
                } else if (starts(op, "atom") || starts(op, "red")) {
                    if (!own_memory) k.access(from(inside(starts(op, "atom") ? 1 : 0)), false, true, true, at);
                } else if (!starts(op, "setp") && p.size() > 1) {
                    if (const Origins o = from(rest.substr(static_cast<size_t>(p[1].data() - rest.data()))); !o.empty())
                        for (const std::string& r : names(p[0], '%')) k.add(r, o);
                }
            }
            if (!k.grew) break;
        }
        (*out)[name] = std::move(k.touches);
        i = last;
    }
}

}  // namespace code

// The kernels of a compiler's output, told from its text.
inline void read_code(std::string_view text, Kernels* out) {
    if (text.find("\n.address_size") != text.npos) code::read_ptx(text, out);
    else code::read_ir(text, out);
}

// The pointers among a kernel's parameters from its name alone, for one no
// compiler's text is there for (a library's, one compiled as the program
// ran): "void add<float>(float const*, float*, int)", demangled; a pointer
// to const is read. *known false: the name does not say its parameters.
inline std::vector<Touch> read_signature(std::string_view name, bool* known) {
    std::vector<Touch> out;
    size_t close = name.rfind(')');
    *known = close != name.npos;
    if (!*known) return out;
    size_t open = close;
    for (int depth = 0; open-- > 0;) {
        if (name[open] == ')') ++depth;
        if (name[open] == '(' && depth-- == 0) break;
    }
    if (open == name.npos) return *known = false, out;
    int arg = 0;
    for (std::string_view p : code::pieces(name.substr(open + 1, close - open - 1))) {
        for (const std::string_view q : {" const", " restrict", "__restrict__", " __restrict"})
            if (p.size() > q.size() && p.substr(p.size() - q.size()) == q && code::has(p, "*")) p = code::trim(p.substr(0, p.size() - q.size()));
        if (!p.empty() && p.back() == '*') {
            const std::string_view to = code::trim(p.substr(0, p.size() - 1));
            const bool reads = to.size() > 6 && to.substr(to.size() - 6) == " const";
            Touch t;
            t.arg = arg, t.read = true, t.write = !reads;
            out.push_back(t);
        }
        ++arg;
    }
    return out;
}

}  // namespace blit_gpurace
