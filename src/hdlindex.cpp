#include "hdlindex.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <set>

namespace blit {

namespace {

struct Tok {
    std::string text;
    bool ident = false;
    u32 line = 0, col = 0;
};

// The text as words and marks: comments, strings and compiler directives'
// lines (`define ... ) left out, escaped identifiers (\a.b ) as one word.
std::vector<Tok> tokens(std::string_view s) {
    std::vector<Tok> out;
    u32 line = 1, col = 1;
    size_t i = 0;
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
            if (word == "define" || word == "include" || word == "timescale" || word == "ifdef" || word == "ifndef" || word == "elsif" || word == "undef" ||
                word == "default_nettype" || word == "resetall" || word == "celldefine" || word == "endcelldefine")
                while (i < s.size() && s[i] != '\n') {
                    if (s[i] == '\\' && i + 1 < s.size() && s[i + 1] == '\n') step();
                    step();
                }
            continue;
        }
        Tok t;
        t.line = line, t.col = col;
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

// The declarations in [from, to): after a declaring word (and its types and
// ranges), each name, until ; or the next declaring word.
void declarations(const std::vector<Tok>& t, size_t from, size_t to, const std::string& file, HdlModule* m) {
    for (size_t i = from; i < to; ++i) {
        if (t[i].text == "typedef") {  // (a type's name and an enum's values: not signals)
            size_t k = i + 1, name = 0, values = 0;
            for (; k < to && t[k].text != ";"; ++k) {
                if (t[k].text == "{" && !values) values = k;
                if (t[k].text == "(" || t[k].text == "[" || t[k].text == "{") k = skip_group(t, k);
                else if (t[k].ident && !keyword(t[k].text)) name = k;
            }
            if (name) {
                m->types.try_emplace(t[name].text, HdlPlace{file, t[name].line, t[name].col});
                if (values) {
                    const size_t close = skip_group(t, values);
                    bool want = true;
                    for (size_t v = values + 1; v < close; ++v) {
                        if (t[v].text == "(" || t[v].text == "[" || t[v].text == "{") v = skip_group(t, v);
                        else if (t[v].text == ",") want = true;
                        else if (want && t[v].ident) m->values.try_emplace(t[v].text, t[name].text), want = false;
                    }
                }
            }
            i = k;
            continue;
        }
        if (!t[i].ident || !decl_word(t[i].text)) continue;
        bool want = true;  // (a name may come next)
        const std::string dir = t[i].text == "input" || t[i].text == "output" || t[i].text == "inout" ? t[i].text : std::string();
        bool ranged = false;  // (the packed range before the names: [msb:lsb] in numbers)
        i32 msb = 0, lsb = 0;
        for (size_t k = i + 1; k < to; ++k) {
            const std::string& w = t[k].text;
            if (w == ";" || w == ")" || (t[k].ident && decl_word(w) && w != "logic" && w != "reg" && w != "wire" && w != "bit" && w != "var")) {
                if (w != ";" && w != ")") k -= 1;
                i = k;
                break;
            }
            if (w == "[" || w == "(" || w == "{") {
                const size_t close = skip_group(t, k);
                auto number = [](const std::string& x) { return !x.empty() && std::ranges::all_of(x, [](char c) { return std::isdigit(static_cast<unsigned char>(c)); }); };
                if (w == "[" && want && !dir.empty() && close == k + 4 && number(t[k + 1].text) && t[k + 2].text == ":" && number(t[k + 3].text))
                    ranged = true, msb = std::atoi(t[k + 1].text.c_str()), lsb = std::atoi(t[k + 3].text.c_str());
                k = close;
                continue;
            }
            if (w == "=") {  // (its value, to the next comma at this depth)
                while (k + 1 < to && t[k + 1].text != "," && t[k + 1].text != ";" && t[k + 1].text != ")") {
                    ++k;
                    if (t[k].text == "(" || t[k].text == "[" || t[k].text == "{") k = skip_group(t, k);
                }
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
                    if (!dir.empty() && std::ranges::none_of(m->ports, [&](const HdlPort& p) { return p.name == w; })) m->ports.push_back({w, dir, ranged, msb, lsb});
                    want = false;
                }
            }
            i = k;
        }
    }
}

}  // namespace

HdlIndex hdl_index(const std::vector<std::pair<std::string, std::string>>& files) {
    HdlIndex ix;
    std::set<std::string> known;
    std::vector<std::pair<std::string, std::vector<Tok>>> toks;
    for (const auto& [path, text] : files) {
        toks.push_back({path, tokens(text)});
        const std::vector<Tok>& t = toks.back().second;
        for (size_t i = 0; i + 1 < t.size(); ++i)
            if ((t[i].text == "module" || t[i].text == "macromodule" || t[i].text == "interface" || t[i].text == "program") && t[i + 1].ident) {
                size_t n = i + 1;
                if (t[n].text == "automatic" || t[n].text == "static") ++n;
                if (n < t.size() && t[n].ident) known.insert(t[n].text);
            }
    }
    std::set<std::string> instantiated;
    for (const auto& [path, t] : toks) {
        for (size_t i = 0; i + 1 < t.size(); ++i) {
            const std::string& w = t[i].text;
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
            declarations(t, n + 1, stop, path, &m);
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
                // TYPE name, name; (a type of the source's own: state_t state, next;)
                if (k + 2 < stop && t[k + 1].ident && !keyword(t[k + 1].text) && (t[k + 2].text == ";" || t[k + 2].text == "," || t[k + 2].text == "=" || t[k + 2].text == "[")) {
                    size_t q2 = k + 1;
                    while (q2 < stop) {
                        if (t[q2].ident) m.signals.try_emplace(t[q2].text, HdlPlace{path, t[q2].line, t[q2].col});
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
                size_t q = k + 1;
                if (q < stop && t[q].text == "#") {
                    ++q;
                    if (q < stop && t[q].text == "(") q = skip_group(t, q) + 1;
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
                m.instances.push_back(std::move(inst));
                instantiated.insert(x);
                k = skip_group(t, r);
                // (more instances of it after a comma: TYPE a(...), b(...);)
                while (k + 2 < stop && t[k + 1].text == "," && t[k + 2].ident) {
                    size_t r2 = k + 3;
                    while (r2 < stop && t[r2].text == "[") r2 = skip_group(t, r2) + 1;
                    if (r2 >= stop || t[r2].text != "(") break;
                    HdlInstance more = m.instances.back();
                    more.name = t[k + 2].text;
                    more.at = {path, t[k + 2].line, t[k + 2].col};
                    m.instances.push_back(std::move(more));
                    k = skip_group(t, r2);
                }
            }
            ix.modules.try_emplace(m.name, std::move(m));
            i = stop;
        }
    }
    for (const auto& [name, m] : ix.modules)
        if (!instantiated.contains(name)) ix.tops.push_back(name);
    return ix;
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

}  // namespace blit
