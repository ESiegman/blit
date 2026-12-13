#include "hdlindex.hpp"

#include "hdlexpr.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <set>
#include <utility>

namespace blit {

namespace {

struct Tok {
    std::string text;
    bool ident = false;
    u32 line = 0, col = 0;
    u32 off = 0, end = 0;  // where it is in the text: [off, end)
};

// The text as words and marks: comments, strings and compiler directives'
// lines (`define ... ) left out, escaped identifiers (\a.b ) as one word.
// Of an `ifdef's arms, one alone: the first, unless a `define earlier in
// the file says otherwise (an `ifndef of a name defined, an `elsif of one),
// so that a model and the real IP it stands for under `ifdef SIM are not
// both in the hierarchy.
std::vector<Tok> tokens(std::string_view s) {
    std::vector<Tok> out;
    u32 line = 1, col = 1;
    size_t i = 0;
    std::set<std::string, std::less<>> defined;
    struct Arm {
        bool on = true;     // this arm is read
        bool taken = false; // one of its arms has been
        bool outer = true;  // the `ifdef it is in is read
    };
    std::vector<Arm> arms;
    auto reading = [&] { return arms.empty() || (arms.back().on && arms.back().outer); };
    auto step = [&] {
        if (s[i] == '\n') ++line, col = 1;
        else ++col;
        ++i;
    };
    while (i < s.size()) {
        const char c = s[i];
        if (c == '\n' || c == ' ' || c == '\t' || c == '\r') {
            step();
            continue;
        }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            while (i < s.size() && s[i] != '\n') step();
            continue;
        }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            step(), step();
            while (i < s.size() && !(s[i] == '*' && i + 1 < s.size() && s[i + 1] == '/')) step();
            if (i < s.size()) step(), step();
            continue;
        }
        if (c == '"') {
            step();
            while (i < s.size() && s[i] != '"' && s[i] != '\n') {
                if (s[i] == '\\' && i + 1 < s.size()) step();
                step();
            }
            if (i < s.size()) step();
            continue;
        }
        if (c == '`') {  // (a directive: the rest of its line; a macro's use: its name)
            const size_t start = i;
            step();
            while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) step();
            const std::string_view word = s.substr(start + 1, i - start - 1);
            // (The name after it, on its line.)
            auto name_after = [&] {
                size_t k = i;
                while (k < s.size() && (s[k] == ' ' || s[k] == '\t')) ++k;
                const size_t b = k;
                while (k < s.size() && (std::isalnum(static_cast<unsigned char>(s[k])) || s[k] == '_')) ++k;
                return s.substr(b, k - b);
            };
            if (word == "ifdef" || word == "ifndef") {
                const bool known = defined.contains(name_after());
                const bool on = word == "ifdef" || !known;
                arms.push_back({on, on, reading()});
            } else if (word == "elsif" && !arms.empty()) {
                Arm& a = arms.back();
                a.on = !a.taken && defined.contains(name_after());
                a.taken = a.taken || a.on;
            } else if (word == "else" && !arms.empty()) {
                Arm& a = arms.back();
                a.on = !a.taken;
                a.taken = true;
            } else if (word == "endif" && !arms.empty()) {
                arms.pop_back();
            } else if (word == "define" && reading()) {
                defined.insert(std::string(name_after()));
            } else if (word == "undef" && reading()) {
                const auto it = defined.find(name_after());
                if (it != defined.end()) defined.erase(it);
            }
            if (word == "define" || word == "include" || word == "timescale" || word == "ifdef" || word == "ifndef" || word == "elsif" || word == "undef" ||
                word == "default_nettype" || word == "resetall" || word == "celldefine" || word == "endcelldefine")
                while (i < s.size() && s[i] != '\n') {
                    if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == '\n') step();
                    step();
                }
            continue;
        }
        if (!reading()) {  // (an arm not read: its words passed over)
            if (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$' || c == '\\') {
                if (c == '\\')
                    while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i]))) step();
                else
                    while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_' || s[i] == '$' || s[i] == '\'')) step();
            } else {
                step();
            }
            continue;
        }
        Tok t;
        t.line = line, t.col = col;
        t.off = static_cast<u32>(i);
        if (c == '\\') {  // (an escaped identifier: to the next space)
            const size_t start = i;
            while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i]))) step();
            t.text = std::string(s.substr(start, i - start)), t.ident = true;
        } else if (std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '$') {
            const size_t start = i;
            while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_' || s[i] == '$')) step();
            t.text = std::string(s.substr(start, i - start)), t.ident = c != '$';
        } else if (std::isdigit(static_cast<unsigned char>(c)) || c == '\'') {
            const size_t start = i;
            step();
            while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_' || s[i] == '\'' || s[i] == '.')) step();
            t.text = std::string(s.substr(start, i - start));
        } else {
            t.text = std::string(1, c);
            step();
        }
        t.end = static_cast<u32>(i);
        out.push_back(std::move(t));
    }
    return out;
}

bool keyword(std::string_view w) {
    static const std::set<std::string_view> k = {
        "module", "endmodule", "macromodule", "interface", "endinterface", "program", "endprogram", "package", "endpackage", "class", "endclass", "function",
        "endfunction", "task", "endtask", "begin", "end", "if", "else", "case", "casex", "casez", "endcase", "default", "for", "foreach", "while", "do", "repeat",
        "forever", "generate", "endgenerate", "genvar", "assign", "always", "always_ff", "always_comb", "always_latch", "initial", "final", "input", "output",
        "inout", "ref", "wire", "reg", "logic", "bit", "byte", "int", "integer", "shortint", "longint", "real", "time", "var", "signed", "unsigned", "parameter",
        "localparam", "typedef", "enum", "struct", "union", "packed", "import", "export", "return", "posedge", "negedge", "or", "and", "not", "assert",
        "assume", "cover", "property", "sequence", "fork", "join", "join_any", "join_none", "modport", "clocking", "default_disable", "unique", "priority",
        "automatic", "static", "const", "virtual", "extends", "new", "this", "super", "null", "tri", "supply0", "supply1", "wand", "wor", "string", "chandle",
        "event", "void", "type", "bind", "covergroup", "endgroup", "specify", "endspecify", "defparam", "force", "release", "disable", "wait", "break", "continue"};
    return k.contains(w);
}

bool decl_word(std::string_view w) {
    return w == "input" || w == "output" || w == "inout" || w == "wire" || w == "reg" || w == "logic" || w == "bit" || w == "byte" || w == "int" ||
           w == "integer" || w == "shortint" || w == "longint" || w == "real" || w == "time" || w == "var" || w == "parameter" || w == "localparam" ||
           w == "genvar" || w == "tri" || w == "string" || w == "event";
}

