#include "svxtrace.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string trim(std::string_view s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

// The text with comments and strings blanked (newlines kept).
std::string plain(std::string_view s) {
    std::string out(s);
    for (size_t i = 0; i < out.size(); ++i) {
        if (out[i] == '"') {
            out[i] = ' ';
            for (++i; i < out.size() && out[i] != '"' && out[i] != '\n'; ++i) out[i] = ' ';
            if (i < out.size() && out[i] == '"') out[i] = ' ';
        } else if (out.compare(i, 2, "//") == 0) {
            while (i < out.size() && out[i] != '\n') out[i++] = ' ';
        } else if (out.compare(i, 2, "/*") == 0) {
            for (; i < out.size() && out.compare(i, 2, "*/") != 0; ++i)
                if (out[i] != '\n') out[i] = ' ';
            if (i + 1 < out.size()) out[i] = out[i + 1] = ' ', ++i;
        }
    }
    return out;
}

// The names in a stretch of text (not numbers, not after a dot or a $ or a `).
std::vector<std::string> names(std::string_view s) {
    std::vector<std::string> out;
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        if (c == '\'' || std::isdigit(static_cast<unsigned char>(c))) {
            ++i;
            while (i < s.size() && (word_char(s[i]) || s[i] == '\'')) ++i;
            continue;
        }
        if (c == '$' || c == '`' || c == '.') {
            ++i;
            while (i < s.size() && word_char(s[i])) ++i;
            continue;
        }
        if (!word_char(c)) {
            ++i;
            continue;
        }
        size_t e = i;
        while (e < s.size() && word_char(s[e])) ++e;
        out.emplace_back(s.substr(i, e - i));
        i = e;
    }
    return out;
}

u32 line_of(std::string_view s, size_t off) { return static_cast<u32>(std::count(s.begin(), s.begin() + static_cast<std::ptrdiff_t>(std::min(off, s.size())), '\n') + 1); }

std::string line_text(std::string_view s, u32 line) {
    size_t at = 0;
    for (u32 l = 1; l < line && at != std::string_view::npos; ++l) {
        at = s.find('\n', at);
        if (at != std::string_view::npos) ++at;
    }
    if (at == std::string_view::npos) return {};
    const size_t e = s.find('\n', at);
    return trim(s.substr(at, e == std::string_view::npos ? std::string_view::npos : e - at));
}

// A module's text from its line to its endmodule: where it starts and ends in the file's text.
bool module_span(std::string_view text, u32 line, size_t* from, size_t* to) {
    size_t at = 0;
    for (u32 l = 1; l < line && at != std::string_view::npos; ++l) {
        at = text.find('\n', at);
        if (at != std::string_view::npos) ++at;
    }
    if (at == std::string_view::npos) return false;
    *from = at;
    size_t e = at;
    for (;;) {
        e = text.find("endmodule", e);
        if (e == std::string_view::npos) {
            *to = text.size();
            return true;
        }
        if ((e == 0 || !word_char(text[e - 1])) && (e + 9 >= text.size() || !word_char(text[e + 9]))) {
            *to = e;
            return true;
        }
        e += 9;
    }
}

struct Driver {
    size_t off = 0;                  // where its statement is (in the file's text)
    std::vector<std::string> reads;  // the module's signals it reads (its condition's too)
    std::string inst, port;          // (an instance's output: the instance, its port)
};

const std::set<std::string>& keywords() {
    static const std::set<std::string> k = {"if", "else", "begin", "end", "case", "casez", "casex", "endcase", "always", "always_ff", "always_comb", "always_latch",
                                             "posedge", "negedge", "or", "and", "assign", "default", "for", "unique", "priority", "initial", "logic", "wire", "reg"};
    return k;
}

