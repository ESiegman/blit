// A VHDL design's entities, architectures and packages read into the same
// index as Verilog's modules (hdlindex.hpp): an entity is a module, its
// generics its parameters and its ports its ports; its architectures'
// signals, constants, enumeration types, generate and block labels and
// component and entity instances are the module's. VHDL is not case
// sensitive and its tools (GHDL, nvc, yosys's GHDL plugin) name things in
// lower case, so the index keeps every name in lower case; an enumeration's
// values keep their spelling for showing.
#include <algorithm>
#include <cctype>
#include <set>

#include "hdlindex.hpp"

namespace blit {

namespace {

struct VTok {
    std::string text, low;  // as written, and in lower case
    bool ident = false;
    u32 line = 0, col = 0;
    u32 off = 0, end = 0;
};

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool word_start(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }
bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

// The text as words and marks: comments (-- and /* */) left out, a string,
// a bit string (x"FF") and a character literal ('0') each one mark, an
// attribute's tick (a'range) a mark of its own.
std::vector<VTok> vtokens(std::string_view s) {
    std::vector<VTok> out;
    u32 line = 1, col = 1;
    size_t i = 0;
    auto step = [&] {
        if (s[i] == '\n') ++line, col = 1;
        else ++col;
        ++i;
    };
    while (i < s.size()) {
        const char c = s[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            step();
            continue;
        }
        if (c == '-' && i + 1 < s.size() && s[i + 1] == '-') {
            while (i < s.size() && s[i] != '\n') step();
            continue;
        }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            step(), step();
            while (i < s.size() && !(s[i] == '*' && i + 1 < s.size() && s[i + 1] == '/')) step();
            if (i < s.size()) step(), step();
            continue;
        }
        VTok t;
        t.line = line, t.col = col, t.off = static_cast<u32>(i);
        if (c == '"') {
            step();
            while (i < s.size()) {
                if (s[i] == '"' && i + 1 < s.size() && s[i + 1] == '"') {
                    step(), step();
                    continue;
                }
                if (s[i] == '"' || s[i] == '\n') break;
                step();
            }
            if (i < s.size() && s[i] == '"') step();
            // (a bit string: the word just before it, x"FF", 8ux"0F", is part of it)
            if (!out.empty() && out.back().end == t.off && (out.back().ident || std::isdigit(static_cast<unsigned char>(out.back().text[0])))) {
                t.line = out.back().line, t.col = out.back().col, t.off = out.back().off;
                out.pop_back();
            }
        } else if (c == '\'') {
            const bool tick = !out.empty() && (out.back().ident || out.back().text == ")" || out.back().text == "]");
            if (!tick && i + 2 < s.size() && s[i + 2] == '\'') step(), step(), step();
            else step();
        } else if (c == '\\') {  // (an extended identifier: \a b\)
            step();
            while (i < s.size() && s[i] != '\\' && s[i] != '\n') step();
            if (i < s.size() && s[i] == '\\') step();
            t.ident = true;
        } else if (word_start(c)) {
            while (i < s.size() && word_char(s[i])) step();
            t.ident = true;
        } else if (std::isdigit(static_cast<unsigned char>(c))) {  // (16#FF#, 1_000, 2.5e-3)
            while (i < s.size() && (word_char(s[i]) || s[i] == '#' || (s[i] == '.' && i + 1 < s.size() && std::isdigit(static_cast<unsigned char>(s[i + 1])))))
                step();
        } else {
            static constexpr std::string_view kTwo[] = {"=>", ":=", "<=", ">=", "/=", "**", "<>", "?=", "??"};
            bool two = false;
            for (std::string_view w : kTwo)
                if (s.substr(i, 2) == w) two = true;
            step();
            if (two) step();
        }
        t.end = static_cast<u32>(i);
        t.text = std::string(s.substr(t.off, t.end - t.off));
        t.low = lower(t.text);
        out.push_back(std::move(t));
    }
    return out;
}

bool reserved(std::string_view w) {
    static const std::set<std::string_view> kWords = {
        "abs",      "access",  "after",     "alias",     "all",      "and",       "architecture", "array",     "assert",   "attribute", "begin",
        "block",    "body",    "buffer",    "bus",       "case",     "component", "configuration", "constant", "context",  "disconnect", "downto",
        "else",     "elsif",   "end",       "entity",    "exit",     "file",      "for",          "function",  "generate", "generic",   "group",
        "guarded",  "if",      "impure",    "in",        "inertial", "inout",     "is",           "label",     "library",  "linkage",   "literal",
        "loop",     "map",     "mod",       "nand",      "new",      "next",      "nor",          "not",       "null",     "of",        "on",
        "open",     "or",      "others",    "out",       "package",  "port",      "postponed",    "procedure", "process",  "protected", "pure",
        "range",    "record",  "register",  "reject",    "rem",      "report",    "return",       "rol",       "ror",      "select",    "severity",
        "shared",   "signal",  "sla",       "sll",       "sra",      "srl",       "subtype",      "then",      "to",       "transport", "type",
        "unaffected", "units", "until",     "use",       "variable", "wait",      "when",         "while",     "with",     "xnor",      "xor",
        "force",    "release", "default",   "parameter", "sequence", "property",  "vunit",        "assume",    "cover",    "fairness",  "restrict"};
    return kWords.contains(w);
}

// The ) that closes the ( at t[open] (the last token if none).
size_t skip_group(const std::vector<VTok>& t, size_t open) {
    int depth = 0;
    for (size_t k = open; k < t.size(); ++k) {
        if (t[k].text == "(") ++depth;
        else if (t[k].text == ")" && --depth == 0) return k;
    }
    return t.empty() ? 0 : t.size() - 1;
}

// The ; that ends the statement from t[k] (outside parentheses).
size_t to_semi(const std::vector<VTok>& t, size_t k, size_t stop) {
    while (k < stop && t[k].text != ";") {
        if (t[k].text == "(") k = skip_group(t, k);
        ++k;
    }
    return std::min(k, stop);
}

std::string text_of(std::string_view src, const std::vector<VTok>& t, size_t from, size_t to) {
    if (from > to || to >= t.size()) return {};
    return std::string(src.substr(t[from].off, t[to].end - t[from].off));
}

// A parenthesized list's items, at depth 0, split by `sep`: each its first and last token.
std::vector<std::pair<size_t, size_t>> items_of(const std::vector<VTok>& t, size_t open, std::string_view sep) {
    std::vector<std::pair<size_t, size_t>> out;
    const size_t close = skip_group(t, open);
    size_t first = open + 1;
    for (size_t k = open + 1; k <= close; ++k) {
        if (k == close || t[k].text == sep) {
            if (k > first) out.emplace_back(first, k - 1);
            first = k + 1;
            continue;
        }
        if (t[k].text == "(") k = skip_group(t, k);
    }
    return out;
}

// A subprogram's end, from its `function` or `procedure` (or `pure`,
// `impure`): its declaration's ;, or its body's last ;.
size_t skip_subprogram(const std::vector<VTok>& t, size_t k, size_t stop) {
    while (k < stop && t[k].low != ";" && t[k].low != "is") {
        if (t[k].text == "(") k = skip_group(t, k);
        ++k;
    }
    if (k >= stop || t[k].low == ";") return k;
    if (k + 1 < stop && t[k + 1].low == "new") return to_semi(t, k, stop);  // (an instance of a generic one)
    // Its declarations (others nested), then its statements to the end that closes it.
    ++k;
    while (k < stop && t[k].low != "begin") {
        if (t[k].low == "function" || t[k].low == "procedure" || t[k].low == "pure" || t[k].low == "impure") k = skip_subprogram(t, k, stop);
        else if (t[k].low == "record" || t[k].low == "protected") {
            const std::string what = t[k].low;
            while (k + 1 < stop && !(t[k].low == "end" && t[k + 1].low == what)) ++k;
        }
        ++k;
    }
    int depth = 1;
    for (++k; k < stop; ++k) {
        const std::string& w = t[k].low;
        if (w == "end") {
            if (--depth == 0) return to_semi(t, k, stop);
            if (k + 1 < stop && (t[k + 1].low == "if" || t[k + 1].low == "case" || t[k + 1].low == "loop")) ++k;
        } else if (w == "if" || w == "case" || w == "loop") {
            ++depth;
        }
    }
    return stop;
}

// A subtype's range as written (`(7 downto 0)`), and its bounds where they are numbers.
void port_range(std::string_view src, const std::vector<VTok>& t, size_t from, size_t to, HdlPort* p) {
    for (size_t k = from; k <= to && k < t.size(); ++k) {
        if (t[k].text != "(") continue;
        const size_t close = skip_group(t, k);
        p->range = text_of(src, t, k, close);
        if (close == k + 4 && (t[k + 2].low == "downto" || t[k + 2].low == "to") && std::isdigit(static_cast<unsigned char>(t[k + 1].text[0])) &&
            std::isdigit(static_cast<unsigned char>(t[k + 3].text[0]))) {
            p->ranged = true;
            p->msb = std::atoi(t[k + 1].text.c_str()), p->lsb = std::atoi(t[k + 3].text.c_str());
        }
        return;
    }
}

// An entity's generic or port list, its ( at t[open].
void interface_list(std::string_view src, const std::vector<VTok>& t, size_t open, const std::string& file, bool ports, HdlModule* m) {
    for (const auto& [a, b] : items_of(t, open, ";")) {
        size_t k = a;
        if (t[k].low == "signal" || t[k].low == "constant" || t[k].low == "variable") ++k;
        if (t[k].low == "type" || t[k].low == "function" || t[k].low == "procedure" || t[k].low == "package" || t[k].low == "pure" || t[k].low == "impure") continue;
        std::vector<size_t> names;
        for (; k <= b && t[k].text != ":"; ++k)
            if (t[k].ident) names.push_back(k);
        if (k > b || names.empty()) continue;
        ++k;  // (past the :)
        std::string dir = "input";
        if (k <= b && (t[k].low == "in" || t[k].low == "out" || t[k].low == "inout" || t[k].low == "buffer" || t[k].low == "linkage")) {
            dir = t[k].low == "in" ? "input" : t[k].low == "inout" || t[k].low == "linkage" ? "inout" : "output";
            ++k;
        }
        size_t type_end = k;  // (the subtype: to := or the item's end)
        while (type_end <= b && t[type_end].text != ":=") {
            if (t[type_end].text == "(") type_end = skip_group(t, type_end);
            ++type_end;
        }
        const std::string type = k < type_end ? text_of(src, t, k, type_end - 1) : std::string();
        const std::string value = type_end < b ? text_of(src, t, type_end + 1, b) : std::string();
        for (size_t n : names) {
            const std::string name = t[n].low;
            m->signals.try_emplace(name, HdlPlace{file, t[n].line, t[n].col});
            if (k < type_end && t[k].ident) m->signal_types.try_emplace(name, t[k].low);
            if (ports) {
                HdlPort p;
                p.name = name, p.dir = dir, p.type = type;
                port_range(src, t, k, type_end - 1, &p);
                m->ports.push_back(std::move(p));
            } else {  // (the generics before the architectures' constants, wherever those were read first)
                const auto first_local = std::ranges::find_if(m->params, [](const HdlParam& x) { return x.local; });
                m->params.insert(first_local, {name, value, false, {file, t[n].line, t[n].col}});
            }
        }
    }
}

struct Scan {
    std::string_view src;
    const std::vector<VTok>& t;
    std::string file;
    HdlIndex* ix;
    std::set<std::string>* instantiated;
};

// Declarations from t[k] to a `begin` or an `end` at this level (where it
// stops): signals, constants, variables, enumeration types and their
// values; subprograms, records and components gone past.
size_t declarations(const Scan& s, size_t k, size_t stop, HdlModule* m, std::map<std::string, HdlEnum>* enums) {
    const std::vector<VTok>& t = s.t;
    while (k < stop) {
        const std::string& w = t[k].low;
        if (w == "begin" || w == "end") return k;
        // (a statement: a generate's body with no declarations before it)
        static const std::set<std::string_view> kDecl = {"signal", "constant", "variable", "shared", "type", "subtype", "component", "function", "procedure", "pure",
                                                         "impure", "attribute", "alias", "file", "use", "group", "disconnect", "package", "for", "library", "context"};
        if (!kDecl.contains(w)) return k;
        if (w == "function" || w == "procedure" || w == "pure" || w == "impure") {
            k = skip_subprogram(t, k, stop) + 1;
            continue;
        }
        if (w == "component") {  // (to its end component;)
            while (k + 1 < stop && !(t[k].low == "end" && t[k + 1].low == "component")) ++k;
            k = to_semi(t, k, stop) + 1;
            continue;
        }
        if (w == "type" && k + 3 < stop && t[k + 1].ident && t[k + 2].low == "is") {
            const std::string name = t[k + 1].low;
            if (m) m->types.try_emplace(name, HdlPlace{s.file, t[k + 1].line, t[k + 1].col});
            if (t[k + 3].text == "(") {  // (an enumeration: its values numbered from 0, as GHDL and nvc write them)
                HdlEnum e;
                for (const auto& [a, b] : items_of(t, k + 3, ","))
                    if (a == b) {
                        e.emplace_back(e.size(), t[a].text);
                        if (m) m->values.try_emplace(t[a].low, name);
                    }
                if (m) m->enums.try_emplace(name, e);
                if (enums) enums->try_emplace(name, std::move(e));
                k = to_semi(t, k, stop) + 1;
                continue;
            }
            if (t[k + 3].low == "record" || t[k + 3].low == "protected") {
                const std::string what = t[k + 3].low;
                while (k + 1 < stop && !(t[k].low == "end" && t[k + 1].low == what)) ++k;
            }
            k = to_semi(t, k, stop) + 1;
            continue;
        }
        if (w == "signal" || w == "constant" || w == "variable" || w == "shared") {
            size_t q = k + 1;
            if (w == "shared" && q < stop && t[q].low == "variable") ++q;
            std::vector<size_t> names;
            for (; q < stop && t[q].text != ":" && t[q].text != ";"; ++q)
                if (t[q].ident) names.push_back(q);
            const size_t semi = to_semi(t, q, stop);
            if (m && q < stop && t[q].text == ":") {
                size_t assign = q + 1;
                while (assign < semi && t[assign].text != ":=") {
                    if (t[assign].text == "(") assign = skip_group(t, assign);
                    ++assign;
                }
                for (size_t n : names) {
                    m->signals.try_emplace(t[n].low, HdlPlace{s.file, t[n].line, t[n].col});
                    if (q + 1 < semi && t[q + 1].ident) m->signal_types.try_emplace(t[n].low, t[q + 1].low);
                    if (w == "constant") m->params.push_back({t[n].low, assign < semi ? text_of(s.src, t, assign + 1, semi - 1) : std::string(), true, {s.file, t[n].line, t[n].col}});
                }
            }
            k = semi + 1;
            continue;
        }
        k = to_semi(t, k, stop) + 1;
    }
    return stop;
}

// An instance from its label (t[k], the : after it): `u : entity work.e(rtl)
// generic map (...) port map (...);`, `u : component c ...`, `u : c ...`.
// Where it ends, or 0 if it is no instance.
size_t instance(const Scan& s, size_t k, size_t stop, const std::string& scope, HdlModule* m) {
    const std::vector<VTok>& t = s.t;
    size_t q = k + 2;
    if (q < stop && (t[q].low == "entity" || t[q].low == "component" || t[q].low == "configuration")) ++q;
    if (q >= stop || !t[q].ident || reserved(t[q].low)) return 0;
    std::string module = t[q].low;
    const size_t name_at = q;
    while (q + 2 < stop && t[q + 1].text == "." && t[q + 2].ident) module = t[q + 2].low, q += 2;  // (work.uart_rx: uart_rx)
    ++q;
    if (q < stop && t[q].text == "(") q = skip_group(t, q) + 1;  // (its architecture)
    if (q >= stop || !(t[q].low == "generic" || t[q].low == "port" || t[q].text == ";")) return 0;
    HdlInstance in;
    in.name = t[k].low, in.module = module, in.scope = scope;
    in.at = {s.file, t[k].line, t[k].col};
    in.start = {s.file, t[name_at].line, t[name_at].col};
    auto assoc = [&](size_t open, bool params) {
        for (const auto& [a, b] : items_of(t, open, ",")) {
            size_t arrow = a;
            while (arrow <= b && t[arrow].text != "=>") {
                if (t[arrow].text == "(") arrow = skip_group(t, arrow);
                ++arrow;
            }
            const bool named = arrow <= b;
            std::string formal = named ? lower(text_of(s.src, t, a, arrow - 1)) : std::string();
            const std::string actual = named ? (arrow < b ? text_of(s.src, t, arrow + 1, b) : std::string()) : text_of(s.src, t, a, b);
            if (params) {
                in.params.emplace_back(std::move(formal), actual);
            } else {
                // (a part of a port, d(3) => x: the port is d)
                if (const size_t paren = formal.find('('); paren != std::string::npos) formal.resize(paren);
                while (!formal.empty() && formal.back() == ' ') formal.pop_back();
                in.conns.push_back({std::move(formal), lower(actual) == "open" ? std::string() : actual, {s.file, t[a].line, t[a].col},
                                    {s.file, t[b].line, t[b].col + (t[b].end - t[b].off)}});
            }
        }
    };
    bool ports = false;
    while (q < stop && t[q].text != ";") {
        if ((t[q].low == "generic" || t[q].low == "port") && q + 2 < stop && t[q + 1].low == "map" && t[q + 2].text == "(") {
            const bool params = t[q].low == "generic";
            const size_t close = skip_group(t, q + 2);
            assoc(q + 2, params);
            if (!params) {
                in.close = {s.file, t[close].line, t[close].col};
                ports = true;
            }
            q = close + 1;
            continue;
        }
        ++q;
    }
    if (!ports) in.close = in.at;
    m->instances.push_back(std::move(in));
    return q;
}

// An architecture's (or a block's, or a generate's) statements from t[k]
// to the end that closes them: its instances, its blocks' and generates'
// labels, the signals declared in them.
size_t statements(const Scan& s, size_t k, size_t stop, std::vector<std::string>& scopes, HdlModule* m) {
    const std::vector<VTok>& t = s.t;
    auto scope = [&] {
        std::string out;
        for (size_t i = 0; i < scopes.size(); ++i) out += (i ? "." : "") + scopes[i];
        return out;
    };
    while (k < stop) {
        const std::string& w = t[k].low;
        if (w == "end") return k;
        if (w == "begin") {  // (a generate's own declarations ended)
            ++k;
            continue;
        }
        if (w == "process" || (w == "postponed" && k + 1 < stop && t[k + 1].low == "process")) {
            while (k + 1 < stop && !(t[k].low == "end" && t[k + 1].low == "process")) ++k;
            k = to_semi(t, k, stop) + 1;
            continue;
        }
        if ((w == "elsif" || w == "else" || w == "when") && m) {  // (an if or case generate's other branches: to their generate)
            size_t g = k;
            while (g < stop && t[g].low != "generate" && t[g].low != "=>" && t[g].text != ";") ++g;
            if (g < stop && t[g].low != ";") {
                k = g + 1;
                k = declarations(s, k, stop, m, nullptr);
                continue;
            }
        }
        if (t[k].ident && !reserved(w) && k + 1 < stop && t[k + 1].text == ":") {
            const std::string label = t[k].low;
            const size_t what = k + 2;
            if (what >= stop) return stop;
            const std::string& x = t[what].low;
            if (x == "process" || x == "postponed") {
                m->labels.push_back(label);
                k = what;
                continue;
            }
            if (x == "block" || x == "for" || x == "if" || x == "case") {
                size_t g = what;
                if (x == "block") {
                    if (g + 1 < stop && t[g + 1].text == "(") g = skip_group(t, g + 1);
                    ++g;
                } else {
                    while (g < stop && t[g].low != "generate" && t[g].text != ";") ++g;
                    if (g >= stop || t[g].low != "generate") {
                        k = to_semi(t, k, stop) + 1;
                        continue;
                    }
                    ++g;
                    if (x == "case") {  // (case x generate when a => ...)
                        while (g < stop && t[g].low != "=>") ++g;
                        ++g;
                    }
                }
                m->labels.push_back(label);
                scopes.push_back(label);
                g = declarations(s, g, stop, m, nullptr);
                g = statements(s, g, stop, scopes, m);
                scopes.pop_back();
                k = to_semi(t, g, stop) + 1;  // (end generate label;)
                continue;
            }
            if (const size_t e = instance(s, k, stop, scope(), m)) {
                k = e + 1;
                continue;
            }
            k = to_semi(t, k, stop) + 1;
            continue;
        }
        k = to_semi(t, k, stop) + 1;
    }
    return stop;
}

// The module an entity's or architecture's name is: made if it is not yet there.
HdlModule& module_named(HdlIndex* ix, const std::string& name) {
    HdlModule& m = ix->modules[name];
    if (m.name.empty()) m.name = name, m.vhdl = true;
    return m;
}

}  // namespace