// After `at` (an opening bracket), the index of its closing one.
size_t skip_group(const std::vector<Tok>& t, size_t at) {
    const char open = t[at].text[0], close = open == '(' ? ')' : open == '[' ? ']' : '}';
    int depth = 0;
    for (size_t i = at; i < t.size(); ++i) {
        if (t[i].text.size() != 1) continue;
        if (t[i].text[0] == open) ++depth;
        else if (t[i].text[0] == close && --depth == 0) return i;
    }
    return t.size() - 1;
}

// The text of tokens [from, to] as written.
std::string text_of(std::string_view src, const std::vector<Tok>& t, size_t from, size_t to) {
    if (from > to || to >= t.size() || t[to].end > src.size()) return {};
    return std::string(src.substr(t[from].off, t[to].end - t[from].off));
}

// An enum typedef's names and values (`{IDLE, RUN = 2'd2, STOP}`: each one
// more than the last, from 0), the braces at [open, close].
HdlEnum enum_values(const std::vector<Tok>& t, size_t open, size_t close) {
    HdlEnum out;
    u64 next = 0;
    bool want = true;
    for (size_t v = open + 1; v < close; ++v) {
        if (t[v].text == "(" || t[v].text == "[" || t[v].text == "{") {
            v = skip_group(t, v);
        } else if (t[v].text == ",") {
            want = true;
        } else if (t[v].text == "=" && !out.empty() && v + 1 < close) {
            u64 x = 0;
            if (HdlExpr::literal(t[v + 1].text, &x)) out.back().first = x, next = x + 1;
        } else if (want && t[v].ident) {
            out.emplace_back(next++, t[v].text);
            want = false;
        }
    }
    return out;
}

// A typedef at t[i]: its name's place, and (an enum) its names and values,
// into `types` and `enums`; the index of its ;.
size_t typedef_at(const std::vector<Tok>& t, size_t i, size_t to, const std::string& file, std::map<std::string, HdlPlace>* types, std::map<std::string, HdlEnum>* enums) {
    size_t k = i + 1, name = 0, values = 0;
    bool is_enum = false;
    for (; k < to && t[k].text != ";"; ++k) {
        if (t[k].text == "enum") is_enum = true;
        if (t[k].text == "{" && !values) values = k;
        if (t[k].text == "(" || t[k].text == "[" || t[k].text == "{") k = skip_group(t, k);
        else if (t[k].ident && !keyword(t[k].text)) name = k;
    }
    if (name) {
        if (types) types->try_emplace(t[name].text, HdlPlace{file, t[name].line, t[name].col});
        if (values && is_enum && enums) enums->try_emplace(t[name].text, enum_values(t, values, skip_group(t, values)));
    }
    return k;
}

// The declarations in [from, to): after a declaring word (and its types and
// ranges), each name, until ; or the next declaring word. A parameter's
// value, as written, with it; a name declared with a type of a name
// (state_t, pkg::state_t), that type.
void declarations(const std::vector<Tok>& t, size_t from, size_t to, const std::string& file, std::string_view src, HdlModule* m) {
    for (size_t i = from; i < to; ++i) {
        if (t[i].text == "typedef") {  // (a type's name and an enum's values: not signals)
            const size_t k = typedef_at(t, i, to, file, &m->types, &m->enums);
            for (const auto& [type, names] : m->enums)  // (each name of an enum: its type's)
                for (const auto& [v, n] : names) m->values.try_emplace(n, type);
            i = k;
            continue;
        }
        if (!t[i].ident || !decl_word(t[i].text)) continue;
        bool want = true;  // (a name may come next)
        const std::string dir = t[i].text == "input" || t[i].text == "output" || t[i].text == "inout" ? t[i].text : std::string();
        const bool param = t[i].text == "parameter" || t[i].text == "localparam";
        const bool local = t[i].text == "localparam";
        bool ranged = false;  // (the packed range before the names: [msb:lsb] in numbers)
        i32 msb = 0, lsb = 0;
        std::string range;     // (that range as written, numbers or not: [W-1:0])
        std::string type;      // (a type by name before the names)
        std::string last;      // (the name last declared: a parameter's, for its value)
        for (size_t k = i + 1; k < to; ++k) {
            const std::string& w = t[k].text;
            // (a type after a port's direction or `parameter` is its type: `parameter int W`, `input integer n`)
            const bool its_type = (param || !dir.empty()) && w != "input" && w != "output" && w != "inout" && w != "parameter" && w != "localparam" && w != "genvar";
            if (w == ";" || w == ")" || (t[k].ident && decl_word(w) && w != "logic" && w != "reg" && w != "wire" && w != "bit" && w != "var" && !its_type)) {
                if (w != ";" && w != ")") k -= 1;
                i = k;
                break;
            }
            if (w == "[" || w == "(" || w == "{") {
                const size_t close = skip_group(t, k);
                auto number = [](const std::string& x) { return !x.empty() && std::ranges::all_of(x, [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }); };
                if (w == "[" && want && !dir.empty() && close == k + 4 && number(t[k + 1].text) && t[k + 2].text == ":" && number(t[k + 3].text))
                    ranged = true, msb = std::atoi(t[k + 1].text.c_str()), lsb = std::atoi(t[k + 3].text.c_str());
                if (w == "[" && want && !dir.empty() && range.empty()) range = text_of(src, t, k, close);
                k = close;
                continue;
            }
            if (w == "=") {  // (its value, to the next comma at this depth)
                const size_t first = k + 1;
                while (k + 1 < to && t[k + 1].text != "," && t[k + 1].text != ";" && t[k + 1].text != ")") {
                    ++k;
                    if (t[k].text == "(" || t[k].text == "[" || t[k].text == "{") k = skip_group(t, k);
                }
                if (param && !last.empty() && first <= k)
                    for (HdlParam& p : m->params)
                        if (p.name == last && p.value.empty()) p.value = text_of(src, t, first, k);
                continue;
            }
            if (w == ",") {
                want = true;
                continue;
            }
            // (the last word before , ; = [ or ) is the name: types come first)
            if (t[k].ident && !keyword(w) && want) {
                const std::string& next = k + 1 < to ? t[k + 1].text : std::string();
                if (next == "," || next == ";" || next == "=" || next == "[" || next == ")") {
                    m->signals.try_emplace(w, HdlPlace{file, t[k].line, t[k].col});
                    if (!dir.empty() && std::ranges::none_of(m->ports, [&](const HdlPort& p) { return p.name == w; })) m->ports.push_back({w, dir, ranged, msb, lsb, range, type});
                    if (!type.empty()) m->signal_types.try_emplace(w, type);
                    if (param && std::ranges::none_of(m->params, [&](const HdlParam& p) { return p.name == w; }))
                        m->params.push_back({w, {}, local, HdlPlace{file, t[k].line, t[k].col}});
                    last = w;
                    want = false;
                } else if (next != ":") {
                    type = w;  // (state_t in `input state_t s`; pkg::state_t's last part)
                }
            }
            i = k;
        }
    }
}