// The statements of a module that drive `sig`.
std::vector<Driver> drivers(const HdlIndex& ix, const HdlModule& m, std::string_view text, size_t from, size_t to, const std::string& sig) {
    std::vector<Driver> out;
    const std::string_view body = text.substr(from, to - from);
    // Statements: from the last ; (or begin, end, endcase) to the next ;.
    size_t start = 0;
    for (size_t i = 0; i <= body.size(); ++i) {
        const bool end = i == body.size() || body[i] == ';';
        if (!end) continue;
        const std::string_view st = body.substr(start, i - start);
        const size_t st_at = start;
        start = i + 1;
        // (where it says the signal is assigned: sig = / sig <= / sig[..] <= / {.., sig, ..} =)
        for (size_t k = 0; k < st.size(); ++k) {
            if (!(st.compare(k, sig.size(), sig) == 0 && (k == 0 || !word_char(st[k - 1])) && (k + sig.size() >= st.size() || !word_char(st[k + sig.size()])))) continue;
            if (k > 0 && st[k - 1] == '.') continue;
            size_t e = k + sig.size();
            while (e < st.size() && st[e] == ' ') ++e;
            while (e < st.size() && st[e] == '[') {
                int depth = 0;
                for (; e < st.size(); ++e) {
                    if (st[e] == '[') ++depth;
                    else if (st[e] == ']' && --depth == 0) break;
                }
                ++e;
                while (e < st.size() && st[e] == ' ') ++e;
            }
            while (e < st.size() && (st[e] == '}' || st[e] == ',' || st[e] == ' ' || word_char(st[e]))) {  // ({a, sig} =)
                if (st[e] == '}') {
                    ++e;
                    while (e < st.size() && st[e] == ' ') ++e;
                    break;
                }
                ++e;
            }
            const bool assigned = e < st.size() && ((st[e] == '=' && (e + 1 >= st.size() || st[e + 1] != '=')) || st.compare(e, 2, "<=") == 0);
            // (an output port of an instance: .port(sig))
            size_t p = k;
            while (p > 0 && st[p - 1] == ' ') --p;
            const bool in_port = p > 0 && st[p - 1] == '(';
            if (assigned) {
                // (`<=` in a condition is a comparison: the statement must start before it, plainly)
                const size_t rhs = e + (st[e] == '<' ? 2 : 1);
                Driver d;
                d.off = from + st_at + (st.find_first_not_of(" \t\r\n") == std::string_view::npos ? 0 : st.find_first_not_of(" \t\r\n"));
                std::vector<std::string> before = names(st.substr(0, k));
                for (const std::string& n : names(st.substr(rhs))) before.push_back(n);
                // (the clock and its edge, @(posedge clk): read but never the X's source; kept, the values decide)
                std::set<std::string> seen;
                for (const std::string& n : before)
                    if (n != sig && !keywords().contains(n) && m.signals.contains(n) && seen.insert(n).second) d.reads.push_back(n);
                out.push_back(std::move(d));
                break;
            }
            if (in_port) {
                size_t q = p - 1;
                while (q > 0 && st[q - 1] == ' ') --q;
                size_t b = q;
                while (b > 0 && word_char(st[b - 1])) --b;
                if (b == 0 || st[b - 1] != '.') continue;
                const std::string port(st.substr(b, q - b));
                // (the instance: the last one declared before this statement's end)
                const HdlInstance* inst = nullptr;
                const u32 ln = line_of(text, from + st_at + k);
                for (const HdlInstance& in : m.instances)
                    if (in.at.line <= ln && (!inst || in.at.line > inst->at.line)) inst = &in;
                if (!inst) continue;
                const auto sub = ix.modules.find(inst->module);
                if (sub == ix.modules.end()) continue;
                bool output = false;
                for (const HdlPort& pt : sub->second.ports)
                    if (pt.name == port) output = pt.dir == "output" || pt.dir == "inout";
                if (!output) continue;
                Driver d;
                d.off = from + st_at + k;
                d.inst = inst->scope.empty() ? inst->name : inst->scope + "." + inst->name;
                d.port = port;
                out.push_back(std::move(d));
                break;
            }
        }
    }
    return out;
}

// The module a dump's path is in, and the path's scope as the dump writes it.
struct Where {
    const HdlModule* m = nullptr;
    std::string scope;  // "tb.dut.u_rx"
    std::string parent_scope;
    const HdlModule* parent = nullptr;
    const HdlInstance* inst = nullptr;  // (the instance this scope is, in its parent)
    std::string sig;
};

bool locate(const HdlIndex& ix, const std::string& path, Where* w) {
    std::vector<std::string> parts;
    for (size_t at = 0; at <= path.size();) {
        size_t e = path.find('.', at);
        if (e == std::string::npos) e = path.size();
        parts.push_back(path.substr(at, e - at));
        at = e + 1;
    }
    if (parts.size() < 2) return false;
    w->sig = parts.back();
    if (const size_t b = w->sig.find('['); b != std::string::npos) w->sig.resize(b);
    size_t first = 0;
    if (parts[0] == "TOP" && parts.size() > 2) first = 1;  // (Verilator's)
    auto top = ix.modules.find(parts[first]);
    if (top == ix.modules.end()) return false;
    const HdlModule* m = &top->second;
    std::string scope;
    for (size_t i = 0; i <= first; ++i) scope += (scope.empty() ? "" : ".") + parts[i];
    for (size_t i = first + 1; i + 1 < parts.size(); ++i) {
        // (an instance, or a generate block's name before it: g_loop[2].u)
        const HdlInstance* found = nullptr;
        std::string name = parts[i];
        for (const HdlInstance& in : m->instances)
            if (in.name == name || (in.name + "[") == name.substr(0, in.name.size() + 1)) found = &in;
        if (!found) {
            scope += "." + parts[i];  // (a generate block: the same module)
            continue;
        }
        const auto sub = ix.modules.find(found->module);
        if (sub == ix.modules.end()) return false;
        w->parent = m, w->parent_scope = scope, w->inst = found;
        m = &sub->second;
        scope += "." + parts[i];
    }
    w->m = m, w->scope = scope;
    return true;
}

}  // namespace

bool x_unknown(std::string_view bits) {
    for (const char c : bits)
        if (c == 'x' || c == 'X' || c == 'z' || c == 'Z') return true;
    return false;
}