bool vhdl_source_name(std::string_view path) {
    const std::string p = lower(path.substr(path.size() > 6 ? path.size() - 6 : 0));
    return p.ends_with(".vhd") || p.ends_with(".vhdl");
}

void vhdl_index_into(const std::string& path, std::string_view text, HdlIndex* ix, std::set<std::string>* instantiated) {
    const std::vector<VTok> t = vtokens(text);
    const Scan s{text, t, path, ix, instantiated};
    const size_t stop = t.size();
    for (size_t i = 0; i < stop; ++i) {
        const std::string& w = t[i].low;
        if (w == "library" || w == "use" || w == "context") {
            i = to_semi(t, i, stop);
            continue;
        }
        if (w == "entity" && i + 2 < stop && t[i + 1].ident && t[i + 2].low == "is") {
            HdlModule& m = module_named(ix, t[i + 1].low);
            if (!m.vhdl) {  // (a Verilog module's name already: the first source's)
                while (i + 1 < stop && !(t[i].low == "end" && (t[i + 1].low == "entity" || t[i + 1].text == ";"))) ++i;
                continue;
            }
            // (where it is: its entity, not an architecture read before it)
            const bool first = m.ports.empty() && std::ranges::all_of(m.params, [](const HdlParam& p) { return p.local; });
            if (first) m.at = {path, t[i + 1].line, t[i + 1].col};
            size_t k = i + 3;
            while (k < stop && t[k].low != "end" && t[k].low != "begin") {
                if ((t[k].low == "generic" || t[k].low == "port") && k + 1 < stop && t[k + 1].text == "(") {
                    if (first) interface_list(text, t, k + 1, path, t[k].low == "port", &m);
                    k = to_semi(t, skip_group(t, k + 1), stop) + 1;
                    continue;
                }
                k = declarations(s, k, stop, &m, &ix->enums);
                if (k < stop && t[k].low != "end" && t[k].low != "begin") ++k;
            }
            while (k + 1 < stop && !(t[k].low == "end" && (t[k + 1].low == "entity" || t[k + 1].low == t[i + 1].low || t[k + 1].text == ";"))) ++k;
            i = to_semi(t, k, stop);
            continue;
        }
        if (w == "architecture" && i + 4 < stop && t[i + 1].ident && t[i + 2].low == "of" && t[i + 3].ident && t[i + 4].low == "is") {
            HdlModule& m = module_named(ix, t[i + 3].low);
            if (!m.vhdl) continue;
            if (m.at.file.empty()) m.at = {path, t[i + 3].line, t[i + 3].col};
            size_t k = declarations(s, i + 5, stop, &m, &ix->enums);
            std::vector<std::string> scopes;
            if (k < stop && t[k].low == "begin") k = statements(s, k + 1, stop, scopes, &m);
            i = to_semi(t, k, stop);
            continue;
        }
        if (w == "package" && i + 2 < stop && t[i + 1].low == "body") {  // (its subprograms' bodies: nothing for the index)
            size_t k = declarations(s, i + 3, stop, nullptr, nullptr);
            i = to_semi(t, k, stop);
            continue;
        }
        if (w == "package" && i + 2 < stop && t[i + 1].ident && t[i + 2].low == "is") {  // (its enumeration types, for the architectures that use it)
            size_t k = declarations(s, i + 3, stop, nullptr, &ix->enums);
            i = to_semi(t, k, stop);
            continue;
        }
        if (w == "configuration") {
            while (i + 1 < stop && !(t[i].low == "end" && (t[i + 1].low == "configuration" || t[i + 1].text == ";"))) ++i;
            i = to_semi(t, i, stop);
            continue;
        }
    }
}