// The items of a group of tokens (t[open] a bracket): each item's first and
// last token, split at the commas outside any brackets inside.
std::vector<std::pair<size_t, size_t>> items_of(const std::vector<Tok>& t, size_t open) {
    std::vector<std::pair<size_t, size_t>> out;
    const size_t close = skip_group(t, open);
    size_t first = open + 1;
    for (size_t k = open + 1; k <= close; ++k) {
        if (k == close || t[k].text == ",") {
            if (k > first) out.emplace_back(first, k - 1);
            first = k + 1;
            continue;
        }
        if (t[k].text == "(" || t[k].text == "[" || t[k].text == "{") k = skip_group(t, k);
    }
    return out;
}


// An instance's port list, its ( at t[open]: each connection (.a(x), .a,
// .*, or by position) and where the list ends.
void connections(std::string_view src, const std::vector<Tok>& t, size_t open, HdlInstance* in) {
    const size_t close = skip_group(t, open);
    in->close = {in->at.file, t[close].line, t[close].col};
    for (const auto& [a, b] : items_of(t, open)) {
        const HdlPlace end{in->at.file, t[b].line, t[b].col + (t[b].end - t[b].off)};
        if (t[a].text == "." && a + 1 <= b && t[a + 1].text == "*") {
            in->wildcard = true;
        } else if (t[a].text == "." && a + 1 <= b && t[a + 1].ident) {
            std::string e = t[a + 1].text;  // (.a alone: a)
            if (a + 2 <= b && t[a + 2].text == "(") {
                const size_t c = skip_group(t, a + 2);
                e = c > a + 3 ? text_of(src, t, a + 3, c - 1) : std::string();
            }
            in->conns.push_back({t[a + 1].text, std::move(e), {in->at.file, t[a].line, t[a].col}, end});
        } else {
            in->conns.push_back({std::string(), text_of(src, t, a, b), {in->at.file, t[a].line, t[a].col}, end});
        }
    }
}

// A module's parameters' values as their defaults make them, by name.
std::map<std::string, u64> param_numbers(const HdlModule& m) {
    std::map<std::string, u64> out;
    for (const HdlParam& p : m.params) {
        HdlExpr e;
        u64 v = 0;
        if (!p.value.empty() && e.parse(p.value, nullptr) && e.eval([&](const std::string& n, u64* x) {
                const auto it = out.find(n);
                return it != out.end() && (*x = it->second, true);
            }, &v))
            out[p.name] = v;
    }
    return out;
}

// A state machine's states as localparams: in each `case (sig)`, the items
// named by one of the module's parameters (with a number for a value),
// each the parameter's name for its value; a signal given another's value
// whole (`state <= next;`) shares its names.
void case_names(const std::vector<Tok>& t, size_t from, size_t to, HdlModule* m) {
    if (m->params.empty()) return;
    const std::map<std::string, u64> numbers = param_numbers(*m);
    if (numbers.empty()) return;
    for (size_t i = from; i + 4 < to; ++i) {
        if (!(t[i].text == "case" || t[i].text == "casez" || t[i].text == "casex") || t[i + 1].text != "(" || !t[i + 2].ident || t[i + 3].text != ")") continue;
        const std::string sig = t[i + 2].text;
        HdlEnum names;
        int depth = 0;
        for (size_t k = i + 4; k + 1 < to; ++k) {
            const std::string& x = t[k].text;
            if (x == "case" || x == "casez" || x == "casex") ++depth;
            if (x == "endcase" && depth-- == 0) break;
            if (depth || !t[k].ident || (t[k + 1].text != ":" && t[k + 1].text != ",") || (k + 2 < to && t[k + 2].text == ":")) continue;
            const std::string& before = t[k - 1].text;
            if (before != ";" && before != "end" && before != ")" && before != ",") continue;
            if (const auto n = numbers.find(x); n != numbers.end() && std::ranges::none_of(names, [&](const auto& p) { return p.first == n->second; }))
                names.emplace_back(n->second, x);
        }
        if (names.size() < 2) continue;
        std::ranges::sort(names);
        m->case_names.try_emplace(sig, std::move(names));
    }
    if (m->case_names.empty()) return;
    for (size_t i = from; i + 3 < to; ++i)  // (state <= next; next = state;)
        if (t[i].ident && (t[i + 1].text == "<=" || t[i + 1].text == "=") && t[i + 2].ident && t[i + 3].text == ";") {
            const auto a = m->case_names.find(t[i].text), b = m->case_names.find(t[i + 2].text);
            if (a == m->case_names.end() && b != m->case_names.end()) m->case_names.emplace(t[i].text, b->second);
            else if (b == m->case_names.end() && a != m->case_names.end()) m->case_names.emplace(t[i + 2].text, a->second);
        }
}

}  // namespace

