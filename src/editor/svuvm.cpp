#include "svuvm.hpp"
#include "strutil.hpp"

#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <set>

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$'; }

// The text with its comments blanked (newlines kept, so offsets and lines stay).
std::string uncommented(std::string_view s) {
    std::string out(s);
    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i] == '"') {  // (a string: kept, to its end)
            for (++i; i < out.size() && out[i] != '"' && out[i] != '\n'; ++i)
                if (out[i] == '\\') ++i;
            continue;
        }
        if (out.compare(i, 2, "//") == 0) {
            while (i < out.size() && out[i] != '\n') out[i++] = ' ';
        } else if (out.compare(i, 2, "/*") == 0) {
            out[i] = out[i + 1] = ' ';
            for (i += 2; i < out.size() && out.compare(i, 2, "*/") != 0; ++i)
                if (out[i] != '\n') out[i] = ' ';
            if (i < out.size()) out[i] = out[i + 1] = ' ', ++i;
        }
    }
    return out;
}

struct Lines {
    std::vector<size_t> starts;
    explicit Lines(std::string_view s) {
        starts.push_back(0);
        for (size_t i = 0; i < s.size(); ++i)
            if (s[i] == '\n') starts.push_back(i + 1);
    }
    HdlPlace at(const std::string& file, size_t off) const {
        const auto it = std::upper_bound(starts.begin(), starts.end(), off);
        const size_t ln = static_cast<size_t>(it - starts.begin());
        return {file, static_cast<u32>(ln), static_cast<u32>(off - starts[ln - 1] + 1)};
    }
    std::string line_text(std::string_view s, u32 line) const {
        if (line == 0 || line > starts.size()) return {};
        const size_t a = starts[line - 1], b = line < starts.size() ? starts[line] - 1 : s.size();
        std::string t(s.substr(a, b - a));
        while (!t.empty() && (t.back() == ' ' || t.back() == '\r' || t.back() == '\t')) t.pop_back();
        size_t lead = 0;
        while (lead < t.size() && (t[lead] == ' ' || t[lead] == '\t')) ++lead;
        return t.substr(lead);
    }
};

std::string trim(std::string_view s) { return std::string(str_trim(s, kIsSpace)); }

// The word at i (i at its start), or "".
std::string word_at(std::string_view s, size_t i) {
    size_t e = i;
    while (e < s.size() && word_char(s[e])) ++e;
    return std::string(s.substr(i, e - i));
}

size_t skip_space(std::string_view s, size_t i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return i;
}

// Past a balanced (...) or #(...) or [...] starting at i (at the opening bracket).
size_t past_brackets(std::string_view s, size_t i) {
    const char open = s[i], close = open == '(' ? ')' : open == '[' ? ']' : '}';
    int depth = 0;
    for (; i < s.size(); ++i) {
        if (s[i] == '"') {
            for (++i; i < s.size() && s[i] != '"'; ++i)
                if (s[i] == '\\') ++i;
            continue;
        }
        if (s[i] == open) ++depth;
        else if (s[i] == close && --depth == 0) return i + 1;
    }
    return s.size();
}

// A call's arguments, split at the commas outside brackets (s[i] is its '(').
std::vector<std::string> args_at(std::string_view s, size_t i, size_t* end = nullptr) {
    const size_t e = past_brackets(s, i);
    if (end) *end = e;
    std::vector<std::string> out;
    std::string cur;
    int depth = 0;
    for (size_t k = i + 1; k + 1 < e; ++k) {
        const char c = s[k];
        if (c == '"') {
            const size_t q = k;
            for (++k; k < e && s[k] != '"'; ++k)
                if (s[k] == '\\') ++k;
            cur.append(s.substr(q, k - q + 1));
            continue;
        }
        if (c == '(' || c == '[' || c == '{') ++depth;
        if (c == ')' || c == ']' || c == '}') --depth;
        if (c == ',' && depth == 0) {
            out.push_back(trim(cur));
            cur.clear();
            continue;
        }
        cur += c;
    }
    if (!trim(cur).empty() || !out.empty()) out.push_back(trim(cur));
    return out;
}

bool literal(const std::string& a) { return a.size() >= 2 && a.front() == '"' && a.back() == '"'; }
std::string unquote(const std::string& a) { return literal(a) ? a.substr(1, a.size() - 2) : a; }

// "my_drv::get_type()" -> "my_drv"; "\"my_drv\"" -> "my_drv".
std::string type_of(const std::string& a) {
    if (literal(a)) return unquote(a);
    const size_t c = a.find("::");
    std::string t = c == std::string::npos ? a : a.substr(0, c);
    if (const size_t h = t.find('#'); h != std::string::npos) t = trim(t.substr(0, h));
    return trim(t);
}

// The word ending just before i (going back over spaces), and where it starts.
std::string word_before(std::string_view s, size_t i, size_t* start = nullptr) {
    while (i > 0 && std::isspace(static_cast<unsigned char>(s[i - 1]))) --i;
    size_t b = i;
    while (b > 0 && word_char(s[b - 1])) --b;
    if (start) *start = b;
    return std::string(s.substr(b, i - b));
}

