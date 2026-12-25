#include "hdltokens.hpp"

#include <algorithm>
#include <cctype>
#include <set>

namespace blit {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool word_start(char c) { return std::isalpha(static_cast<unsigned char>(c)) != 0; }
bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }

}  // namespace

// The text as words and marks: comments, strings and compiler directives'
// lines (`define ... ) left out, escaped identifiers (\a.b ) as one word.
// Of an `ifdef's arms, one alone: the first, unless a `define earlier in
// the file says otherwise (an `ifndef of a name defined, an `elsif of one),
// so that a model and the real IP it stands for under `ifdef SIM are not
// both in the hierarchy.
std::vector<HdlTok> verilog_tokens(std::string_view s) {
    std::vector<HdlTok> out;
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
            if (word == "define" || word == "include" || word == "line" || word == "timescale" || word == "ifdef" || word == "ifndef" || word == "elsif" || word == "undef" ||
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
        HdlTok t;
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

bool verilog_keyword(std::string_view w) {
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

// The text as words and marks: comments (-- and /* */) left out, a string,
// a bit string (x"FF") and a character literal ('0') each one mark, an
// attribute's tick (a'range) a mark of its own.
std::vector<HdlTok> vhdl_tokens(std::string_view s) {
    std::vector<HdlTok> out;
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
        HdlTok t;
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
            // (After a name: x'length, integer'(1). After "else" or "when", a character.)
            const bool tick = !out.empty() && ((out.back().ident && (out.back().low == "all" || !vhdl_reserved(out.back().low))) || out.back().text == ")" || out.back().text == "]");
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

bool vhdl_reserved(std::string_view w) {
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

size_t hdl_skip_group(const std::vector<HdlTok>& t, size_t at) {
    if (at >= t.size()) return t.empty() ? 0 : t.size() - 1;
    const char open = t[at].text[0], close = open == '(' ? ')' : open == '[' ? ']' : '}';
    int depth = 0;
    for (size_t i = at; i < t.size(); ++i) {
        if (t[i].text.size() != 1) continue;
        if (t[i].text[0] == open) ++depth;
        else if (t[i].text[0] == close && --depth == 0) return i;
    }
    return t.size() - 1;
}

std::string hdl_text_of(std::string_view src, const std::vector<HdlTok>& t, size_t from, size_t to) {
    if (from > to || to >= t.size() || t[to].end > src.size()) return {};
    return std::string(src.substr(t[from].off, t[to].end - t[from].off));
}

size_t vhdl_to_semi(const std::vector<HdlTok>& t, size_t k, size_t stop) {
    while (k < stop && t[k].text != ";") {
        if (t[k].text == "(") k = hdl_skip_group(t, k);
        ++k;
    }
    return std::min(k, stop);
}

size_t vhdl_skip_subprogram(const std::vector<HdlTok>& t, size_t k, size_t stop) {
    while (k < stop && t[k].low != ";" && t[k].low != "is") {
        if (t[k].text == "(") k = hdl_skip_group(t, k);
        ++k;
    }
    if (k >= stop || t[k].low == ";") return k;
    if (k + 1 < stop && t[k + 1].low == "new") return vhdl_to_semi(t, k, stop);  // (an instance of a generic one)
    // Its declarations (others nested), then its statements to the end that closes it.
    ++k;
    while (k < stop && t[k].low != "begin") {
        if (t[k].low == "function" || t[k].low == "procedure" || t[k].low == "pure" || t[k].low == "impure") k = vhdl_skip_subprogram(t, k, stop);
        else if (t[k].low == "record" || t[k].low == "protected") {
            const std::string what = t[k].low;
            while (k + 1 < stop && !(t[k].low == "end" && t[k + 1].low == what)) ++k;
            k = vhdl_to_semi(t, k, stop);  // (past the word itself: it opens no other)
        }
        ++k;
    }
    int depth = 1;
    for (++k; k < stop; ++k) {
        const std::string& w = t[k].low;
        if (w == "end") {
            if (--depth == 0) return vhdl_to_semi(t, k, stop);
            if (k + 1 < stop && (t[k + 1].low == "if" || t[k + 1].low == "case" || t[k + 1].low == "loop")) ++k;
        } else if (w == "if" || w == "case" || w == "loop") {
            ++depth;
        }
    }
    return stop;
}

int verilog_operator(const std::vector<HdlTok>& t, size_t k, size_t end, size_t* len) {
    auto next = [&](size_t n, std::string_view w) { return k + n < end && t[k + n].text == w && t[k + n].off == t[k + n - 1].end; };
    *len = 1;
    const std::string& w = t[k].text;
    if (w == "inside") return 7;
    if (w.size() != 1) return 0;
    switch (w[0]) {
        case '|': return next(1, "|") ? (*len = 2, 1) : 3;
        case '&':
            if (next(1, "&")) return *len = next(2, "&") ? 3 : 2, 2;
            return 5;
        case '^': return *len = next(1, "~") ? 2 : 1, 4;
        case '~': return next(1, "^") ? (*len = 2, 4) : 0;
        case '=':
            if (!next(1, "=")) return 0;
            return *len = next(2, "=") || next(2, "?") ? 3 : 2, 6;
        case '!':
            if (!next(1, "=")) return 0;
            return *len = next(2, "=") || next(2, "?") ? 3 : 2, 6;
        case '<':
        case '>': {
            const std::string_view same = w[0] == '<' ? "<" : ">";
            if (next(1, same)) return *len = next(2, same) ? 3 : 2, 8;
            return *len = next(1, "=") ? 2 : 1, 7;
        }
        case '+':
        case '-': return 9;
        case '*': return *len = next(1, "*") ? 2 : 1, 10;
        case '/':
        case '%': return 10;
        default: return 0;
    }
}

}  // namespace blit