HdlFileIndex hdl_index_file(const std::string& path, std::string_view src) {
    HdlFileIndex ix;
    if (vhdl_source_name(path)) {  // (VHDL's: read with the others, hdl_index_merge)
        ix.vhdl_path = path;
        ix.vhdl = std::string(src);
        return ix;
    }
    const std::vector<Tok> t = tokens(src);
    for (size_t i = 0; i + 1 < t.size(); ++i) {
        const std::string& w = t[i].text;
        if (w == "package" && t[i + 1].ident) {  // (a package's enum typedefs, for the modules that import them)
            size_t stop = i + 2;
            std::map<std::string, HdlEnum> enums;
            while (stop < t.size() && t[stop].text != "endpackage") {
                if (t[stop].text == "typedef") {
                    enums.clear();
                    stop = typedef_at(t, stop, t.size(), path, nullptr, &enums);
                    for (auto& e : enums) ix.enums.emplace_back(e.first, std::move(e.second));
                }
                ++stop;
            }
            i = stop;
            continue;
        }
        if (!(w == "module" || w == "macromodule" || w == "interface" || w == "program")) continue;
        size_t n = i + 1;
        if (t[n].text == "automatic" || t[n].text == "static") ++n;
        if (n >= t.size() || !t[n].ident) continue;
        HdlModule m;
        m.name = t[n].text;
        m.at = {path, t[n].line, t[n].col};
        const std::string end = w == "interface" ? "endinterface" : w == "program" ? "endprogram" : "endmodule";
        size_t stop = n + 1;
        while (stop < t.size() && t[stop].text != end) ++stop;
        declarations(t, n + 1, stop, path, src, &m);
        // Its instances: at a statement's start, a module's name (one of
        // the sources', or any word not a keyword followed by #( or a
        // name and a parenthesis), then the instance's name.
        std::vector<std::string> scopes;  // (generate blocks' labels as they open)
        std::vector<bool> labelled;
        bool start = true;
        for (size_t k = n + 1; k < stop; ++k) {
            const std::string& x = t[k].text;
            if (x == "begin") {
                const bool lab = k + 2 < stop && t[k + 1].text == ":" && t[k + 2].ident;
                if (lab) {
                    scopes.push_back(t[k + 2].text);
                    m.labels.push_back(t[k + 2].text);
                    k += 2;
                }
                labelled.push_back(lab);
                start = true;
                continue;
            }
            if (x == "end") {
                if (!labelled.empty()) {
                    if (labelled.back() && !scopes.empty()) scopes.pop_back();
                    labelled.pop_back();
                }
                if (k + 2 < stop && t[k + 1].text == ":") k += 2;
                start = true;
                continue;
            }
            if (x == ";" || x == "generate" || x == "endgenerate" || x == "else" || x == ")") {
                start = x != ")";
                continue;
            }
            if (!start) continue;
            start = false;
            if (x == "typedef") {  // (a type's name, not a signal)
                while (k < stop && t[k].text != ";") ++k;
                start = true;
                continue;
            }
            if (!t[k].ident || keyword(x)) continue;
            // TYPE name, name; (a type of the source's own: state_t state, next;
            // or a package's, pkg::state_t)
            std::string type = x;
            if (k + 3 < stop && t[k + 1].text == ":" && t[k + 2].text == ":" && t[k + 3].ident) {
                k += 3;
                type = t[k].text;
            }
            if (k + 2 < stop && t[k + 1].ident && !keyword(t[k + 1].text) && (t[k + 2].text == ";" || t[k + 2].text == "," || t[k + 2].text == "=" || t[k + 2].text == "[")) {
                size_t q2 = k + 1;
                while (q2 < stop) {
                    if (t[q2].ident) {
                        m.signals.try_emplace(t[q2].text, HdlPlace{path, t[q2].line, t[q2].col});
                        m.signal_types.try_emplace(t[q2].text, type);
                    }
                    size_t r2 = q2 + 1;
                    while (r2 < stop && t[r2].text != "," && t[r2].text != ";") {
                        if (t[r2].text == "(" || t[r2].text == "[" || t[r2].text == "{") r2 = skip_group(t, r2);
                        ++r2;
                    }
                    if (r2 >= stop || t[r2].text == ";") {
                        k = r2;
                        break;
                    }
                    q2 = r2 + 1;
                }
                start = true;
                continue;
            }
            // TYPE [#(...)] NAME [ranges] (
            size_t q = k + 1, params = 0;
            if (q < stop && t[q].text == "#") {
                ++q;
                if (q < stop && t[q].text == "(") params = q, q = skip_group(t, q) + 1;
                else if (q < stop) ++q;  // (#8)
            }
            if (q >= stop || !t[q].ident || keyword(t[q].text)) continue;
            size_t r = q + 1;
            while (r < stop && t[r].text == "[") r = skip_group(t, r) + 1;
            if (r >= stop || t[r].text != "(") continue;
            HdlInstance inst;
            inst.name = t[q].text, inst.module = x;
            for (size_t s = 0; s < scopes.size(); ++s) inst.scope += (s ? "." : "") + scopes[s];
            inst.at = {path, t[q].line, t[q].col};
            inst.start = {path, t[k].line, t[k].col};
            // (its parameters given: .W(16), or by position; its ports' connections)
            if (params)
                for (const auto& [a, b] : items_of(t, params)) {
                    if (t[a].text == "." && a + 2 <= b && t[a + 1].ident && t[a + 2].text == "(")
                        inst.params.emplace_back(t[a + 1].text, text_of(src, t, a + 3, skip_group(t, a + 2) - 1));
                    else
                        inst.params.emplace_back(std::string(), text_of(src, t, a, b));
                }
            connections(src, t, r, &inst);
            m.instances.push_back(std::move(inst));
            ix.instantiated.insert(x);
            k = skip_group(t, r);
            // (more instances of it after a comma: TYPE a(...), b(...);)
            while (k + 2 < stop && t[k + 1].text == "," && t[k + 2].ident) {
                size_t r2 = k + 3;
                while (r2 < stop && t[r2].text == "[") r2 = skip_group(t, r2) + 1;
                if (r2 >= stop || t[r2].text != "(") break;
                HdlInstance more = m.instances.back();
                more.name = t[k + 2].text;
                more.at = {path, t[k + 2].line, t[k + 2].col};
                more.conns.clear(), more.wildcard = false;
                connections(src, t, r2, &more);
                m.instances.push_back(std::move(more));
                k = skip_group(t, r2);
            }
        }
        case_names(t, n + 1, stop, &m);
        for (const auto& [type, names] : m.enums) ix.enums.emplace_back(type, names);
        ix.modules.push_back(std::move(m));
        i = stop;
    }
    return ix;
}

HdlIndex hdl_index_merge(const std::vector<const HdlFileIndex*>& files) {
    HdlIndex ix;
    std::set<std::string> instantiated;
    for (const HdlFileIndex* f : files) {
        for (const auto& [type, names] : f->enums) ix.enums.try_emplace(type, names);
        for (const HdlModule& m : f->modules) ix.modules.try_emplace(m.name, m);
        for (const std::string& x : f->instantiated) instantiated.insert(x);
    }
    // (VHDL's after every Verilog source, as one: an entity and its
    // architectures may be in different files.)
    for (const HdlFileIndex* f : files)
        if (!f->vhdl_path.empty()) vhdl_index_into(f->vhdl_path, f->vhdl, &ix, &instantiated);
    vhdl_link(&ix, &instantiated);
    for (const auto& [name, m] : ix.modules)
        if (!instantiated.contains(name)) ix.tops.push_back(name);
    return ix;
}

HdlIndex hdl_index(const std::vector<std::pair<std::string, std::string>>& files) {
    std::vector<HdlFileIndex> parts;
    parts.reserve(files.size());
    for (const auto& [path, text] : files) parts.push_back(hdl_index_file(path, text));
    std::vector<const HdlFileIndex*> all;
    for (const HdlFileIndex& p : parts) all.push_back(&p);
    return hdl_index_merge(all);
}