void vhdl_link(HdlIndex* ix, std::set<std::string>* instantiated) {
    // (a VHDL instance of a Verilog module: the module's name as the Verilog writes it)
    std::map<std::string, std::string> by_lower;
    for (const auto& [name, m] : ix->modules)
        if (!m.vhdl) by_lower.try_emplace(lower(name), name);
    for (auto& [name, m] : ix->modules) {
        if (!m.vhdl) continue;
        for (HdlInstance& in : m.instances) {
            if (!ix->modules.contains(in.module))
                if (const auto it = by_lower.find(in.module); it != by_lower.end()) in.module = it->second;
            instantiated->insert(in.module);
        }
    }
}

std::vector<std::pair<u32, std::string>> vhdl_testbenches(const std::string& path, std::string_view text) {
    HdlIndex ix;
    std::set<std::string> used;
    vhdl_index_into(path, text, &ix, &used);
    std::vector<std::pair<u32, std::string>> out;
    for (const auto& [name, m] : ix.modules)
        if (m.ports.empty() && m.at.file == path && m.at.line > 0) out.emplace_back(m.at.line - 1, name);
    std::ranges::sort(out);
    return out;
}

std::string vhdl_instance_text(const HdlModule& m, const std::string& name, const std::string& ind) {
    const std::string in = ind + (ind.find('\t') != std::string::npos ? "\t" : "    ");
    const std::string in2 = in + (ind.find('\t') != std::string::npos ? "\t" : "    ");
    std::string s = ind + name + " : entity work." + m.name + "\n";
    std::vector<const HdlParam*> params;
    for (const HdlParam& p : m.params)
        if (!p.local) params.push_back(&p);
    if (!params.empty()) {
        size_t w = 0;
        for (const HdlParam* p : params) w = std::max(w, p->name.size());
        s += in + "generic map (\n";
        for (size_t i = 0; i < params.size(); ++i)
            s += in2 + params[i]->name + std::string(w - params[i]->name.size(), ' ') + " => " + (params[i]->value.empty() ? params[i]->name : params[i]->value) +
                 (i + 1 < params.size() ? ",\n" : "\n");
        s += in + ")\n";
    }
    if (m.ports.empty()) {
        if (!s.empty() && s.back() == '\n') s.pop_back();
        return s + ";\n";
    }
    size_t w = 0;
    for (const HdlPort& p : m.ports) w = std::max(w, p.name.size());
    s += in + "port map (\n";
    for (size_t i = 0; i < m.ports.size(); ++i) s += in2 + m.ports[i].name + std::string(w - m.ports[i].name.size(), ' ') + " => " + m.ports[i].name + (i + 1 < m.ports.size() ? ",\n" : "\n");
    s += in + ");\n";
    return s;
}