// The class's name ending just before i, its parameters after it passed over
// (my_env#(8, pkg::T)), and where it starts.
std::string class_before(std::string_view s, size_t i, size_t* start) {
    const auto back = [&](size_t k) {
        while (k > 0 && std::isspace(static_cast<unsigned char>(s[k - 1]))) --k;
        return k;
    };
    size_t k = back(i);
    if (k > 0 && s[k - 1] == ')') {
        int depth = 0;
        while (k > 0) {
            --k;
            if (s[k] == ')') ++depth;
            else if (s[k] == '(' && --depth == 0) break;
        }
        k = back(k);
        if (k == 0 || s[k - 1] != '#') return *start = i, std::string();
        i = k - 1;
    }
    return word_before(s, i, start);
}

// The dotted name ending just before i (a.b[2].c), and where it starts.
std::string path_before(std::string_view s, size_t i, size_t* start) {
    size_t b = i;
    while (b > 0) {
        const char c = s[b - 1];
        if (word_char(c) || c == '.') {
            --b;
        } else if (c == ']') {
            int depth = 0;
            while (b > 0) {
                --b;
                if (s[b] == ']') ++depth;
                else if (s[b] == '[' && --depth == 0) break;
            }
        } else {
            break;
        }
    }
    *start = b;
    return std::string(s.substr(b, i - b));
}

// Where each class is in a file: name, base, package, and the stretch of text it covers.
struct ClassSpan {
    SvClass c;
    size_t from = 0, to = 0;
};

std::vector<ClassSpan> class_spans(const std::string& path, std::string_view s, const Lines& lines) {
    std::vector<ClassSpan> out;
    std::string package;
    std::vector<size_t> open;  // (classes not yet ended, by index: nested ones are rare but possible)
    for (size_t i = 0; i < s.size();) {
        if (!word_char(s[i]) || (i > 0 && word_char(s[i - 1]))) {
            if (s[i] == '"') i = std::min(s.size(), s.find('"', i + 1) == std::string_view::npos ? s.size() : s.find('"', i + 1) + 1);
            else ++i;
            continue;
        }
        const std::string w = word_at(s, i);
        const size_t after = i + w.size();
        if (w == "package") {
            const size_t n = skip_space(s, after);
            package = word_at(s, n);
        } else if (w == "endpackage") {
            package.clear();
        } else if (w == "class") {
            // (not "typedef class x;" nor "interface class": a forward declaration is skipped by its ';')
            size_t ws = 0;
            const std::string prev = word_before(s, i, &ws);
            size_t n = skip_space(s, after);
            std::string name = word_at(s, n);
            if (name == "automatic" || name == "static") n = skip_space(s, n + name.size()), name = word_at(s, n);
            if (prev != "typedef" && !name.empty()) {
                ClassSpan sp;
                sp.c.name = name, sp.c.package = package, sp.c.at = lines.at(path, n);
                size_t k = skip_space(s, n + name.size());
                if (k < s.size() && s[k] == '#') k = skip_space(s, k + 1), k = k < s.size() && s[k] == '(' ? past_brackets(s, k) : k;
                k = skip_space(s, k);
                if (word_at(s, k) == "extends") {
                    k = skip_space(s, k + 7);
                    std::string base = word_at(s, k);
                    size_t e = k + base.size();
                    while (s.substr(e, 2) == "::") {  // (pkg::base)
                        const std::string more = word_at(s, e + 2);
                        base += "::" + more;
                        e += 2 + more.size();
                    }
                    if (const size_t c = base.rfind("::"); c != std::string::npos) base = base.substr(c + 2);
                    sp.c.base = base;
                }
                sp.from = i, sp.to = s.size();
                open.push_back(out.size());
                out.push_back(std::move(sp));
            }
        } else if (w == "endclass") {
            if (!open.empty()) out[open.back()].to = after, open.pop_back();
        }
        i = after;
    }
    return out;
}

// A method's body written outside its class: function void my_env::build_phase(...); ... endfunction
struct MethodBody {
    std::string cls, name;
    size_t from = 0, to = 0;
};
std::vector<MethodBody> outside_bodies(std::string_view s) {
    std::vector<MethodBody> out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (!word_char(s[i]) || (i > 0 && word_char(s[i - 1]))) continue;
        const std::string w = word_at(s, i);
        const size_t after = i + w.size();
        if (w != "function" && w != "task") {
            i = after - 1;
            continue;
        }
        // (its name: the last word before its arguments, or before its ; where it has none)
        size_t e = after;
        while (e < s.size() && s[e] != '(' && s[e] != ';') e = s[e] == '#' && e + 1 < s.size() && s[e + 1] == '(' ? past_brackets(s, e + 1) : e + 1;
        size_t at = 0, cs = 0;
        std::string name = word_before(s, e, &at);
        i = after - 1;
        if (name.empty() || at < after + 2 || s.substr(at - 2, 2) != "::") continue;
        std::string cls = class_before(s, at - 2, &cs);
        if (cls.empty() || cs < after) continue;
        const size_t end = s.find(w == "task" ? "endtask" : "endfunction", e);
        out.push_back({std::move(cls), std::move(name), i, end == std::string_view::npos ? s.size() : end});
    }
    return out;
}