std::vector<HdlRow> hdl_tree(const HdlIndex& ix, u32 deepest) {
    std::vector<HdlRow> out;
    std::function<void(const HdlModule&, u32, std::vector<std::string>&)> down = [&](const HdlModule& m, u32 depth, std::vector<std::string>& path) {
        if (depth >= deepest || std::ranges::find(path, m.name) != path.end()) return;  // (a module inside itself: not again)
        path.push_back(m.name);
        for (const HdlInstance& in : m.instances) {
            out.push_back({depth + 1, (in.scope.empty() ? "" : in.scope + ".") + in.name, in.module, in.at});
            if (const auto it = ix.modules.find(in.module); it != ix.modules.end()) down(it->second, depth + 1, path);
        }
        path.pop_back();
    };
    for (const std::string& top : ix.tops) {
        const HdlModule& m = ix.modules.at(top);
        out.push_back({0, m.name, m.name, m.at});
        std::vector<std::string> path;
        down(m, 0, path);
    }
    return out;
}

namespace {

// A part of a path as written, as the source names it: gen[3] and gen(3)
// as gen, Vivado's state_reg[1] as state, an escaped name's backslash off.
std::string bare(std::string_view p) {
    std::string s(p);
    if (s.starts_with('\\')) s.erase(0, 1);
    while (!s.empty() && (s.back() == ']' || s.back() == ')')) {
        const size_t open = s.find_last_of(s.back() == ']' ? '[' : '(');
        if (open == std::string::npos) break;
        s.resize(open);
    }
    if (s.ends_with("_reg")) s.resize(s.size() - 4);
    return s;
}

}  // namespace

bool hdl_path_place(const HdlIndex& ix, std::string_view path, HdlPlace* at, std::string* what) {
    std::vector<std::string> parts;
    size_t from = 0;
    for (size_t i = 0; i <= path.size(); ++i)
        if (i == path.size() || path[i] == '.' || path[i] == '/' || path[i] == '|' || path[i] == ':') {
            if (i > from) parts.emplace_back(path.substr(from, i - from));
            from = i + 1;
        }
    if (parts.empty()) return false;
    // (where the design starts: a part that is a top's or any module's name; Verilator's TOP before it)
    size_t k = 0;
    const HdlModule* m = nullptr;
    for (; k < parts.size(); ++k)
        if (const auto it = ix.modules.find(bare(parts[k])); it != ix.modules.end()) {
            m = &it->second;
            break;
        }
    if (!m)  // (a path from inside a top: u_rx.state, its first part one of the top's instances)
        for (const std::string& top : ix.tops) {
            const HdlModule& tm = ix.modules.at(top);
            const std::string first = bare(parts[0]);
            if (std::ranges::any_of(tm.instances, [&](const HdlInstance& in) { return in.name == first; }) || tm.signals.contains(first)) {
                m = &tm, k = static_cast<size_t>(-1);
                break;
            }
        }
    if (!m) return false;
    for (size_t i = k + 1; i < parts.size(); ++i) {
        const std::string p = bare(parts[i]);
        const bool last = i + 1 == parts.size();
        const auto inst = std::ranges::find_if(m->instances, [&](const HdlInstance& in) { return in.name == p; });
        if (inst != m->instances.end()) {
            if (last) {
                *at = inst->at;
                if (what) *what = "instance " + inst->name + " of " + inst->module + " in " + m->name;
                return true;
            }
            const auto next = ix.modules.find(inst->module);
            if (next == ix.modules.end()) {  // (a module the sources do not have: its instance is as far as it goes)
                *at = inst->at;
                if (what) *what = "instance " + inst->name + " of " + inst->module + " (not in the sources)";
                return true;
            }
            m = &next->second;
            continue;
        }
        if (std::ranges::find(m->labels, p) != m->labels.end() && !last) continue;  // (a generate block: the same module)
        if (const auto sig = m->signals.find(p); sig != m->signals.end()) {
            *at = sig->second;
            if (what) *what = "signal " + p + " in " + m->name;
            return true;
        }
        // (A name a tool made from one in the source: Vivado's bcd1_carry__0_i_4,
        // state_reg, data_n_0 are bcd's, state's, data's. Shorter and shorter,
        // a part after an underscore off its end at a time, its digits too.)
        if (last)
            for (std::string q = p; !q.empty();) {
                const size_t cut = q.find_last_of('_');
                if (cut == std::string::npos || cut == 0) break;
                q.resize(cut);
                while (!q.empty() && q.back() == '_') q.pop_back();
                for (std::string r = q; !r.empty(); r.pop_back()) {
                    if (const auto sig = m->signals.find(r); sig != m->signals.end()) {
                        *at = sig->second;
                        if (what) *what = "signal " + r + " in " + m->name + " (" + p + " was made from it)";
                        return true;
                    }
                    if (!std::isdigit(static_cast<unsigned char>(r.back()))) break;
                }
            }
        *at = m->at;  // (not declared where it was looked for: its module)
        if (what) *what = p + " is not declared in " + m->name + " as written";
        return true;
    }
    *at = m->at;
    if (what) *what = "module " + m->name;
    return true;
}

const HdlModule* hdl_path_signal(const HdlIndex& ix, std::string_view path, std::string* signal) {
    std::vector<std::string> parts;
    size_t from = 0;
    for (size_t i = 0; i <= path.size(); ++i)
        if (i == path.size() || path[i] == '.' || path[i] == '/' || path[i] == '|' || path[i] == ':') {
            if (i > from) parts.emplace_back(path.substr(from, i - from));
            from = i + 1;
        }
    if (parts.size() < 2) return nullptr;
    // (where the design starts: a module's name, Verilator's TOP before it; else one of a top's instances or signals)
    size_t k = 0;
    const HdlModule* m = nullptr;
    for (; k + 1 < parts.size(); ++k)
        if (const auto it = ix.modules.find(bare(parts[k])); it != ix.modules.end()) {
            m = &it->second;
            break;
        }
    if (!m)
        for (const std::string& top : ix.tops) {
            const HdlModule& tm = ix.modules.at(top);
            const std::string first = bare(parts[0]);
            if (std::ranges::any_of(tm.instances, [&](const HdlInstance& in) { return in.name == first; }) || tm.signals.contains(first)) {
                m = &tm, k = static_cast<size_t>(-1);
                break;
            }
        }
    if (!m) return nullptr;
    for (size_t i = k + 1; i + 1 < parts.size(); ++i) {
        const std::string p = bare(parts[i]);
        const auto inst = std::ranges::find_if(m->instances, [&](const HdlInstance& in) { return in.name == p; });
        if (inst != m->instances.end()) {
            const auto next = ix.modules.find(inst->module);
            if (next == ix.modules.end()) return nullptr;
            m = &next->second;
        } else if (std::ranges::find(m->labels, p) == m->labels.end()) {
            return nullptr;  // (neither an instance nor a generate block of it)
        }
    }
    *signal = bare(parts.back());
    return m;
}