std::string vhdl_testbench_text(const HdlModule& m, const std::string& tb, const std::string& clock, const std::string& reset, bool reset_low) {
    std::string s = "-- A testbench for " + m.name + ": its clock, a reset at the start, and its inputs held at '0'.\n"
                    "library ieee;\nuse ieee.std_logic_1164.all;\nuse ieee.numeric_std.all;\n\n"
                    "entity " + tb + " is\nend entity " + tb + ";\n\narchitecture sim of " + tb + " is\n";
    std::vector<const HdlParam*> params;
    for (const HdlParam& p : m.params)
        if (!p.local) params.push_back(&p);
    size_t w = 0;
    for (const HdlParam* p : params) w = std::max(w, p->name.size());
    for (const HdlPort& p : m.ports) w = std::max(w, p.name.size());
    w = std::max<size_t>(w, 4);  // ("done")
    // (a generic with a default: a constant of its value; one with none is left for the instance to give)
    for (const HdlParam* p : params)
        if (!p->value.empty()) {
            const auto ty = m.signal_types.find(p->name);
            s += "    constant " + p->name + std::string(w - p->name.size(), ' ') + " : " + (ty != m.signal_types.end() ? ty->second : std::string("integer")) + " := " + p->value + ";\n";
        }
    s += "    constant CLK_PERIOD" + std::string(w > 10 ? w - 10 : 0, ' ') + " : time := 10 ns;\n";
    for (const HdlPort& p : m.ports) {
        const std::string type = p.type.empty() ? std::string("std_logic") : p.type;
        const std::string low = lower(type);
        std::string init;
        if (p.dir == "input") {
            if (low == "std_logic" || low == "std_ulogic" || low == "bit") init = p.name == reset ? (reset_low ? " := '0'" : " := '1'") : " := '0'";
            else if (low.starts_with("std_logic_vector") || low.starts_with("std_ulogic_vector") || low.starts_with("unsigned") || low.starts_with("signed") || low.starts_with("bit_vector"))
                init = " := (others => '0')";
            else if (low == "boolean") init = " := false";
            else if (low.starts_with("integer") || low.starts_with("natural") || low.starts_with("positive")) init = low.starts_with("positive") ? " := 1" : " := 0";
        }
        s += "    signal " + p.name + std::string(w - p.name.size(), ' ') + " : " + type + init + ";\n";
    }
    s += "    signal done" + std::string(w > 4 ? w - 4 : 0, ' ') + " : boolean := false;\nbegin\n";
    // (the instance, its generics given the constants above)
    HdlModule shown = m;
    for (HdlParam& p : shown.params) p.value = p.name;
    s += vhdl_instance_text(shown, "dut", "    ") + "\n";
    if (!clock.empty())
        s += "    " + clock + " <= not " + clock + " after CLK_PERIOD / 2 when not done else '0';\n\n";
    s += "    stimulus : process\n    begin\n";
    if (!reset.empty()) {
        s += "        " + reset + " <= " + (reset_low ? "'0'" : "'1'") + ";\n";
        s += clock.empty() ? std::string("        wait for 20 ns;\n") : "        wait for CLK_PERIOD * 4;\n";
        s += "        " + reset + " <= " + (reset_low ? "'1'" : "'0'") + ";\n";
    }
    s += clock.empty() ? std::string("        wait for 100 ns;\n") : "        wait for CLK_PERIOD * 20;\n";
    s += "        report \"" + tb + ": done\";\n        done <= true;\n        wait;\n    end process;\nend architecture sim;\n";
    return s;
}

}  // namespace blit
