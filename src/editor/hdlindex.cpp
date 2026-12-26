#include "hdlindex.hpp"

#include "hdlexpr.hpp"
#include "hdltokens.hpp"
#include "rtlcheck.hpp"
#include "strutil.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <set>
#include <utility>

namespace blit {

namespace {

using Tok = HdlTok;

std::vector<Tok> tokens(std::string_view s) { return verilog_tokens(s); }
bool keyword(std::string_view w) { return verilog_keyword(w); }
size_t skip_group(const std::vector<Tok>& t, size_t at) { return hdl_skip_group(t, at); }
std::string text_of(std::string_view src, const std::vector<Tok>& t, size_t from, size_t to) { return hdl_text_of(src, t, from, to); }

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

bool decl_word(std::string_view w) {
    return w == "input" || w == "output" || w == "inout" || w == "wire" || w == "reg" || w == "logic" || w == "bit" || w == "byte" || w == "int" ||
           w == "integer" || w == "shortint" || w == "longint" || w == "real" || w == "time" || w == "var" || w == "parameter" || w == "localparam" ||
           w == "genvar" || w == "tri" || w == "string" || w == "event";
}

// A module, interface or program that begins at t[i], and not a class's
// `virtual interface axi_if vif`, an `interface class`, or an `extern
// module`, which has no body.
bool design_starts(const std::vector<Tok>& t, size_t i) {
    const std::string& w = t[i].text;
    if (w != "module" && w != "macromodule" && w != "interface" && w != "program") return false;
    return !(i > 0 && (t[i - 1].text == "virtual" || t[i - 1].text == "extern")) && !(i + 1 < t.size() && t[i + 1].text == "class");
}
// Its last token: the endmodule, endinterface or endprogram (or the text's end).
size_t design_ends(const std::vector<Tok>& t, size_t i) {
    const std::string_view end = t[i].text == "interface" ? "endinterface" : t[i].text == "program" ? "endprogram" : "endmodule";
    while (i < t.size() && t[i].text != end) ++i;
    return i;
}

// The declarations in [from, to): after a declaring word (and its types and
// ranges), each name, until ; or the next declaring word. A parameter's
// value, as written, with it; a name declared with a type of a name
// (state_t, pkg::state_t), that type.
void declarations(const std::vector<Tok>& t, size_t from, size_t to, const std::string& file, std::string_view src, HdlModule* m) {
    size_t routine = from;  // (a function's or a task's end: until there, inputs and outputs are its own)
    for (size_t i = from; i < to; ++i) {
        if ((t[i].text == "function" || t[i].text == "task") && i >= routine) {
            bool head = false;  // (import "DPI-C" function ...; and extern's have no body)
            for (size_t k = i; k > from && t[k - 1].text != ";" && !head; --k) head = t[k - 1].text == "import" || t[k - 1].text == "extern";
            const std::string_view end = head ? ";" : t[i].text == "task" ? "endtask" : "endfunction";
            for (routine = i; routine < to && t[routine].text != end;) ++routine;
            continue;
        }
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
        const size_t begins = i + 1;
        std::string written;   // (all that is from there to the first of the names)
        bool is_type = false;  // (parameter type)
        std::string last;      // (the name last declared: a parameter's, for its value)
        for (size_t k = i + 1; k < to; ++k) {
            const std::string& w = t[k].text;
            if (param && w == "type") is_type = true;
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
                    if (!dir.empty() && i >= routine && std::ranges::none_of(m->ports, [&](const HdlPort& p) { return p.name == w; })) {
                        if (last.empty() && k > begins) written = text_of(src, t, begins, k - 1);
                        size_t dims = k;  // (the last bracket after the name)
                        while (dims + 1 < to && t[dims + 1].text == "[") dims = skip_group(t, dims + 1);
                        m->ports.push_back({w, dir, ranged, msb, lsb, range, type, written, dims > k ? text_of(src, t, k + 1, dims) : std::string()});
                    }
                    if (!type.empty()) m->signal_types.try_emplace(w, type);
                    if (param && std::ranges::none_of(m->params, [&](const HdlParam& p) { return p.name == w; }))
                        m->params.push_back({w, {}, local, HdlPlace{file, t[k].line, t[k].col}, is_type});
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

bool hdl_source_name(std::string_view n) { return n.ends_with(".sv") || n.ends_with(".v") || n.ends_with(".svh") || n.ends_with(".vh") || vhdl_source_name(n); }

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
        if (!design_starts(t, i)) continue;
        size_t n = i + 1;
        if (t[n].text == "automatic" || t[n].text == "static") ++n;
        if (n >= t.size() || !t[n].ident) continue;
        HdlModule m;
        m.name = t[n].text;
        m.at = {path, t[n].line, t[n].col};
        m.is_interface = w == "interface";
        const size_t stop = std::max(design_ends(t, i), n + 1);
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
            if (x == ";" || x == "generate" || x == "endgenerate" || x == "endcase" || x == "endfunction" || x == "endtask" || x == "else" || x == ")") {
                start = x != ")";
                continue;
            }
            // (One instance alone after a generate's if, for or case label, with no begin.)
            if ((x == "if" || x == "for") && k + 1 < stop && t[k + 1].text == "(") {
                k = skip_group(t, k + 1);
                start = true;
                continue;
            }
            if (x == ":" && k + 1 < stop && t[k + 1].text != ":" && t[k - 1].text != ":") {
                start = true;
                continue;
            }
            if (!start) continue;
            if (x == "(" && k + 2 < stop && t[k + 1].text == "*" && t[k + 2].ident) {  // (an instance's attributes: (* keep *))
                k = skip_group(t, k);
                continue;
            }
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
            // (TYPE name [3:0] (...) is an array of instances)
            size_t past = k + 2;
            while (past < stop && t[past].text == "[") past = skip_group(t, past) + 1;
            const bool made = past < stop && t[past].text == "(";
            if (!made && k + 2 < stop && t[k + 1].ident && !keyword(t[k + 1].text) && (t[k + 2].text == ";" || t[k + 2].text == "," || t[k + 2].text == "=" || t[k + 2].text == "[")) {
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
    std::map<std::string, HdlModule*> made;
    for (HdlModule& m : ix.modules) made.try_emplace(m.name, &m);
    rtl_note_ports(rtl_read_verilog(src), made);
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
    std::map<std::string, HdlModule*> made;
    for (auto& [name, m] : ix.modules)
        if (m.vhdl) made.emplace(name, &m);
    for (const HdlFileIndex* f : files)
        if (!f->vhdl_path.empty()) rtl_note_ports(rtl_read_vhdl(f->vhdl, &ix), made);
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

const HdlModule* hdl_module_with_ports(const HdlIndex& ix, const std::set<std::string>& ports) {
    std::set<std::string> low;  // (VHDL's names have no case, and are read in lower case)
    for (const std::string& p : ports) low.insert(str_lower(p));
    const HdlModule* best = nullptr;
    std::array<i64, 3> best_fit{};
    for (const auto& [name, m] : ix.modules) {
        const std::set<std::string>& wanted = m.vhdl ? low : ports;
        const i64 has = std::ranges::count_if(m.ports, [&](const HdlPort& p) { return wanted.contains(p.name); });
        if (!has) continue;
        const std::array<i64, 3> fit{has, std::ranges::find(ix.tops, name) != ix.tops.end() ? 1 : 0, has - static_cast<i64>(m.ports.size())};
        if (!best || fit > best_fit) best = &m, best_fit = fit;
    }
    return best;
}

std::string hdl_design_top(const HdlIndex& ix, const std::string& said) {
    const std::string first = !said.empty() ? said : !ix.tops.empty() ? ix.tops.front() : !ix.modules.empty() ? ix.modules.begin()->first : std::string();
    auto it = ix.modules.find(first);
    for (u32 deep = 0; it != ix.modules.end() && it->second.ports.empty() && deep < 8; ++deep) {
        auto best = ix.modules.end();
        for (const HdlInstance& in : it->second.instances)
            if (const auto m = ix.modules.find(in.module); m != ix.modules.end() && !m->second.is_interface && (best == ix.modules.end() || m->second.ports.size() > best->second.ports.size())) best = m;
        if (best == ix.modules.end()) break;
        it = best;
    }
    return it != ix.modules.end() && !it->second.ports.empty() ? it->first : first;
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
// as gen, an escaped name's backslash off.
std::string bare(std::string_view p) {
    std::string s(p);
    if (s.starts_with('\\')) s.erase(0, 1);
    while (!s.empty() && (s.back() == ']' || s.back() == ')')) {
        const size_t open = s.find_last_of(s.back() == ']' ? '[' : '(');
        if (open == std::string::npos) break;
        s.resize(open);
    }
    return s;
}

constexpr std::string_view kVerilatorTop = "TOP";  // the scope Verilator puts around the design's top, its ports in it

// And as the source has it where `has` says what that is: the name itself
// (a signal may be called state_reg), else Vivado's state_reg as state.
template <class Has>
std::string source_name(std::string_view part, Has&& has) {
    std::string s = bare(part);
    if (s.ends_with("_reg") && !has(s)) s.resize(s.size() - 4);
    return s;
}
std::string name_in(const HdlModule& m, std::string_view part) {
    return source_name(part, [&](const std::string& s) {
        return m.signals.contains(s) || std::ranges::any_of(m.instances, [&](const HdlInstance& in) { return in.name == s; }) || std::ranges::find(m.labels, s) != m.labels.end();
    });
}
std::string module_in(const HdlIndex& ix, std::string_view part) {
    return source_name(part, [&](const std::string& s) { return ix.modules.contains(s); });
}

}  // namespace

bool hdl_path_place(const HdlIndex& ix, std::string_view path, HdlPlace* at, std::string* what, HdlPathSignal* named) {
    if (named) *named = {};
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
        if (const auto it = ix.modules.find(module_in(ix, parts[k])); it != ix.modules.end()) {
            m = &it->second;
            break;
        }
    if (!m && parts.size() > 1 && parts[0] == kVerilatorTop) parts.erase(parts.begin());  // (a port as the wrapper has it: TOP.clk)
    if (!m)  // (a path from inside a top: u_rx.state, its first part one of the top's instances)
        for (const std::string& top : ix.tops) {
            const HdlModule& tm = ix.modules.at(top);
            const std::string first = name_in(tm, parts[0]);
            if (std::ranges::any_of(tm.instances, [&](const HdlInstance& in) { return in.name == first; }) || tm.signals.contains(first)) {
                m = &tm, k = static_cast<size_t>(-1);
                break;
            }
        }
    if (!m) return false;
    for (size_t i = k + 1; i < parts.size(); ++i) {
        const std::string p = name_in(*m, parts[i]);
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
            if (named) *named = {m->name, p, false};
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
                        if (named) *named = {m->name, r, true};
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

const HdlModule* hdl_path_signal(const HdlIndex& ix, std::string_view path, std::string* signal, std::vector<std::pair<const HdlModule*, const HdlInstance*>>* down) {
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
        if (const auto it = ix.modules.find(module_in(ix, parts[k])); it != ix.modules.end()) {
            m = &it->second;
            break;
        }
    if (!m && parts[0] == kVerilatorTop) parts.erase(parts.begin());
    if (!m)
        for (const std::string& top : ix.tops) {
            const HdlModule& tm = ix.modules.at(top);
            const std::string first = name_in(tm, parts[0]);
            if (std::ranges::any_of(tm.instances, [&](const HdlInstance& in) { return in.name == first; }) || tm.signals.contains(first)) {
                m = &tm, k = static_cast<size_t>(-1);
                break;
            }
        }
    if (!m) return nullptr;
    for (size_t i = k + 1; i + 1 < parts.size(); ++i) {
        const std::string p = name_in(*m, parts[i]);
        const auto inst = std::ranges::find_if(m->instances, [&](const HdlInstance& in) { return in.name == p; });
        if (inst != m->instances.end()) {
            const auto next = ix.modules.find(inst->module);
            if (next == ix.modules.end()) return nullptr;
            if (down) down->emplace_back(m, &*inst);
            m = &next->second;
        } else if (std::ranges::find(m->labels, p) == m->labels.end()) {
            return nullptr;  // (neither an instance nor a generate block of it)
        }
    }
    *signal = name_in(*m, parts.back());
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

// Those of the tokens [from, n), added to f: what it has already stays.
void case_facts(const std::vector<Tok>& t, size_t from, size_t n, CaseFacts& f) {
    const HdlIndex* const ix = f.ix;
    for (size_t i = from; i < n; ++i)
        if (t[i].text == "typedef") i = typedef_at(t, i, n, "", nullptr, &f.enums);
    auto skip = [&](size_t k) { return k < n && (t[k].text == "(" || t[k].text == "[" || t[k].text == "{") ? skip_group(t, k) + 1 : k + 1; };
    for (size_t i = from; i < n; ++i) {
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
    // (Each module's names are its own; those outside them all, a package's or the file's, are every one's.)
    std::vector<std::pair<size_t, size_t>> outside;
    for (size_t i = 0, from = 0; i <= t.size(); ++i) {
        if (i < t.size() && !design_starts(t, i)) continue;
        if (i > from) outside.emplace_back(from, i);
        if (i < t.size()) i = design_ends(t, i);
        from = i + 1;
    }
    auto facts_of = [&](size_t from, size_t to) {
        CaseFacts f;
        f.ix = ix;
        if (to > from) case_facts(t, from, to, f);
        for (const auto& [a, b] : outside) case_facts(t, a, b, f);
        return f;
    };
    const CaseFacts outer = facts_of(0, 0);
    CaseFacts own;
    size_t within = 0;  // (the end of the module `own` is of; 0: in none)
    for (size_t i = 0; i < t.size(); ++i) {
        const std::string& w = t[i].text;
        if (i >= within) within = 0;
        if (!within && design_starts(t, i)) own = facts_of(i, within = design_ends(t, i));
        if (w != "always" && w != "always_comb" && w != "always_ff") continue;
        Checker c(t);
        c.stop = t.size();
        c.out = &out;
        c.facts = within ? &own : &outer;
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
std::vector<std::pair<std::string, HdlConn>> hdl_connections(const HdlIndex& ix, const HdlInstance& in) {
    std::vector<std::pair<std::string, HdlConn>> out;
    const auto child = ix.modules.find(in.module);
    if (child == ix.modules.end()) return out;
    const std::vector<HdlPort>& ports = child->second.ports;
    auto same = [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); };
    for (size_t i = 0; i < in.conns.size(); ++i) {
        const HdlConn& c = in.conns[i];
        if (c.expr.empty()) continue;
        if (c.port.empty()) {
            if (i < ports.size()) out.push_back({ports[i].name, c});
            continue;
        }
        auto p = std::ranges::find(ports, c.port, &HdlPort::name);
        if (p == ports.end()) p = std::ranges::find_if(ports, [&](const HdlPort& x) { return std::ranges::equal(x.name, c.port, same); });
        if (p != ports.end()) out.push_back({p->name, c});
    }
    if (in.wildcard)
        for (const HdlPort& p : ports)
            if (std::ranges::none_of(in.conns, [&](const HdlConn& c) { return c.port == p.name; })) out.push_back({p.name, HdlConn{p.name, p.name, in.at, in.at}});
    return out;
}

namespace {

// An attribute's last token, from its first ((* mark_debug = "true" *)); `at` itself where there is none there (@(*) is none).
size_t attribute_end(const std::vector<Tok>& t, size_t at) {
    if (at + 2 >= t.size() || t[at].text != "(" || t[at + 1].text != "*" || t[at + 1].off != t[at].end || t[at + 2].text == ")") return at;
    for (size_t i = at + 2; i + 1 < t.size(); ++i)
        if (t[i].text == "*" && t[i + 1].text == ")") return i + 1;
    return at;
}

// A header's port from t[at] that is its name alone (the b of `input a, b`): declared by what is before it.
bool name_alone(const std::vector<Tok>& t, size_t at) {
    if (at >= t.size() || !t[at].ident || keyword(t[at].text)) return false;
    size_t k = at + 1;
    while (k < t.size() && t[k].text == "[") k = hdl_skip_group(t, k) + 1;
    return k >= t.size() || t[k].text == "," || t[k].text == ")" || t[k].text == "=";
}

}  // namespace

HdlDeclaration hdl_declaration_at(std::string_view src, size_t name) {
    const std::vector<Tok> t = tokens(src);
    size_t to = 0;
    while (to < t.size() && t[to].end <= name) ++to;
    if (to == t.size()) return {name, false};
    size_t start = 0;            // the statement's first token
    size_t port = 0, typed = 0;  // in a header's ports: the one the name is in, and the last one with a direction or a type
    bool header = false, imports = false, ports = false;
    int depth = 0;
    for (size_t i = 0; i < to; ++i) {
        const std::string& w = t[i].text;
        if (const size_t end = attribute_end(t, i); end != i) {
            if (end >= to) break;
            i = end;
        } else if (w == "(" || w == "[" || w == "{") {
            if (w == "(" && header && depth == 0 && t[i - 1].text != "#") ports = true, port = typed = i + 1;
            ++depth;
        } else if (w == ")" || w == "]" || w == "}") {
            depth = std::max(0, depth - 1);
            if (depth == 0) ports = false;
        } else if (w == "," && ports && depth == 1) {
            port = i + 1;
            if (!name_alone(t, port)) typed = port;
        } else if (w == ";") {
            header = header && imports;  // (a header's `import p::*;`, its ports still to come)
            imports = ports = false;
            depth = 0;
            start = i + 1;
        } else if (design_starts(t, i)) {
            header = true;
        } else if (w == "import") {
            imports = header;
        } else if (w == "begin" || w == "generate" || w == "fork" || w == "join" || w == "join_any" || w == "join_none" || w == "else" || (w.starts_with("end") && keyword(w))) {
            header = ports = false;
            depth = 0;
            if (i + 2 < to && t[i + 1].text == ":") i += 2;  // (its label)
            start = i + 1;
        }
    }
    if (ports) {
        size_t next = to;
        for (int in = 0; next < t.size(); ++next) {
            const std::string& w = t[next].text;
            if (w == "(" || w == "[" || w == "{") ++in;
            else if ((w == ")" || w == "]" || w == "}") && --in < 0) break;
            else if (w == "," && in == 0) break;
        }
        const bool more = next < t.size() && t[next].text == "," && name_alone(t, next + 1);
        return {t[std::min(typed, to)].off, typed != port || more};
    }
    // (A macro's use before it, whose name is left out of the tokens and which has no ; : only its arguments are here.)
    while (start < to && t[start].text == "(" && attribute_end(t, start) == start) start = hdl_skip_group(t, start) + 1;
    start = std::min(start, to);
    bool shared = false;
    int in = 0;
    for (size_t i = start; i < t.size() && t[i].text != ";" && !shared; ++i) {
        const std::string& w = t[i].text;
        if (w == "(" || w == "[" || w == "{") ++in;
        else if (w == ")" || w == "]" || w == "}") --in;
        else shared = w == "," && in == 0;
    }
    return {t[start].off, shared};
}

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