bool hdl_signal_names(const HdlIndex& ix, const HdlModule& m, const std::string& signal, HdlEnum* out) {
    if (const auto ty = m.signal_types.find(signal); ty != m.signal_types.end()) {
        if (const auto e = m.enums.find(ty->second); e != m.enums.end() && !e->second.empty()) return *out = e->second, true;
        if (const auto e = ix.enums.find(ty->second); e != ix.enums.end() && !e->second.empty()) return *out = e->second, true;
    }
    if (const auto c = m.case_names.find(signal); c != m.case_names.end()) return *out = c->second, true;
    return false;
}

std::vector<HdlParamValue> hdl_param_values(const HdlModule& m, const HdlInstance* in, const std::map<std::string, std::string>& outer) {
    std::vector<HdlParamValue> out;
    std::map<std::string, u64> known;  // (this instance's, as worked out so far)
    auto number = [](const std::map<std::string, std::string>& from, const std::string& n, u64* x) {
        const auto it = from.find(n);
        return it != from.end() && HdlExpr::literal(it->second, x);
    };
    size_t position = 0;
    for (const HdlParam& p : m.params) {
        if (p.local) continue;
        HdlParamValue v{p.name, p.value, false};
        if (in) {
            for (const auto& [name, value] : in->params)
                if (name == p.name) v.value = value, v.given = true;
            if (!v.given && position < in->params.size() && in->params[position].first.empty()) v.value = in->params[position].second, v.given = true;
        }
        ++position;
        // (worked out: a given value from the outer module's, a default from this one's own)
        HdlExpr e;
        u64 x = 0;
        if (!v.value.empty() && e.parse(v.value, nullptr) &&
            e.eval([&](const std::string& n, u64* y) { return v.given ? number(outer, n, y) : (known.contains(n) && (*y = known.at(n), true)); }, &x)) {
            known[p.name] = x;
            v.value = std::to_string(x);
        }
        out.push_back(std::move(v));
    }
    return out;
}

}  // namespace blit

// ---------------------------------------------------------------- checks

namespace blit {

namespace {

// What a statement assigns: on every path through it, and on any.
struct Flow {
    std::set<std::string> all, any;
};

// What the text says of the names a case may be on, for whether its items
// cover every value (a case with no default that does needs none): each
// signal's width, where its declaration gives it as numbers (none: 1 bit),
// the type a signal is declared with by name, the enum typedefs (the
// text's, and the design's packages'), and parameters' values that are
// literals.
struct CaseFacts {
    std::map<std::string, u32> widths;
    std::map<std::string, std::string> types;
    std::map<std::string, HdlEnum> enums;
    std::map<std::string, u64> consts;
    const HdlIndex* ix = nullptr;

    const HdlEnum* enum_of(const std::string& type) const {
        if (const auto e = enums.find(type); e != enums.end()) return &e->second;
        if (ix)
            if (const auto e = ix->enums.find(type); e != ix->enums.end()) return &e->second;
        return nullptr;
    }
    bool value(const Tok& k, u64* v) const {
        if (HdlExpr::literal(k.text, v)) return true;
        if (const auto c = consts.find(k.text); c != consts.end()) return *v = c->second, true;
        return false;
    }
};

CaseFacts case_facts(const std::vector<Tok>& t, const HdlIndex* ix) {
    CaseFacts f;
    f.ix = ix;
    const size_t n = t.size();
    for (size_t i = 0; i < n; ++i)
        if (t[i].text == "typedef") i = typedef_at(t, i, n, "", nullptr, &f.enums);
    auto skip = [&](size_t k) { return k < n && (t[k].text == "(" || t[k].text == "[" || t[k].text == "{") ? skip_group(t, k) + 1 : k + 1; };
    for (size_t i = 0; i < n; ++i) {
        const std::string& w = t[i].text;
        if (w == "parameter" || w == "localparam") {  // (NAME = literal, each one)
            for (size_t k = i + 1; k < n && t[k].text != ";" && t[k].text != ")"; k = skip(k))
                if (u64 v = 0; t[k].ident && !keyword(t[k].text) && k + 3 < n && t[k + 1].text == "=" && HdlExpr::literal(t[k + 2].text, &v) &&
                               (t[k + 3].text == "," || t[k + 3].text == ";" || t[k + 3].text == ")"))
                    f.consts.try_emplace(t[k].text, v);
            continue;
        }
        const bool bits = w == "input" || w == "output" || w == "inout" || w == "wire" || w == "reg" || w == "logic" || w == "bit" || w == "var";
        if (bits) {
            size_t k = i + 1;
            while (k < n && (t[k].text == "wire" || t[k].text == "reg" || t[k].text == "logic" || t[k].text == "bit" || t[k].text == "var" || t[k].text == "signed" || t[k].text == "unsigned")) ++k;
            u32 width = 1;
            bool known = true;
            if (k < n && t[k].text == "[") {
                u64 hi = 0, lo = 0;
                const size_t close = skip_group(t, k);
                known = close == k + 4 && t[k + 2].text == ":" && f.value(t[k + 1], &hi) && f.value(t[k + 3], &lo);
                if (known) width = static_cast<u32>(std::min<u64>((hi > lo ? hi - lo : lo - hi) + 1, 64));
                k = close + 1;
                if (k < n && t[k].text == "[") known = false, k = skip_group(t, k) + 1;  // (more packed dimensions)
            } else if (k < n && t[k].ident && !keyword(t[k].text) && k + 1 < n && t[k + 1].ident && !keyword(t[k + 1].text)) {
                f.types.try_emplace(t[k + 1].text, t[k].text);  // (input state_t s)
                known = false;
                ++k;
            }
            for (; k < n; k = skip(k)) {
                const std::string& x = t[k].text;
                if (x == ";" || x == ")" || (t[k].ident && decl_word(x))) break;
                if (x == "=") {  // (its value given: to the next , or ;)
                    while (k + 1 < n && t[k + 1].text != "," && t[k + 1].text != ";" && t[k + 1].text != ")") k = skip(k + 1) - 1;
                    continue;
                }
                if (t[k].ident && !keyword(x) && known) f.widths.try_emplace(x, width);
            }
            continue;
        }
        // TYPE name, name; (or pkg::TYPE): a signal of an enum's type, by name.
        size_t k = i;
        if (k + 3 < n && t[k].ident && t[k + 1].text == ":" && t[k + 2].text == ":" && t[k + 3].ident) k += 3;
        if (t[k].ident && !keyword(t[k].text) && (f.enums.contains(t[k].text) || (ix && ix->enums.contains(t[k].text))) && k + 1 < n && t[k + 1].ident &&
            !keyword(t[k + 1].text) && (i == 0 || t[i - 1].text == ";" || t[i - 1].text == "begin" || t[i - 1].text == "(" || t[i - 1].text == ",")) {
            const std::string& type = t[k].text;
            for (size_t q = k + 1; q < n && t[q].text != ";" && t[q].text != ")"; q = skip(q))
                if (t[q].ident && !keyword(t[q].text) && (t[q - 1].text == type || t[q - 1].text == ",")) f.types.try_emplace(t[q].text, type);
        }
    }
    return f;
}

struct Checker {
    explicit Checker(const std::vector<Tok>& toks) : t(toks) {}
    const std::vector<Tok>& t;
    size_t stop = 0;
    bool clocked = false, comb = false;
    std::vector<HdlCheck>* out = nullptr;
    // The ifs with no else and cases with no default met: where, which, and what they assign.
    struct Open {
        size_t at = 0;
        bool is_case = false;
        std::set<std::string> any;
    };
    std::vector<Open> open;
    std::set<std::string> locals;  // (declared in the block: a blocking one is fine there)
    const CaseFacts* facts = nullptr;
    bool full_next = false;  // (the case that comes next is unique or priority: every value is one of its items, or it is an error)