// The class a place in a file is in, or whose method's body it is in ("" none).
std::string class_at(const std::vector<ClassSpan>& spans, const std::vector<MethodBody>& bodies, size_t off) {
    std::string in;
    size_t best = 0;
    for (const ClassSpan& sp : spans)
        if (off >= sp.from && off < sp.to && sp.from >= best) in = sp.c.name, best = sp.from;
    if (in.empty())
        for (const MethodBody& b : bodies)
            if (off >= b.from && off < b.to) return b.cls;
    return in;
}

}  // namespace

std::vector<SvClass> sv_classes(const std::vector<SvFile>& files) {
    std::vector<SvClass> out;
    for (const SvFile& f : files) {
        const std::string s = uncommented(f.text);
        const Lines lines(s);
        for (ClassSpan& sp : class_spans(f.path, s, lines)) out.push_back(std::move(sp.c));
    }
    return out;
}

std::vector<SvClassRow> sv_class_tree(const std::vector<SvClass>& classes) {
    std::map<std::string, std::vector<const SvClass*>> named;
    for (const SvClass& c : classes) named[c.name].push_back(&c);
    std::map<const SvClass*, std::vector<const SvClass*>> under;
    std::map<std::string, std::vector<const SvClass*>> outside;
    std::vector<const SvClass*> roots;
    for (const SvClass& c : classes) {
        if (c.base.empty()) {
            roots.push_back(&c);
            continue;
        }
        // (Of classes with one name in several packages, its own package's; never itself.)
        const SvClass* base = nullptr;
        if (const auto it = named.find(c.base); it != named.end())
            for (const SvClass* k : it->second)
                if (k != &c && (!base || (k->package == c.package && base->package != c.package))) base = k;
        if (base) under[base].push_back(&c);
        else outside[c.base].push_back(&c);
    }
    std::vector<SvClassRow> rows;
    std::set<const SvClass*> done;
    std::function<void(const SvClass&, u32)> walk = [&](const SvClass& c, u32 depth) {
        if (depth > 32 || !done.insert(&c).second) return;
        rows.push_back({depth, c.name, false, c.at});
        if (const auto it = under.find(&c); it != under.end())
            for (const SvClass* k : it->second) walk(*k, depth + 1);
    };
    for (const auto& [o, kids] : outside) {
        rows.push_back({0, o, true, {}});
        for (const SvClass* k : kids) walk(*k, 1);
    }
    for (const SvClass* r : roots) walk(*r, 0);
    for (const SvClass& c : classes) walk(c, 0);  // (in a loop of extends: each still listed)
    return rows;
}