std::vector<XStep> x_trace(const HdlIndex& ix, const std::function<bool(const std::string&, std::string*)>& read, const std::function<bool(const std::string&, std::string*)>& value,
                           const std::string& start, u32 most) {
    std::vector<XStep> out;
    std::set<std::string> seen;
    std::string path = start;
    while (out.size() < most) {
        XStep step;
        step.path = path;
        if (!value(path, &step.value)) {
            step.why = "the dump has no " + path;
            out.push_back(std::move(step));
            break;
        }
        if (!seen.insert(path).second) {
            step.why = "it goes round: " + path + " is X because of itself (a loop through a register never reset)";
            out.push_back(std::move(step));
            break;
        }
        if (!x_unknown(step.value)) {
            step.why = out.empty() ? "it is not X or Z at this time" : "";
            out.push_back(std::move(step));
            break;
        }
        Where w;
        if (!locate(ix, path, &w) || !w.m) {
            step.why = "the sources have no module for " + path.substr(0, path.rfind('.'));
            out.push_back(std::move(step));
            break;
        }
        const HdlModule& m = *w.m;
        std::string text;
        if (!read(m.at.file, &text)) {
            step.why = "could not read " + m.at.file;
            out.push_back(std::move(step));
            break;
        }
        const std::string p = plain(text);
        size_t from = 0, to = 0;
        module_span(p, m.at.line, &from, &to);
        const std::vector<Driver> ds = drivers(ix, m, p, from, to, w.sig);
        if (const auto decl = m.signals.find(w.sig); decl != m.signals.end()) step.at = decl->second;
        std::string next;
        const Driver* used = nullptr;
        for (const Driver& d : ds) {
            if (!d.inst.empty()) {  // (an instance's output: its port inside it)
                const std::string n = w.scope + "." + d.inst + "." + d.port;
                std::string b;
                if (value(n, &b) && x_unknown(b) && !seen.contains(n)) next = n, used = &d;
            } else {
                for (const std::string& r : d.reads) {
                    const std::string n = w.scope + "." + r;
                    std::string b;
                    if (value(n, &b) && x_unknown(b) && !seen.contains(n)) {
                        next = n, used = &d;
                        break;
                    }
                }
            }
            if (used) break;
        }
        if (used || !ds.empty()) {
            const Driver& d = used ? *used : ds.front();
            step.at = {m.at.file, line_of(p, d.off), 0};
            step.line = line_text(text, step.at.line);
        } else if (!step.at.file.empty()) {
            step.line = line_text(text, step.at.line);
        }
        if (!next.empty()) {
            out.push_back(std::move(step));
            path = next;
            continue;
        }
        // No driver reads an X: an input port's X came from the instance above.
        bool input = false;
        for (const HdlPort& pt : m.ports)
            if (pt.name == w.sig) input = pt.dir == "input" || pt.dir == "inout";
        if (ds.empty() && input && w.parent && w.inst) {
            std::string ptext;
            if (read(w.parent->at.file, &ptext)) {
                const std::string pp = plain(ptext);
                // (the instance's statement: from its line to its ';')
                size_t at = 0;
                for (u32 l = 1; l < w.inst->at.line && at != std::string::npos; ++l) {
                    at = pp.find('\n', at);
                    if (at != std::string::npos) ++at;
                }
                if (at != std::string::npos) {
                    const size_t semi = pp.find(';', at);
                    const std::string_view st = std::string_view(pp).substr(at, semi == std::string::npos ? std::string::npos : semi - at);
                    const size_t k = st.find("." + w.sig);
                    std::vector<std::string> conn;
                    if (k != std::string_view::npos) {
                        size_t o = st.find('(', k);
                        if (o != std::string_view::npos) {
                            int depth = 0;
                            size_t e = o;
                            for (; e < st.size(); ++e) {
                                if (st[e] == '(') ++depth;
                                else if (st[e] == ')' && --depth == 0) break;
                            }
                            conn = names(st.substr(o + 1, e - o - 1));
                            step.at = {w.parent->at.file, line_of(pp, at + k), 0};
                            step.line = line_text(ptext, step.at.line);
                        }
                    } else if (st.find(".*") != std::string_view::npos) {  // (.* : the same name above)
                        conn.push_back(w.sig);
                    }
                    for (const std::string& c : conn) {
                        const std::string n = w.parent_scope + "." + c;
                        std::string b;
                        if (w.parent->signals.contains(c) && value(n, &b) && x_unknown(b) && !seen.contains(n)) {
                            next = n;
                            break;
                        }
                    }
                }
            }
            if (!next.empty()) {
                out.push_back(std::move(step));
                path = next;
                continue;
            }
            step.why = "an input given X or Z by the instance above, from nothing the dump has";
        } else if (ds.empty() && input) {
            step.why = "an input of the top: the testbench gives it X or Z";
        } else if (ds.empty()) {
            const bool z = step.value.find_first_of("zZ") != std::string::npos;
            step.why = z ? "nothing drives it (Z)" : "nothing in the sources assigns it";
        } else {
            step.why = "its driver reads nothing that is X here: the X starts on this line (a register not reset yet, an X written, or a value out of range)";
        }
        out.push_back(std::move(step));
        break;
    }
    return out;
}

}  // namespace blit