    // Whether a case with no default covers every value of what it is on:
    // its items the labels [from, to) (each list's, to its colon), on the
    // tokens of the parenthesis at sel. In doubt (a name blit cannot size,
    // a label it cannot read, casez's ?), it is taken as covered: the lint
    // says the rest.
    bool covers(size_t sel, const std::vector<std::pair<size_t, size_t>>& labels) const {
        if (!facts || !is(sel, "(")) return true;
        const size_t close = group_end(sel) - 1;
        if (close != sel + 2 || !t[sel + 1].ident) return true;
        const std::string& on = t[sel + 1].text;
        std::set<u64> values;
        std::set<std::string> names;
        for (const auto& [a, b] : labels)
            for (size_t k = a; k < b;) {
                size_t e = k;
                while (e < b && t[e].text != ",") e = group_end(e) == e ? e + 1 : group_end(e);
                if (e != k + 1) return true;  // (an expression, a range: not read)
                if (u64 v = 0; facts->value(t[k], &v)) values.insert(v);
                else if (t[k].ident) names.insert(t[k].text);
                else return true;
                k = e + 1;
            }
        if (const auto ty = facts->types.find(on); ty != facts->types.end()) {
            const HdlEnum* e = facts->enum_of(ty->second);
            if (!e) return true;
            return std::ranges::all_of(*e, [&](const std::pair<u64, std::string>& m) { return names.contains(m.second) || values.contains(m.first); });
        }
        const auto wd = facts->widths.find(on);
        if (wd == facts->widths.end() || wd->second > 16 || !names.empty()) return true;
        u64 in = 0;
        for (const u64 v : values) in += v < (u64{1} << wd->second);
        return in == (u64{1} << wd->second);
    }

    bool is(size_t i, std::string_view w) const { return i < stop && t[i].text == w; }
    size_t group_end(size_t i) const { return i < stop && (t[i].text == "(" || t[i].text == "[" || t[i].text == "{") ? std::min(skip_group(t, i), stop - 1) + 1 : i; }

    void say(size_t at, std::string m) { out->push_back({t[at].line, t[at].col, std::move(m)}); }