std::vector<UvmCall> uvm_calls(const std::vector<SvFile>& files) {
    std::vector<UvmCall> out;
    for (const SvFile& f : files) {
        const std::string s = uncommented(f.text);
        const Lines lines(s);
        const std::vector<ClassSpan> spans = class_spans(f.path, s, lines);
        const std::vector<MethodBody> bodies = outside_bodies(s);
        // connect_phase's bodies: where a .connect( is a TLM port's.
        std::vector<std::pair<size_t, size_t>> connect_bodies;
        for (size_t at = 0; (at = s.find("connect_phase", at)) != std::string::npos; at += 13) {
            size_t fs = 0;
            const std::string before = word_before(s, at, &fs);
            if (before != "void" && before != "function") continue;
            const size_t end = s.find("endfunction", at);
            connect_bodies.push_back({at, end == std::string::npos ? s.size() : end});
        }
        for (const MethodBody& b : bodies)
            if (b.name == "connect_phase") connect_bodies.push_back({b.from, b.to});
        auto add = [&](UvmCall c, size_t off) {
            c.at = lines.at(f.path, off);
            c.text = lines.line_text(f.text, c.at.line);
            c.in_class = class_at(spans, bodies, off);
            out.push_back(std::move(c));
        };
        for (size_t i = 0; i < s.size(); ++i) {
            if (!word_char(s[i]) || (i > 0 && word_char(s[i - 1]))) continue;
            const std::string w = word_at(s, i);
            const size_t after = i + w.size();
            size_t p = skip_space(s, after);
            // The factory's overrides.
            if (w == "set_type_override_by_type" || w == "set_type_override_by_name" || w == "set_inst_override_by_type" || w == "set_inst_override_by_name" ||
                w == "set_type_override" || w == "set_inst_override") {
                if (p >= s.size() || s[p] != '(') continue;
                const std::vector<std::string> a = args_at(s, p);
                UvmCall c{};
                const bool inst = w.starts_with("set_inst");
                c.kind = inst ? UvmCall::kInstOverride : UvmCall::kTypeOverride;
                if (w == "set_type_override" || w == "set_inst_override") {  // (T::type_id::set_type_override(R::get_type()), set_inst_override(R::get_type(), "path"))
                    size_t ws = 0;
                    std::string recv;
                    size_t q = i;
                    while (q >= 2 && s.substr(q - 2, 2) == "::") {
                        recv = class_before(s, q - 2, &ws);
                        if (recv != "type_id") break;
                        q = ws;
                    }
                    if (recv.empty() || recv == "type_id" || a.empty()) continue;
                    c.a = recv, c.b = type_of(a[0]);
                    if (inst && a.size() >= 2) c.path = unquote(a[1]);
                } else if (inst) {
                    if (a.size() < 3) continue;
                    c.path = unquote(a[0]), c.a = type_of(a[1]), c.b = type_of(a[2]);
                    if (w == "set_inst_override_by_name") c.a = type_of(a[0]), c.b = type_of(a[1]), c.path = unquote(a[2]);
                } else {
                    if (a.size() < 2) continue;
                    c.a = type_of(a[0]), c.b = type_of(a[1]);
                }
                add(std::move(c), i);
                i = after - 1;
                continue;
            }
            // T::type_id::create("name", parent)
            if (w == "create" && i >= 10 && s.substr(i - 2, 2) == "::") {
                size_t ws = 0;
                if (word_before(s, i - 2, &ws) != "type_id" || ws < 2 || s.substr(ws - 2, 2) != "::") continue;
                size_t ts = 0;
                std::string t = class_before(s, ws - 2, &ts);
                if (p >= s.size() || s[p] != '(') continue;
                const std::vector<std::string> a = args_at(s, p);
                UvmCall c{};
                c.kind = UvmCall::kCreate;
                c.a = t;
                if (!a.empty()) c.path = unquote(a[0]);
                add(std::move(c), ts);
                continue;
            }
            // uvm_config_db#(T)::set(ctx, "path", "field", value) / ::get
            if (w == "uvm_config_db" || w == "uvm_resource_db") {
                if (p >= s.size() || s[p] != '#') continue;
                const size_t tp = skip_space(s, p + 1);
                if (tp >= s.size() || s[tp] != '(') continue;
                const size_t te = past_brackets(s, tp);
                const std::string type = trim(s.substr(tp + 1, te - tp - 2));
                size_t k = skip_space(s, te);
                if (s.substr(k, 2) != "::") continue;
                k = skip_space(s, k + 2);
                const std::string fn = word_at(s, k);
                if (fn != "set" && fn != "get") continue;
                k = skip_space(s, k + fn.size());
                if (k >= s.size() || s[k] != '(') continue;
                const std::vector<std::string> a = args_at(s, k);
                if (a.size() < 3) continue;
                UvmCall c{};
                c.kind = fn == "set" ? UvmCall::kSet : UvmCall::kGet;
                c.type = type, c.context = a[0], c.path = unquote(a[1]), c.field = a[2];
                if (a.size() >= 4) c.b = a[3];
                add(std::move(c), i);
                i = te;
                continue;
            }
            // port.connect(export), in connect_phase.
            if (w == "connect" && i > 0 && s[i - 1] == '.' && p < s.size() && s[p] == '(') {
                const bool in_body = std::ranges::any_of(connect_bodies, [&](const auto& b) { return i > b.first && i < b.second; });
                if (!in_body) continue;
                size_t ps = 0;
                const std::string port = path_before(s, i - 1, &ps);
                const std::vector<std::string> a = args_at(s, p);
                if (port.empty() || a.size() != 1) continue;
                UvmCall c{};
                c.kind = UvmCall::kConnect;
                c.a = port, c.b = a[0];
                add(std::move(c), ps);
            }
        }
    }
    return out;
}

bool glob_ends(std::string_view glob, std::string_view tail) {
    if (wild_match(glob, tail)) return true;
    const std::string dotted = "." + std::string(tail);
    for (size_t i = 1; i <= glob.size(); ++i)
        if (wild_match(glob.substr(i), dotted)) return true;
    return false;
}

std::vector<CdbMatch> uvm_config_match(const std::vector<UvmCall>& calls) {
    // Each class's names: what creates it, and what creates that (up to 8 levels).
    std::map<std::string, std::vector<const UvmCall*>> made;  // (a type's creates)
    for (const UvmCall& c : calls)
        if (c.kind == UvmCall::kCreate) made[c.a].push_back(&c);
    std::function<void(const std::string&, const std::string&, u32, std::vector<std::string>&)> names = [&](const std::string& cls, const std::string& tail, u32 depth,
                                                                                                         std::vector<std::string>& out) {
        const auto it = made.find(cls);
        if (it == made.end() || depth > 8) {
            if (!tail.empty()) out.push_back(tail);
            return;
        }
        for (const UvmCall* c : it->second) {
            const std::string t = c->path + (tail.empty() ? "" : "." + tail);
            if (c->in_class.empty() || c->in_class == cls) out.push_back(t);
            else names(c->in_class, t, depth + 1, out);
        }
    };
    std::vector<CdbMatch> out;
    for (size_t g = 0; g < calls.size(); ++g) {
        const UvmCall& get = calls[g];
        if (get.kind != UvmCall::kGet) continue;
        CdbMatch m;
        m.get = g;
        std::vector<std::string> paths;
        names(get.in_class, {}, 0, paths);
        m.by_field_only = paths.empty();
        for (std::string& p : paths)
            if (!get.path.empty()) p += "." + get.path;
        if (paths.empty() && !get.path.empty()) paths.push_back(get.path);
        for (size_t s = 0; s < calls.size(); ++s) {
            const UvmCall& set = calls[s];
            if (set.kind != UvmCall::kSet) continue;
            if (literal(set.field) && literal(get.field) && set.field != get.field) continue;
            bool reach = m.by_field_only && get.path.empty();
            const std::string glob = set.path.empty() ? std::string("*") : set.path;
            // (a set relative to its component, `this`: anything above it)
            const std::string g2 = set.context == "null" || set.context.find("uvm_root") != std::string::npos || set.context.find("uvm_top") != std::string::npos ? glob : "*" + glob;
            for (const std::string& p : paths) reach = reach || glob_ends(g2, p) || glob_ends(glob, p);
            if (reach) m.sets.push_back(s);
        }
        out.push_back(std::move(m));
    }
    return out;
}

