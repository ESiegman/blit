#include "svxtrace.hpp"

#include <algorithm>
#include <cctype>
#include <set>

#include "strutil.hpp"
#include "hdlexpr.hpp"

namespace blit {

namespace {

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

std::string trim(std::string_view s) { return std::string(str_trim(s, kIsSpace)); }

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

// Where a statement's `<=` assigns, if one does: the first operator outside
// parentheses. Every other `<=` compares (in an if's condition, after the
// statement's = or <=). `in_for`: whether the statement starts between the
// ;s of a for's parentheses, and then whether the next one does.
struct Assigns {
    size_t nonblocking = std::string_view::npos;
};
Assigns assigns_at(std::string_view st, bool* in_for) {
    Assigns out;
    int depth = *in_for ? 1 : 0;
    bool any = false, a_for = *in_for;
    for (size_t k = 0; k < st.size(); ++k) {
        const char c = st[k];
        if (c == '(' || c == '[' || c == '{') {
            if (depth++ == 0) {
                size_t e = k;
                while (e > 0 && std::isspace(static_cast<unsigned char>(st[e - 1]))) --e;
                a_for = c == '(' && e >= 3 && st.substr(e - 3, 3) == "for" && (e == 3 || !word_char(st[e - 4]));
            }
        } else if (c == ')' || c == ']' || c == '}') {
            depth = std::max(0, depth - 1);
        } else if (depth == 0 && !any && c == '<' && st.substr(k, 2) == "<=") {
            out.nonblocking = k++, any = true;
        } else if (c == '=' || c == '!' || c == '<' || c == '>') {  // (==, !=, >=, <<< and the like passed whole)
            const size_t from = k;
            while (k + 1 < st.size() && (st[k + 1] == '=' || st[k + 1] == '<' || st[k + 1] == '>')) ++k;
            if (depth == 0 && c == '=' && k == from) any = true;
        }
    }
    *in_for = depth > 0 && a_for;
    return out;
}

// What an instance's statement connects to a port, "sig" of ".port(sig)"
// (".port" alone: the same name), and where; false if it does not name it.
bool connected(std::string_view st, const std::string& port, std::string_view* to, size_t* at) {
    for (size_t k = 0; (k = st.find("." + port, k)) != std::string_view::npos; ++k) {
        size_t o = k + 1 + port.size();
        if (o < st.size() && (word_char(st[o]) || st[o] == '$')) continue;  // (.rst_n, asked for rst)
        *at = k;
        while (o < st.size() && std::isspace(static_cast<unsigned char>(st[o]))) ++o;
        if (o >= st.size() || st[o] != '(') return *to = st.substr(k + 1, port.size()), true;
        size_t e = o;
        for (int depth = 0; e < st.size(); ++e) {
            if (st[e] == '(') ++depth;
            else if (st[e] == ')' && --depth == 0) break;
        }
        return *to = st.substr(o + 1, e - o - 1), true;
    }
    return false;
}

// The statements of a module that drive `sig`.
std::vector<Driver> drivers(const HdlIndex& ix, const HdlModule& m, std::string_view text, size_t from, size_t to, const std::string& sig) {
    std::vector<Driver> out;
    const std::string_view body = text.substr(from, to - from);
    // Statements: from the last ; (or begin, end, endcase) to the next ;.
    size_t start = 0;
    bool in_for = false;  // (between the ;s of a for's parentheses)
    for (size_t i = 0; i <= body.size(); ++i) {
        const bool end = i == body.size() || body[i] == ';';
        if (!end) continue;
        const std::string_view st = body.substr(start, i - start);
        const size_t st_at = start;
        start = i + 1;
        const Assigns assigns = assigns_at(st, &in_for);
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
            const bool assigned = e < st.size() && ((st[e] == '=' && (e + 1 >= st.size() || st[e + 1] != '=')) || (st.compare(e, 2, "<=") == 0 && e == assigns.nonblocking));
            // (an output port of an instance: .port(sig))
            size_t p = k;
            while (p > 0 && st[p - 1] == ' ') --p;
            const bool in_port = p > 0 && st[p - 1] == '(';
            if (assigned) {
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
    std::vector<HdlParamValue> params;  // (the module's, as the instances down to it give them)
};

// A module's parameters and localparams by name, those that are numbers:
// what an instance in it is given is worked out from.
std::map<std::string, std::string> numbers_of(const HdlModule& m, const std::vector<HdlParamValue>& params) {
    std::map<std::string, std::string> out;
    for (const HdlParamValue& p : params)
        if (u64 v = 0; HdlExpr::literal(p.value, &v)) out[p.name] = p.value;
    for (const HdlParam& p : m.params) {
        HdlExpr e;
        u64 v = 0;
        if (p.local && e.parse(p.value, nullptr) && e.eval([&](const std::string& n, u64* x) { return out.contains(n) && HdlExpr::literal(out[n], x); }, &v)) out[p.name] = std::to_string(v);
    }
    return out;
}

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
    w->params = hdl_param_values(*m, nullptr, {});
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
        w->params = hdl_param_values(sub->second, found, numbers_of(*m, w->params));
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
                    size_t k = 0;
                    std::string_view tied;
                    std::vector<std::string> conn;
                    if (connected(st, w.sig, &tied, &k)) {
                        conn = names(tied);
                        step.at = {w.parent->at.file, line_of(pp, at + k), 0};
                        step.line = line_text(ptext, step.at.line);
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

// ---------------------------------------------------------------- why a value

namespace {

struct Tok {
    std::string text;
    size_t off = 0;
};

// The module's text as words, numbers and marks (:: one), each where it is.
std::vector<Tok> tokens(std::string_view s, size_t from, size_t to) {
    std::vector<Tok> out;
    for (size_t i = from; i < to;) {
        const char c = s[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        const size_t at = i;
        if (word_char(c) || c == '$' || c == '`' || c == '\'') {
            ++i;
            while (i < to && (word_char(s[i]) || s[i] == '$' || s[i] == '\'' || s[i] == '?')) ++i;
        } else if (s.compare(i, 2, "::") == 0) {
            i += 2;
        } else {
            ++i;
        }
        out.push_back({std::string(s.substr(at, i - at)), at});
    }
    return out;
}

struct Assign {
    size_t off = 0;  // the statement's start
    std::vector<std::string> targets;
    std::string rhs;
    std::vector<WhyCond> conds;
    int block = 0;
    bool seq = false, initial = false;
};

struct Block {
    bool seq = false, initial = false;
    std::vector<std::pair<std::string, bool>> edges;  // (name, posedge)
};

// The names an assignment's left side sets: not those in its indexes.
std::vector<std::string> targets(std::string_view lhs) {
    std::string t;
    int depth = 0;
    for (const char c : lhs) {
        if (c == '[') ++depth;
        else if (c == ']') --depth;
        else if (depth == 0) t += c;
    }
    return names(t);
}

class Parser {
public:
    Parser(std::string_view text, std::vector<Tok> toks) : s_(text), t_(std::move(toks)) {}
    std::vector<Assign> assigns;
    std::vector<Block> blocks;

    void module() {
        while (i_ < t_.size()) {
            const std::string& w = t_[i_].text;
            if (w == "assign") {
                ++i_;
                blocks.push_back({});
                simple(static_cast<int>(blocks.size() - 1), {});
            } else if (w == "always" || w == "always_ff" || w == "always_comb" || w == "always_latch" || w == "initial") {
                ++i_;
                Block b;
                b.initial = w == "initial";
                if (at("@")) {
                    ++i_;
                    if (at("(")) {
                        const size_t open = i_, close = match(i_);
                        for (size_t k = open + 1; k + 1 < close; ++k)
                            if (t_[k].text == "posedge" || t_[k].text == "negedge") b.edges.emplace_back(t_[k + 1].text, t_[k].text == "posedge");
                        i_ = close;
                    } else if (at("*")) {
                        ++i_;
                    }
                } else if (at("#")) {
                    ++i_;
                    if (at("(")) i_ = match(i_);
                    else ++i_;
                }
                b.seq = !b.edges.empty();
                blocks.push_back(std::move(b));
                stmt(static_cast<int>(blocks.size() - 1), {});
            } else {
                ++i_;
            }
        }
    }

private:
    std::string_view s_;
    std::vector<Tok> t_;
    size_t i_ = 0;

    bool at(std::string_view w) const { return i_ < t_.size() && t_[i_].text == w; }
    // Just past the ( [ { at k's match.
    size_t match(size_t k) const {
        int depth = 0;
        for (; k < t_.size(); ++k) {
            const std::string& w = t_[k].text;
            if (w == "(" || w == "[" || w == "{") ++depth;
            else if ((w == ")" || w == "]" || w == "}") && --depth == 0) return k + 1;
        }
        return t_.size();
    }
    std::string text(size_t a, size_t b) const {  // tokens [a, b)
        if (a >= b || a >= t_.size()) return {};
        const size_t e = b < t_.size() ? t_[b].off : s_.size();
        return trim(s_.substr(t_[a].off, e - t_[a].off));
    }
    std::string group() {  // a ( … )'s inside, past it
        if (!at("(")) return {};
        const size_t a = i_, b = match(i_);
        i_ = b;
        return text(a + 1, b - 1);
    }
    u32 line(size_t k) const { return line_of(s_, k < t_.size() ? t_[k].off : s_.size()); }
    WhyCond cond(const std::string& txt, const std::string& shown, bool want, size_t k) const {
        WhyCond c;
        c.text = txt, c.shown = shown, c.want = want;
        c.at.line = line(k);
        return c;
    }

    void stmt(int block, std::vector<WhyCond> conds) {
        while (at("unique") || at("unique0") || at("priority")) ++i_;
        if (i_ >= t_.size()) return;
        const std::string w = t_[i_].text;
        if (w == "begin" || w == "fork") {
            ++i_;
            if (at(":")) i_ += 2;
            while (i_ < t_.size() && !at("end") && !at("join") && !at("join_any") && !at("join_none") && !at("endmodule")) {
                const size_t was = i_;
                stmt(block, conds);
                if (i_ == was) ++i_;
            }
            ++i_;
            if (at(":")) i_ += 2;
            return;
        }
        if (w == "if") {
            const size_t k = i_++;
            const std::string c = group();
            conds.push_back(cond(c, "if (" + c + ")", true, k));
            stmt(block, conds);
            conds.pop_back();
            if (at("else")) {
                const size_t e = i_++;
                conds.push_back(cond(c, "else of if (" + c + ")", false, e));
                stmt(block, conds);
            }
            return;
        }
        if (w == "case" || w == "casez" || w == "casex") {
            const size_t k = i_++;
            const std::string sel = group();
            if (at("inside")) ++i_;
            std::vector<std::string> all;
            std::vector<std::pair<size_t, size_t>> defaults;  // (the assignments made under default: from, to)
            while (i_ < t_.size() && !at("endcase") && !at("endmodule")) {
                const size_t item = i_;
                if (at("default")) {
                    ++i_;
                    if (at(":")) ++i_;
                    const size_t from = assigns.size();
                    conds.push_back(cond("", "case (" + sel + ") default:", true, item));
                    stmt(block, conds);
                    conds.pop_back();
                    defaults.emplace_back(from, assigns.size());
                    continue;
                }
                // (its labels: to the : outside brackets)
                std::vector<std::string> labels;
                size_t a = i_;
                for (; i_ < t_.size() && !at(":") && !at("endcase"); ) {
                    if (at("(") || at("[") || at("{")) {
                        i_ = match(i_);
                        continue;
                    }
                    if (at(",")) {
                        labels.push_back(text(a, i_));
                        a = ++i_;
                        continue;
                    }
                    ++i_;
                }
                labels.push_back(text(a, i_));
                if (!at(":")) break;
                ++i_;
                std::string test, shown;
                for (const std::string& l : labels) {
                    test += (test.empty() ? "" : " || ") + std::string("(") + sel + ") == (" + l + ")";
                    shown += (shown.empty() ? "" : ", ") + l;
                    all.push_back(l);
                }
                conds.push_back(cond(test, "case (" + sel + ") " + shown + ":", true, item));
                const size_t was = i_;
                stmt(block, conds);
                conds.pop_back();
                if (i_ == was) ++i_;
            }
            ++i_;  // (endcase)
            std::string none;
            for (const std::string& l : all) none += (none.empty() ? "" : " || ") + std::string("(") + sel + ") == (" + l + ")";
            for (const auto& [from, to] : defaults)
                for (size_t n = from; n < to; ++n) {
                    WhyCond& c = assigns[n].conds[conds.size()];
                    c.text = none.empty() ? "1" : none;
                    c.want = none.empty();
                }
            (void)k;
            return;
        }
        if (w == "for" || w == "while" || w == "repeat" || w == "foreach") {
            ++i_;
            group();
            stmt(block, conds);
            return;
        }
        if (w == "forever") {
            ++i_;
            stmt(block, conds);
            return;
        }
        if (w == "@" || w == "#" || w == "wait") {  // (a wait in a testbench's block: past it)
            ++i_;
            if (at("(")) i_ = match(i_);
            else if (!at(";")) ++i_;
            stmt(block, conds);
            return;
        }
        if (w == ";") {
            ++i_;
            return;
        }
        if (w == "end" || w == "endcase" || w == "endmodule" || w == "else") return;
        simple(block, conds);
    }

    // A statement to its ; (an assignment, else passed).
    void simple(int block, const std::vector<WhyCond>& conds) {
        const size_t a = i_;
        while (i_ < t_.size() && !at(";")) {
            if (at("(") || at("[") || at("{")) i_ = match(i_);
            else if (at("end") || at("endmodule")) return;
            else ++i_;
        }
        const std::string st = text(a, i_);
        if (i_ < t_.size()) ++i_;
        int depth = 0;
        for (size_t k = 0; k < st.size(); ++k) {
            const char c = st[k];
            if (c == '(' || c == '[' || c == '{') ++depth;
            else if (c == ')' || c == ']' || c == '}') --depth;
            if (depth) continue;
            size_t lhs_end = std::string::npos, rhs_at = 0;
            if (c == '<' && k + 1 < st.size() && st[k + 1] == '=') lhs_end = k, rhs_at = k + 2;
            else if (c == '=' && (k + 1 >= st.size() || st[k + 1] != '=') && (k == 0 || std::string_view("=!<>").find(st[k - 1]) == std::string_view::npos))
                lhs_end = k > 0 && std::string_view("+-*/|&^").find(st[k - 1]) != std::string_view::npos ? k - 1 : k, rhs_at = k + 1;
            if (lhs_end == std::string::npos) continue;
            Assign as;
            as.off = t_[a].off;
            as.targets = targets(st.substr(0, lhs_end));
            std::string rhs = trim(std::string_view(st).substr(rhs_at));
            if (rhs.starts_with("#")) {  // (q <= #1 d)
                size_t e = 1;
                while (e < rhs.size() && !std::isspace(static_cast<unsigned char>(rhs[e]))) ++e;
                rhs = trim(std::string_view(rhs).substr(e));
            }
            if (lhs_end != k) rhs = trim(st.substr(0, lhs_end)) + " " + st[lhs_end] + " (" + rhs + ")";  // (a += b: a + (b))
            as.rhs = rhs;
            as.conds = conds;
            as.block = block;
            as.seq = blocks[static_cast<size_t>(block)].seq;
            as.initial = blocks[static_cast<size_t>(block)].initial;
            assigns.push_back(std::move(as));
            return;
        }
    }
};

bool bits_number(std::string_view bits, u64* v) {
    if (bits.empty() || x_unknown(bits)) return false;
    *v = 0;
    const size_t from = bits.size() > 64 ? bits.size() - 64 : 0;
    for (size_t i = from; i < bits.size(); ++i) *v = (*v << 1) | (bits[i] == '1' ? 1 : 0);
    return true;
}

// pkg::NAME as NAME (the lookup knows the names, not their packages).
std::string unscoped(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s.compare(i, 2, "::") == 0) {
            while (!out.empty() && word_char(out.back())) out.pop_back();
            ++i;
            continue;
        }
        out += s[i];
    }
    return out;
}

}  // namespace

WhyValue why_value(const HdlIndex& ix, const std::function<bool(const std::string&, std::string*)>& read, const WhyDump& value, const std::string& path, u64 t) {
    WhyValue out;
    out.path = path;
    if (!value(path, t, &out.value, &out.since)) {
        out.why = "the dump has no value for " + path + " at " + std::to_string(t);
        return out;
    }
    out.sampled = t;
    Where w;
    if (!locate(ix, path, &w) || !w.m) {
        out.why = "the sources have no module for " + path.substr(0, path.rfind('.'));
        return out;
    }
    const HdlModule& m = *w.m;
    std::string text;
    if (!read(m.at.file, &text)) {
        out.why = "could not read " + m.at.file;
        return out;
    }
    if (const auto decl = m.signals.find(w.sig); decl != m.signals.end()) out.at = decl->second, out.line = line_text(text, out.at.line);
    const std::string p = plain(text);
    size_t from = 0, to = 0;
    module_span(p, m.at.line, &from, &to);
    Parser ps(p, tokens(p, from, to));
    ps.module();
    std::vector<size_t> cands;
    for (size_t i = 0; i < ps.assigns.size(); ++i)
        if (std::ranges::find(ps.assigns[i].targets, w.sig) != ps.assigns[i].targets.end()) cands.push_back(i);

    // A name's value at a time: the dump's, else a parameter's, else an enum's name's.
    std::function<bool(const std::string&, u64, u64*, int)> lookup = [&](const std::string& name, u64 at, u64* v, int depth) -> bool {
        std::string bits;
        u64 since = 0;
        if (value(w.scope + "." + name, at, &bits, &since)) return bits_number(bits, v);
        if (depth > 8) return false;
        for (const HdlParam& pr : m.params) {
            if (pr.name != name) continue;
            if (!pr.local)
                for (const HdlParamValue& has : w.params)
                    if (has.name == name) {
                        if (HdlExpr::literal(has.value, v)) return true;
                        if (has.given) return false;  // (given something that is not known here: not its default)
                    }
            HdlExpr e;
            if (!e.parse(unscoped(pr.value), nullptr)) return false;
            return e.eval([&](const std::string& n, u64* x) { return lookup(n, at, x, depth + 1); }, v);
        }
        auto in = [&](const HdlEnum& en) {
            for (const auto& [val, n] : en)
                if (n == name) return *v = val, true;
            return false;
        };
        if (const auto it = m.values.find(name); it != m.values.end()) {
            if (const auto e = m.enums.find(it->second); e != m.enums.end() && in(e->second)) return true;
            if (const auto e = ix.enums.find(it->second); e != ix.enums.end() && in(e->second)) return true;
        }
        for (const auto& [sig, en] : m.case_names)
            if (in(en)) return true;
        for (const auto& [type, en] : ix.enums)
            if (in(en)) return true;
        return false;
    };
    // An expression's value at a time (~x of a one-bit x read as !x: the values are 64 bits wide).
    auto eval = [&](const std::string& src, u64 at, u64* v) {
        std::string e = unscoped(src);
        for (size_t k = 0; k < e.size(); ++k) {
            if (e[k] != '~' || (k + 1 < e.size() && (e[k + 1] == '&' || e[k + 1] == '|' || e[k + 1] == '^'))) continue;
            size_t a = k + 1;
            while (a < e.size() && e[a] == ' ') ++a;
            size_t b = a;
            while (b < e.size() && word_char(e[b])) ++b;
            if (b == a || (b < e.size() && (e[b] == '[' || e[b] == '('))) continue;
            std::string bits;
            u64 since = 0;
            if (value(w.scope + "." + e.substr(a, b - a), at, &bits, &since) && bits.size() == 1) e[k] = '!';
        }
        HdlExpr x;
        if (!x.parse(e, nullptr)) return false;
        return x.eval([&](const std::string& n, u64* r) { return lookup(n, at, r, 0); }, v);
    };
    // Each condition on an assignment's way, worked out at a time; whether all held (-1: one could not be worked out).
    auto weigh = [&](std::vector<WhyCond>& cs, u64 at) {
        int all = 1;
        for (WhyCond& c : cs) {
            u64 v = 0;
            c.known = eval(c.text, at, &v);
            c.held = c.known && ((v != 0) == c.want);
            if (!c.known) all = -1;
            else if (!c.held) return 0;
        }
        return all;
    };
    auto edge_at = [&](const std::string& name, bool pos, u64 at) {
        std::string bits;
        u64 since = 0;
        return value(w.scope + "." + name, at, &bits, &since) && since == at && bits == (pos ? "1" : "0");
    };
    auto clock_of = [&](const Block& b) -> std::pair<std::string, bool> {
        for (const auto& e : b.edges)
            if (e.first.find("clk") != std::string::npos || e.first.find("clock") != std::string::npos) return e;
        return b.edges.empty() ? std::pair<std::string, bool>{} : b.edges.front();
    };
    // When a block's inputs were read for a change at `at`: just before its clock's edge; at an asynchronous edge, at it.
    auto sample_of = [&](const Block& b, u64 at, bool* sure) {
        if (!b.seq) return at;
        const auto clk = clock_of(b);
        if (edge_at(clk.first, clk.second, at)) return at ? at - 1 : 0;
        for (const auto& e : b.edges)
            if (edge_at(e.first, e.second, at)) return at;
        *sure = false;
        return at ? at - 1 : 0;
    };
    // The assignment that set it at `at`: the last, in each block, whose conditions all held.
    auto choose = [&](u64 at, std::vector<WhyCond>* conds_out, u64* sampled, bool* sure, size_t* best) {
        *best = SIZE_MAX;
        int best_state = 0;
        for (const size_t i : cands) {
            const Assign& as = ps.assigns[i];
            const Block& b = ps.blocks[static_cast<size_t>(as.block)];
            if (b.initial && at != 0) continue;
            bool s = true;
            const u64 smp = sample_of(b, at, &s);
            std::vector<WhyCond> cs = as.conds;
            const int st = weigh(cs, smp);
            if (st == 0) continue;
            // (a later one in the same block wins: what the block leaves it as)
            if (*best != SIZE_MAX && ps.assigns[*best].block != as.block && best_state == 1 && st != 1) continue;
            if (*best != SIZE_MAX && ps.assigns[*best].block == as.block && st != 1) *sure = false;
            *best = i, best_state = st, *conds_out = std::move(cs), *sampled = smp;
            if (!s || st != 1) *sure = false;
        }
        return *best != SIZE_MAX;
    };

    std::set<std::string> asked;
    auto add_reads = [&](const std::string& src, u64 at) {
        for (const std::string& n : names(unscoped(src))) {
            if (n == w.sig || keywords().contains(n) || !m.signals.contains(n) || !asked.insert(n).second) continue;
            if (std::ranges::any_of(m.params, [&](const HdlParam& pr) { return pr.name == n; })) continue;  // (a parameter: no value in time)
            WhyRead r;
            r.name = n, r.path = w.scope + "." + n;
            u64 since = 0;
            if (!value(r.path, at, &r.value, &since)) r.path.clear();
            else if (std::ranges::find(out.follow, r.path) == out.follow.end()) out.follow.push_back(r.path);
            out.reads.push_back(std::move(r));
        }
    };

    if (!cands.empty()) {
        size_t best = SIZE_MAX;
        bool sure = true;
        u64 sampled = out.since;
        std::vector<WhyCond> conds;
        if (!choose(out.since, &conds, &sampled, &sure, &best)) {
            // (none held: the closest, said so)
            best = cands.front();
            const Assign& as = ps.assigns[best];
            bool s = true;
            sampled = sample_of(ps.blocks[static_cast<size_t>(as.block)], out.since, &s);
            conds = as.conds;
            for (WhyCond& c : conds) {
                u64 v = 0;
                c.known = eval(c.text, sampled, &v);
                c.held = c.known && ((v != 0) == c.want);
            }
            sure = false;
            out.why = "no assignment's conditions all held when it took this value: the first is shown";
        }
        const Assign& as = ps.assigns[best];
        const Block& b = ps.blocks[static_cast<size_t>(as.block)];
        out.sequential = b.seq;
        if (b.seq) out.clock = w.scope + "." + clock_of(b).first;
        out.sampled = b.seq ? sampled : t;
        out.at = {m.at.file, line_of(p, as.off), 0};
        out.line = line_text(text, out.at.line);
        out.rhs = as.rhs;
        out.conds = std::move(conds);
        for (WhyCond& c : out.conds) {
            c.at.file = m.at.file;
            if (!b.seq) {  // (a combinational one's: as they are now)
                u64 v = 0;
                c.known = eval(c.text, t, &v);
                c.held = c.known && ((v != 0) == c.want);
            }
        }
        u64 rv = 0, now = 0;
        if (eval(as.rhs, out.sampled, &rv)) {
            const size_t wd = out.value.size();
            if (wd && wd < 64) rv &= (u64{1} << wd) - 1;
            out.rhs_value = std::to_string(rv);
            if (bits_number(out.value, &now) && now != rv) sure = false;
        }
        out.sure = sure;
        add_reads(as.rhs, out.sampled);
        for (const WhyCond& c : out.conds) add_reads(c.text, out.sampled);
        if (out.since == 0 && b.seq) out.held = "it has had this value since the dump's start";
        // (a register: what its clock's last edge since did)
        if (b.seq && !out.clock.empty()) {
            const auto clk = clock_of(b);
            std::string bits;
            u64 s = 0, te = 0;
            u64 at = t;
            for (int n = 0; n < 4 && value(out.clock, at, &bits, &s); ++n) {
                if (s <= out.since) break;
                if (bits == (clk.second ? "1" : "0")) {
                    te = s;
                    break;
                }
                if (!s) break;
                at = s - 1;
            }
            if (te) {
                std::vector<WhyCond> cs;
                u64 smp = 0;
                bool s2 = true;
                size_t again = SIZE_MAX;
                if (choose(te, &cs, &smp, &s2, &again)) {
                    out.held = "kept since " + std::to_string(out.since) + ": at the clock's last edge, " + std::to_string(te) + ", line " +
                               std::to_string(line_of(p, ps.assigns[again].off)) + " set it again: " + ps.assigns[again].rhs;
                } else {
                    // (none held: the first condition that failed, of the assignment that set it)
                    std::string failed;
                    std::vector<WhyCond> mine = as.conds;
                    for (WhyCond& c : mine) {
                        u64 v = 0;
                        c.known = eval(c.text, te ? te - 1 : 0, &v);
                        if (c.known && (v != 0) != c.want) {
                            failed = c.shown + " did not hold";
                            break;
                        }
                    }
                    out.held = "kept since " + std::to_string(out.since) + ": at the clock's last edge, " + std::to_string(te) + ", no assignment's conditions held" +
                               (failed.empty() ? std::string() : " (" + failed + ")");
                }
            }
        }
        return out;
    }

    // No assignment in the module: an instance's output, an input from above, or nothing.
    for (const Driver& d : drivers(ix, m, p, from, to, w.sig)) {
        if (d.inst.empty()) continue;
        out.at = {m.at.file, line_of(p, d.off), 0};
        out.line = line_text(text, out.at.line);
        out.why = "set by the instance " + d.inst + "'s output ." + d.port;
        out.follow.push_back(w.scope + "." + d.inst + "." + d.port);
        return out;
    }
    bool input = false;
    for (const HdlPort& pt : m.ports)
        if (pt.name == w.sig) input = pt.dir == "input" || pt.dir == "inout";
    if (input && w.parent && w.inst) {
        for (const HdlConn& c : w.inst->conns) {
            if (c.port != w.sig) continue;
            out.at = c.at;
            if (out.at.file.empty()) out.at.file = w.parent->at.file;
            std::string ptext;
            if (read(out.at.file, &ptext)) out.line = line_text(ptext, out.at.line);
            out.why = "an input: the instance above gives it " + (c.expr.empty() ? c.port : c.expr);
            for (const std::string& n : names(c.expr.empty() ? c.port : c.expr))
                if (w.parent->signals.contains(n)) {
                    const std::string q = w.parent_scope + "." + n;
                    std::string bits;
                    u64 s = 0;
                    if (value(q, t, &bits, &s)) out.follow.push_back(q);
                }
            return out;
        }
        if (w.inst->wildcard) {
            out.why = "an input: the instance above gives it its own " + w.sig + " (.*)";
            out.follow.push_back(w.parent_scope + "." + w.sig);
            return out;
        }
        out.why = "an input the instance above leaves unconnected";
        return out;
    }
    if (input) out.why = "an input of the top: the testbench gives it";
    else out.why = "nothing in the sources assigns it";
    return out;
}

}  // namespace blit