    // The statement at i: what it assigns; *next the token after it.
    Flow stmt(size_t i, size_t* next) {
        Flow f;
        if (i >= stop) return *next = stop, f;
        const std::string& w = t[i].text;
        if (w == ";") return *next = i + 1, f;
        if (w == "begin" || w == "fork") {
            size_t k = i + 1;
            if (is(k, ":")) k += 2;
            while (k < stop && !is(k, "end") && !is(k, "join") && !is(k, "join_any") && !is(k, "join_none")) {
                const size_t was = k;
                const Flow c = stmt(k, &k);
                f.all.insert(c.all.begin(), c.all.end());
                f.any.insert(c.any.begin(), c.any.end());
                if (k == was) ++k;
            }
            k += 1;
            if (is(k, ":")) k += 2;
            return *next = k, f;
        }
        if (w == "unique" || w == "priority") {  // (a full case: no value left out, or the simulation says so; unique0's may leave some out)
            full_next = true;
            return stmt(i + 1, next);
        }
        if (w == "unique0") return stmt(i + 1, next);
        if (w == "#") return stmt(group_end(i + 1) == i + 1 ? i + 2 : group_end(i + 1), next);
        if (w == "@") return stmt(is(i + 1, "*") ? i + 2 : group_end(i + 1), next);
        if (w == "if") {
            size_t k = group_end(i + 1);
            const Flow a = stmt(k, &k);
            if (is(k, "else")) {
                const Flow b = stmt(k + 1, &k);
                for (const std::string& v : a.all)
                    if (b.all.contains(v)) f.all.insert(v);
                f.any = a.any;
                f.any.insert(b.any.begin(), b.any.end());
            } else {
                f.any = a.any;
                if (!a.any.empty()) open.push_back({i, false, a.any});
            }
            return *next = k, f;
        }
        if (w == "case" || w == "casez" || w == "casex") {
            const bool marked_full = std::exchange(full_next, false);
            size_t k = group_end(i + 1);
            if (is(k, "inside")) ++k;
            bool deflt = false, first = true;
            std::vector<std::pair<size_t, size_t>> labels;
            while (k < stop && !is(k, "endcase")) {
                if (is(k, "default")) {
                    deflt = true;
                    ++k;
                    if (is(k, ":")) ++k;
                } else {  // (its labels, to the : that ends them)
                    const size_t from = k;
                    while (k < stop && !(is(k, ":") && !is(k + 1, ":") && !(k > 0 && t[k - 1].text == ":")) && !is(k, "endcase")) k = group_end(k) == k ? k + 1 : group_end(k);
                    labels.emplace_back(from, k);
                    ++k;
                }
                const size_t was = k;
                const Flow c = stmt(k, &k);
                if (first) f.all = c.all;
                else std::erase_if(f.all, [&](const std::string& v) { return !c.all.contains(v); });
                first = false;
                f.any.insert(c.any.begin(), c.any.end());
                if (k == was) ++k;
            }
            // (No default, and not every value one of its items: what it assigns kept where none is, a latch.)
            if (!deflt && !marked_full && !covers(i + 1, labels)) {
                f.all.clear();
                if (!f.any.empty()) open.push_back({i, true, f.any});
            }
            return *next = k + 1, f;
        }
        if (w == "for" || w == "while" || w == "repeat" || w == "foreach") return stmt(group_end(i + 1), next);
        if (w == "forever" || w == "do") return stmt(i + 1, next);
        if (t[i].ident && (decl_word(w) || w == "automatic" || w == "static")) {  // (a variable of the block's own)
            size_t k = i;
            for (; k < stop && !is(k, ";"); k = group_end(k) == k ? k + 1 : group_end(k))
                if (t[k].ident && !keyword(t[k].text) && (is(k + 1, ";") || is(k + 1, ",") || is(k + 1, "=") || is(k + 1, "["))) locals.insert(t[k].text);
            return *next = k + 1, f;
        }
        // A simple statement, to its ;: an assignment's left side, and which it is.
        size_t k = i, op = 0;
        bool nonblocking = false;
        for (; k < stop && !is(k, ";") && !is(k, "end") && !is(k, "endcase"); ) {
            if (!op && is(k, "=") && !is(k + 1, "=") && k > i) {
                const std::string& before = t[k - 1].text;
                if (before == "=" || before == "!" || before == ">") {
                } else if (before == "<") {
                    op = k - 1, nonblocking = true;
                } else {
                    op = before.size() == 1 && std::string_view("+-*/%&|^").find(before[0]) != std::string_view::npos ? k - 1 : k;
                }
            }
            k = group_end(k) == k ? k + 1 : group_end(k);
        }
        if (is(k, ";")) ++k;
        *next = k;
        if (!op) return f;
        // (its left side's names: a, a[3], a.b, {a, b})
        std::vector<size_t> names;
        if (is(i, "{")) {
            const size_t close = skip_group(t, i);
            for (size_t n = i + 1; n < close; n = group_end(n) == n ? n + 1 : group_end(n))
                if (t[n].ident && !keyword(t[n].text) && (n == i + 1 || t[n - 1].text == ",")) names.push_back(n);
        } else if (t[i].ident && !keyword(w)) {
            names.push_back(i);
        }
        for (const size_t n : names) {
            const std::string& v = t[n].text;
            f.all.insert(v), f.any.insert(v);
            if (locals.contains(v)) continue;
            if (clocked && !nonblocking) say(n, "Blocking assignment (=) to " + v + " in a clocked block: <= is meant there");
            if (comb && nonblocking) say(n, "Non-blocking assignment (<=) to " + v + " in a combinational block: = is meant there");
        }
        return f;
    }
};

}  // namespace

std::vector<HdlCheck> hdl_checks(std::string_view text, const HdlIndex* ix) {
    std::vector<HdlCheck> out;
    const std::vector<Tok> t = tokens(text);
    const CaseFacts facts = case_facts(t, ix);
    for (size_t i = 0; i < t.size(); ++i) {
        const std::string& w = t[i].text;
        if (w != "always" && w != "always_comb" && w != "always_ff") continue;
        Checker c(t);
        c.stop = t.size();
        c.out = &out;
        c.facts = &facts;
        size_t k = i + 1;
        std::string kind = w;
        if (w == "always_comb") {
            c.comb = true;
        } else if (w == "always_ff") {
            c.clocked = true;
        } else if (c.is(k, "@")) {
            if (c.is(k + 1, "*")) {
                c.comb = true, kind = "always @*";
            } else if (c.is(k + 1, "(")) {
                const size_t close = skip_group(t, k + 1);
                bool edge = false, star = false;
                for (size_t n = k + 2; n < close; ++n) edge |= t[n].text == "posedge" || t[n].text == "negedge", star |= t[n].text == "*";
                c.clocked = edge, c.comb = !edge;
                kind = edge ? "clocked always" : star ? "always @(*)" : "always @(...)";
            }
        }
        if (!c.comb && !c.clocked) continue;  // (always #5 clk = ~clk;: a testbench's)
        if (c.is(k, "@")) k = c.is(k + 1, "*") ? k + 2 : c.group_end(k + 1);
        size_t end = k;
        const Flow f = c.stmt(k, &end);
        if (c.comb) {
            // (what is assigned on some path but not all: kept from before, a latch; said at the if or case that lets it through)
            std::set<std::string> latch;
            for (const std::string& v : f.any)
                if (!f.all.contains(v) && !c.locals.contains(v)) latch.insert(v);
            for (const Checker::Open& o : c.open) {
                std::string vars;
                for (const std::string& v : o.any)
                    if (latch.erase(v)) vars += (vars.empty() ? "" : ", ") + v;
                if (!vars.empty())
                    c.say(o.at, "Latch: " + vars + (vars.find(',') == std::string::npos ? " keeps its" : " keep their") + " value where this " + (o.is_case ? "case has no default" : "if has no else") +
                                    " (" + kind + "): give " + (vars.find(',') == std::string::npos ? "it" : "them") + " a value first, or " + (o.is_case ? "add a default" : "an else"));
            }
        }
        i = end > i ? end - 1 : i;
    }
    std::ranges::sort(out, [](const HdlCheck& a, const HdlCheck& b) { return a.line != b.line ? a.line < b.line : a.col < b.col; });
    return out;
}

// An instance's text for a module: its parameters with their defaults,
// its ports each by name and lined up, `ind` before each line.
std::string hdl_instance_text(const HdlModule& m, const std::string& name, const std::string& ind) {
    const std::string in = ind + (ind.find('\t') != std::string::npos ? "\t" : "    ");
    std::string s = ind + m.name;
    std::vector<const HdlParam*> params;
    for (const HdlParam& p : m.params)
        if (!p.local) params.push_back(&p);
    if (!params.empty()) {
        size_t w = 0;
        for (const HdlParam* p : params) w = std::max(w, p->name.size());
        s += " #(\n";
        for (size_t i = 0; i < params.size(); ++i)
            s += in + "." + params[i]->name + std::string(w - params[i]->name.size(), ' ') + "(" + params[i]->value + ")" + (i + 1 < params.size() ? ",\n" : "\n");
        s += ind + ")";
    }
    s += " " + name + " (";
    size_t w = 0;
    for (const HdlPort& p : m.ports) w = std::max(w, p.name.size());
    for (size_t i = 0; i < m.ports.size(); ++i)
        s += "\n" + in + "." + m.ports[i].name + std::string(w - m.ports[i].name.size(), ' ') + "(" + m.ports[i].name + ")" + (i + 1 < m.ports.size() ? "," : "");
    s += m.ports.empty() ? ");\n" : "\n" + ind + ");\n";
    return s;
}


}  // namespace blit