std::string uvm_tlm_mermaid(const std::vector<UvmCall>& calls, std::vector<DiagramNode>* nodes) {
    std::string out = "flowchart LR\n";
    std::map<std::string, std::string> ids;
    auto node = [&](const UvmCall& c, const std::string& port) {
        // (the component: the port's path without its last part, in the class that connects them)
        const size_t dot = port.rfind('.');
        std::string comp = dot == std::string::npos ? c.in_class : port.substr(0, dot);
        if (comp.empty()) comp = "this";
        const auto [it, fresh] = ids.try_emplace(comp, "n" + std::to_string(ids.size()));
        if (fresh) {
            out += "  " + it->second + "[\"" + comp + "\"]\n";
            if (nodes) nodes->push_back({0, it->second, comp + ", connected in " + c.in_class, c.at.file, c.at.line, -1});
        }
        return it->second;
    };
    bool any = false;
    for (const UvmCall& c : calls) {
        if (c.kind != UvmCall::kConnect) continue;
        const std::string a = node(c, c.a), b = node(c, c.b);
        const std::string pa = c.a.substr(c.a.rfind('.') == std::string::npos ? 0 : c.a.rfind('.') + 1);
        const std::string pb = c.b.substr(c.b.rfind('.') == std::string::npos ? 0 : c.b.rfind('.') + 1);
        out += "  " + a + " -->|\"" + pa + " to " + pb + "\"| " + b + "\n";
        any = true;
    }
    if (!any && nodes) nodes->clear();
    return any ? out : std::string();
}

// ---------------------------------------------------------------- randomization

namespace {

const std::set<std::string_view>& integral_types() {
    static const std::set<std::string_view> t = {"bit", "logic", "reg", "byte", "shortint", "int", "longint", "integer"};
    return t;
}

}  // namespace

bool sv_rand_class(const std::vector<SvFile>& files, const std::string& file, u32 line, const std::string& name, SvRandClass* out) {
    for (const SvFile& f : files) {
        if (name.empty() && f.path != file) continue;
        const std::string s = uncommented(f.text);
        const Lines lines(s);
        const std::vector<ClassSpan> spans = class_spans(f.path, s, lines);
        const ClassSpan* hit = nullptr;
        for (const ClassSpan& sp : spans) {
            if (!name.empty()) {
                if (sp.c.name == name) hit = &sp;
                continue;
            }
            const u32 l0 = lines.at(f.path, sp.from).line, l1 = lines.at(f.path, sp.to == 0 ? 0 : sp.to - 1).line;
            if (line >= l0 && line <= l1 && (!hit || sp.from > hit->from)) hit = &sp;
        }
        if (!hit) continue;
        *out = {};
        out->name = hit->c.name, out->package = hit->c.package, out->at = hit->c.at;
        // Statements at the class's own level: rand declarations and constraint blocks.
        const std::string_view body(s.data() + hit->from, hit->to - hit->from);
        static const std::set<std::string_view> kQualifiers = {"extern", "pure", "virtual", "static", "protected", "local", "automatic", "forkjoin"};
        int depth = 0;  // (inside a function, task or nested class: not the class's own)
        for (size_t i = 0; i < body.size(); ++i) {
            if (!word_char(body[i]) || (i > 0 && word_char(body[i - 1]))) continue;
            const std::string w = word_at(body, i);
            if (w == "function" || w == "task") {
                // (extern virtual function int f();, pure virtual task t();: a prototype, with no body to end)
                bool prototype = false;
                size_t at = i;
                for (std::string q = word_before(body, at, &at); kQualifiers.contains(q); q = word_before(body, at, &at)) prototype = prototype || q == "extern" || q == "pure";
                if (!prototype) ++depth;
            } else if (w == "endfunction" || w == "endtask") {
                depth = std::max(0, depth - 1);
            }
            if (depth > 0) {
                i += w.size() - 1;
                continue;
            }
            if (w == "rand" || w == "randc") {
                const size_t semi = body.find(';', i);
                if (semi == std::string_view::npos) break;
                std::string decl = trim(body.substr(i + w.size(), semi - i - w.size()));
                // "bit [7:0] a, b" / "int unsigned n" / "my_item items[]" / "byte data[4]"
                std::string type;
                size_t k = 0;
                for (;;) {
                    k = skip_space(decl, k);
                    const std::string tw = word_at(decl, k);
                    if (tw.empty()) break;
                    // (a word of the type: one with another word after it, past
                    // its packed range; the last word is the variable's, its
                    // brackets unpacked dimensions)
                    size_t n = skip_space(decl, k + tw.size());
                    std::string range;
                    while (n < decl.size() && decl[n] == '[') {
                        const size_t e = past_brackets(decl, n);
                        range += std::string(decl.substr(n, e - n));
                        n = skip_space(decl, e);
                    }
                    if (n >= decl.size() || !word_char(decl[n])) break;
                    type += (type.empty() ? "" : " ") + tw + range;
                    k = n;
                }
                const bool known = !type.empty() && integral_types().contains(type.substr(0, type.find_first_of(" [")));
                const bool enum_like = !known && !type.empty();
                for (const std::string& v : args_at("(" + decl.substr(k) + ")", 0)) {
                    SvRandVar rv;
                    rv.name = word_at(v, 0);
                    if (rv.name.empty()) continue;
                    rv.type = type;
                    rv.randc = w == "randc";
                    rv.scalar = v.find('[') == std::string::npos && (known || enum_like) && type.find("class") == std::string::npos;
                    out->vars.push_back(std::move(rv));
                }
                i = semi;
                continue;
            }
            if (w == "constraint") {
                size_t k = skip_space(body, i + w.size());
                const std::string cname = word_at(body, k);
                k = skip_space(body, k + cname.size());
                if (k >= body.size() || body[k] != '{') continue;  // (extern constraint c;)
                const size_t e = past_brackets(body, k);
                SvConstraint c;
                c.name = cname;
                c.body = trim(body.substr(k + 1, e - k - 2));
                c.at = lines.at(f.path, hit->from + i);
                for (const SvRandVar& v : out->vars) {
                    for (size_t q = 0; (q = c.body.find(v.name, q)) != std::string::npos; q += v.name.size())
                        if ((q == 0 || !word_char(c.body[q - 1])) && (q + v.name.size() >= c.body.size() || !word_char(c.body[q + v.name.size()]))) {
                            c.vars.push_back(v.name);
                            break;
                        }
                }
                out->constraints.push_back(std::move(c));
                i = e - 1;
            }
        }
        return true;
    }
    return false;
}

std::string sv_rand_test(const SvRandClass& c, u32 n, const std::string& include_file) {
    std::string out = "// Written by blit: randomizes " + c.name + " " + std::to_string(n) + " times, printing each sample.\n";
    if (!include_file.empty()) out += "`include \"" + include_file + "\"\n";
    out += "module blit_rand_preview;\n";
    if (!c.package.empty()) out += "  import " + c.package + "::*;\n";
    out += "  initial begin\n";
    out += "    " + c.name + " obj = new();\n";
    out += "    for (int i = 0; i < " + std::to_string(n) + "; i++) begin\n";
    out += "      if (!obj.randomize()) $display(\"BLIT_RAND_FAIL %0d\", i);\n";
    out += "      else $display(\"BLIT_RAND %0d";
    std::string args;
    for (const SvRandVar& v : c.vars) {
        if (!v.scalar) continue;
        out += " " + v.name + "=%0d";
        args += ", obj." + v.name;
    }
    out += "\", i" + args + ");\n";
    out += "    end\n    $finish;\n  end\nendmodule\n";
    return out;
}

std::vector<std::vector<std::string>> sv_rand_samples(std::string_view output, const std::vector<std::string>& vars, u32* failed) {
    std::vector<std::vector<std::string>> rows;
    *failed = 0;
    for (size_t at = 0; at < output.size();) {
        size_t nl = output.find('\n', at);
        if (nl == std::string_view::npos) nl = output.size();
        std::string_view l = output.substr(at, nl - at);
        at = nl + 1;
        if (const size_t k = l.find("BLIT_RAND_FAIL "); k != std::string_view::npos) {
            ++*failed;
            continue;
        }
        const size_t k = l.find("BLIT_RAND ");
        if (k == std::string_view::npos) continue;
        l.remove_prefix(k + 10);
        std::vector<std::string> row(vars.size());
        for (size_t i = 0; i < l.size();) {
            const size_t eq = l.find('=', i);
            if (eq == std::string_view::npos) break;
            size_t ns = eq;
            while (ns > i && l[ns - 1] != ' ') --ns;
            const std::string name(l.substr(ns, eq - ns));
            size_t e = l.find(' ', eq);
            if (e == std::string_view::npos) e = l.size();
            for (size_t v = 0; v < vars.size(); ++v)
                if (vars[v] == name) row[v] = std::string(l.substr(eq + 1, e - eq - 1));
            i = e;
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<SvConflict> sv_rand_conflicts(std::string_view output) {
    std::vector<SvConflict> out;
    auto add = [&](std::string name, std::string text, std::string file, u32 line) {
        for (const SvConflict& c : out)
            if (c.name == name && c.text == text) return;
        out.push_back({std::move(name), trim(text), std::move(file), line});
    };
    std::vector<std::string_view> lines;
    for (size_t at = 0; at < output.size();) {
        size_t nl = output.find('\n', at);
        if (nl == std::string_view::npos) nl = output.size();
        std::string_view l = output.substr(at, nl - at);
        if (l.starts_with("# ")) l.remove_prefix(2);
        lines.push_back(l);
        at = nl + 1;
    }
    auto place = [](std::string_view l, std::string* file, u32* line) {
        // "tb.sv(12)", "tb.sv:12", "(./tb.sv,12)", "\"tb.sv\", 12"
        for (size_t i = 0; i < l.size(); ++i) {
            if (l[i] != '.') continue;
            const bool sv = l.substr(i).starts_with(".sv") || l.substr(i).starts_with(".svh") || l.substr(i).starts_with(".v");
            if (!sv) continue;
            size_t e = i + 1;
            while (e < l.size() && std::isalpha(static_cast<unsigned char>(l[e]))) ++e;
            size_t b = i;
            while (b > 0 && (word_char(l[b - 1]) || l[b - 1] == '/' || l[b - 1] == '.' || l[b - 1] == '-')) --b;
            size_t d = e;
            if (d < l.size() && (l[d] == '(' || l[d] == ':' || l[d] == ',')) ++d;
            else if (d + 1 < l.size() && l[d] == '"' && l[d + 1] == ',') d += 2;
            d = skip_space(l, d);
            size_t de = d;
            while (de < l.size() && std::isdigit(static_cast<unsigned char>(l[de]))) ++de;
            if (de > d && b < i) {
                *file = std::string(l.substr(b, e - b));
                *line = static_cast<u32>(std::stoul(std::string(l.substr(d, de - d))));
                return true;
            }
        }
        return false;
    };
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string_view l = lines[i];
        // Questa: "** Note: (vsim-7130) Enabling enhanced debug ... constraint 'c_lo' ..."
        // and its "The following constraints are in conflict:" list; VCS's "Constraint 'c_lo' ...
        // at tb.sv, 12"; Xcelium's "(./tb.sv,12): c_lo { a < 4; }"; Verilator's "%Warning-CONSTRAINTIGN" is not one.
        auto quoted_after = [&](std::string_view key) -> std::string {
            const size_t k = l.find(key);
            if (k == std::string_view::npos) return {};
            size_t q = k + key.size();
            q = skip_space(l, q);
            if (q < l.size() && (l[q] == '\'' || l[q] == '"' || l[q] == '`')) {
                const char qc = l[q] == '`' ? '\'' : l[q];
                const size_t e = l.find(qc, q + 1);
                if (e != std::string_view::npos) return std::string(l.substr(q + 1, e - q - 1));
            }
            return word_at(l, q);
        };
        std::string name = quoted_after("constraint ");
        if (name.empty()) name = quoted_after("Constraint ");
        if (name.empty()) name = quoted_after("constraint block ");
        std::string file;
        u32 ln = 0;
        const bool placed = place(l, &file, &ln);
        // (a list of the constraints in conflict: lines after a heading that says so)
        const bool heading = l.find("in conflict") != std::string_view::npos || l.find("conflicting constraints") != std::string_view::npos ||
                             l.find("Conflicting constraints") != std::string_view::npos || l.find("constraints are inconsistent") != std::string_view::npos;
        if (heading) {
            for (size_t k = i + 1; k < lines.size() && k < i + 40; ++k) {
                const std::string_view m = lines[k];
                const std::string t = trim(m);
                if (t.empty()) break;
                std::string f2;
                u32 l2 = 0;
                const bool p2 = place(m, &f2, &l2);
                // "tb.sv(12): c_lo { a < 4; }" / "c_lo { a < 4; } (./tb.sv,12)"
                std::string cname;
                const size_t brace = t.find('{');
                if (brace != std::string::npos) {
                    std::string head = trim(t.substr(0, brace));
                    if (const size_t c = head.rfind(':'); c != std::string::npos) head = trim(head.substr(c + 1));
                    size_t ws = 0;
                    cname = word_before(head, head.size(), &ws);
                }
                if (!p2 && cname.empty()) {
                    if (t.starts_with("**") || t.starts_with("Error") || t.starts_with("%")) break;
                    continue;
                }
                add(cname, brace == std::string::npos ? t : t.substr(brace), f2, l2);
                i = k;
            }
            continue;
        }
        if (!name.empty() && (l.find("fail") != std::string_view::npos || l.find("conflict") != std::string_view::npos || l.find("Error") != std::string_view::npos ||
                              l.find("error") != std::string_view::npos || l.find("Randomization") != std::string_view::npos))
            add(name, std::string(l), placed ? file : std::string(), placed ? ln : 0);
    }
    return out;
}

std::vector<std::string> sv_rand_bounds(const SvRandClass& c) {
    // Each variable's bounds as each block says them: lo <= v <= hi.
    struct Bound {
        i64 lo = INT64_MIN, hi = INT64_MAX;
        std::string block;
    };
    std::map<std::string, std::vector<Bound>> by_var;
    auto num = [](std::string_view s, i64* v) {
        const std::string t = trim(s);
        if (t.empty()) return false;
        std::string d;
        size_t i = 0;
        if (t.find('\'') != std::string::npos) {  // (8'd10, 'h1f)
            const size_t q = t.find('\'');
            if (q + 2 >= t.size()) return false;  // (cut short, as while it is typed: 4', 4'h)
            const char base = static_cast<char>(std::tolower(static_cast<unsigned char>(t[q + 1])));
            const std::string digits = t.substr(q + 2);
            char* end = nullptr;
            const long long r = std::strtoll(digits.c_str(), &end, base == 'h' ? 16 : base == 'b' ? 2 : base == 'o' ? 8 : 10);
            if (end == digits.c_str() || *end) return false;
            *v = r;
            return true;
        }
        if (t[0] == '-') d += '-', ++i;
        for (; i < t.size(); ++i) {
            if (!std::isdigit(static_cast<unsigned char>(t[i])) && t[i] != '_') return false;
            if (t[i] != '_') d += t[i];
        }
        if (d.empty() || d == "-") return false;
        *v = std::strtoll(d.c_str(), nullptr, 10);
        return true;
    };
    for (const SvConstraint& k : c.constraints) {
        // Each statement: v OP n, n OP v, v inside {[a:b], ...}.
        std::string body = k.body;
        for (size_t s = 0; s < body.size();) {
            size_t e = body.find(';', s);
            if (e == std::string::npos) e = body.size();
            const std::string st = trim(std::string_view(body).substr(s, e - s));
            s = e + 1;
            if (st.find("->") != std::string::npos || st.find("if") == 0 || st.find("||") != std::string::npos || st.find("soft") == 0) continue;  // (conditional or soft: not a hard bound)
            for (const SvRandVar& v : c.vars) {
                const std::string& n = v.name;
                Bound b;
                b.block = k.name;
                bool got = false;
                static constexpr std::string_view kOps[] = {"<=", ">=", "==", "<", ">"};
                for (const std::string_view op : kOps) {
                    const size_t at = st.find(op);
                    if (at == std::string::npos) continue;
                    if (op.size() == 1 && at + 1 < st.size() && (st[at + 1] == '=' || st[at + 1] == '<' || st[at + 1] == '>')) continue;
                    const std::string lhs = trim(st.substr(0, at)), rhs = trim(st.substr(at + op.size()));
                    i64 x = 0;
                    std::string o(op);
                    if (lhs == n && num(rhs, &x)) {
                    } else if (rhs == n && num(lhs, &x)) {  // (flipped: 4 > a is a < 4)
                        o = o == "<" ? ">" : o == ">" ? "<" : o == "<=" ? ">=" : o == ">=" ? "<=" : o;
                    } else {
                        continue;
                    }
                    if (o == "<") b.hi = x - 1;
                    else if (o == "<=") b.hi = x;
                    else if (o == ">") b.lo = x + 1;
                    else if (o == ">=") b.lo = x;
                    else b.lo = b.hi = x;
                    got = true;
                    break;
                }
                if (const size_t in = st.find("inside"); !got && in != std::string::npos && trim(st.substr(0, in)) == n) {
                    const size_t ob = st.find('{'), cb = st.rfind('}');
                    if (ob == std::string::npos || cb == std::string::npos) continue;
                    i64 lo = INT64_MAX, hi = INT64_MIN;
                    bool ok = true;
                    for (const std::string& item : args_at("(" + st.substr(ob + 1, cb - ob - 1) + ")", 0)) {
                        i64 a = 0, z = 0;
                        if (item.starts_with("[") && item.ends_with("]") && item.find(':') != std::string::npos) {
                            const size_t colon = item.find(':');
                            ok = ok && num(item.substr(1, colon - 1), &a) && num(item.substr(colon + 1, item.size() - colon - 2), &z);
                        } else {
                            ok = ok && num(item, &a);
                            z = a;
                        }
                        lo = std::min(lo, a), hi = std::max(hi, z);
                    }
                    if (!ok || lo > hi) continue;
                    b.lo = lo, b.hi = hi;
                    got = true;
                }
                if (got) by_var[n].push_back(b);
            }
        }
    }
    std::vector<std::string> out;
    auto text = [](const Bound& b) {
        if (b.lo == b.hi) return "== " + std::to_string(b.lo);
        std::string t;
        if (b.lo != INT64_MIN) t += ">= " + std::to_string(b.lo);
        if (b.hi != INT64_MAX) t += std::string(t.empty() ? "" : " and ") + "<= " + std::to_string(b.hi);
        return t;
    };
    for (const auto& [var, bounds] : by_var)
        for (size_t i = 0; i < bounds.size(); ++i)
            for (size_t j = i + 1; j < bounds.size(); ++j) {
                const Bound &a = bounds[i], &b = bounds[j];
                if (std::max(a.lo, b.lo) <= std::min(a.hi, b.hi)) continue;
                out.push_back(var + ": " + a.block + " says " + text(a) + ", " + (b.block == a.block ? std::string("and also ") : b.block + " says ") + text(b));
            }
    return out;
}

}  // namespace blit
