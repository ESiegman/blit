// GIMPLE (ir.hpp's adapter): GCC's tree dumps, as -fdump-tree-gimple and
// -fdump-tree-optimized write them. It reads as C does, and has no marks
// that say what a name is, so that is told by where each stands: a
// function's heading and its parameters, a declaration at the start of a
// block, a name with a version (_7, sum_12), which is assigned once and so
// defined there, and a block or a label in angle brackets.
#include <algorithm>
#include <charconv>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "ir.hpp"
#include "ircompilers.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }
bool alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || static_cast<u8>(c) >= 0x80; }
bool ident(char c) { return alpha(c) || digit(c) || c == '$'; }
std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

// The place a statement (or a part of one) is from, "[sum.cpp:7:5 discrim 1]":
// its length, if one starts at `at` (0: none does), and its file and line.
size_t place_length(std::string_view l, size_t at, std::string_view* file = nullptr, u32* line = nullptr) {
    if (at >= l.size() || l[at] != '[') return 0;
    const size_t end = l.find(']', at);
    if (end == std::string_view::npos) return 0;
    std::string_view in = l.substr(at + 1, end - at - 1);
    if (const size_t d = in.find(" discrim "); d != std::string_view::npos) in = in.substr(0, d);
    const size_t c2 = in.rfind(':');
    if (c2 == std::string_view::npos || c2 == 0 || c2 + 1 == in.size() || !std::ranges::all_of(in.substr(c2 + 1), digit)) return 0;
    const size_t c1 = in.rfind(':', c2 - 1);
    if (c1 == std::string_view::npos || c1 + 1 == c2 || !std::ranges::all_of(in.substr(c1 + 1, c2 - c1 - 1), digit)) return 0;
    if (file) *file = in.substr(0, c1);
    if (line) std::from_chars(in.data() + c1 + 1, in.data() + c2, *line);
    return end + 1 - at;
}

// The end of a bracket that opens at `at`, past what closes it (npos: nothing does).
size_t bracket_end(std::string_view l, size_t at) {
    const char open = l[at], shut = open == '<' ? '>' : open == '(' ? ')' : open == '[' ? ']' : '}';
    int depth = 0;
    for (size_t i = at; i < l.size(); ++i) {
        if (l[i] == open) ++depth;
        else if (l[i] == shut && !(open == '<' && i > 0 && l[i - 1] == '-') && --depth == 0) return i + 1;
    }
    return std::string_view::npos;
}

// The end of a name that starts at `at`: a variable's (n.3_5, D.3726,
// v$start), or a C++ function's as GCC writes it whole
// (std::vector<int>::push_back, run(int)::<lambda(int)>::operator()).
size_t name_end(std::string_view l, size_t at) {
    size_t i = at;
    for (;;) {
        const size_t from = i;
        if (i < l.size() && l[i] == '~') ++i;
        while (i < l.size() && (ident(l[i]) || ((l[i] == '.' || l[i] == '#') && i > from && i + 1 < l.size() && digit(l[i + 1])))) ++i;
        if (l.substr(from, i - from) == "operator") {
            const std::string_view rest = l.substr(i);
            if (rest.starts_with("()")) i += 2;
            else if (rest.starts_with("[]")) i += 2;
            else if (rest.starts_with(" new") || rest.starts_with(" delete")) i += rest.starts_with(" new") ? 4 : 7, i += l.substr(i).starts_with(" []") ? 3 : 0;
            else if (rest.starts_with(" ") && rest.find(" (") != std::string_view::npos && rest.size() > 1 && alpha(rest[1])) i += rest.find(" (", 1);  // (operator int)
            else
                while (i < l.size() && std::string_view("+-*/%^&|~!=<>,").contains(l[i])) ++i;
            return i;
        }
        // (Its template's arguments, or the parameters of the function it is in: with no space before.)
        for (;;) {
            if (i >= l.size() || i == from || (l[i] != '<' && l[i] != '(')) break;
            const size_t end = bracket_end(l, i);
            if (end == std::string_view::npos || (l[i] == '(' && !l.substr(end).starts_with("::"))) break;
            i = end;
        }
        if (!l.substr(i).starts_with("::")) return i;
        const size_t next = i + 2;
        if (next < l.size() && l[next] == '<') {  // (a lambda's, an unnamed one's)
            const size_t end = bracket_end(l, next);
            if (end == std::string_view::npos) return i;
            i = end;
            if (!l.substr(i).starts_with("::")) return i;
            i += 2;
            continue;
        }
        if (next >= l.size() || (!alpha(l[next]) && l[next] != '~')) return i;
        i = next;
    }
}

// A name with a version, assigned where it is defined: _7, sum_12, n.3_5 (its
// base's length: 0, 3, 3). npos: it has none.
size_t versioned(std::string_view name) {
    const size_t u = name.rfind('_');
    if (u == std::string_view::npos || u + 1 == name.size() || !std::ranges::all_of(name.substr(u + 1), digit)) return std::string_view::npos;
    return u;
}
// One GCC made, whose declaration (int _7;) says only its type.
bool made_by_compiler(std::string_view name) {
    const size_t u = versioned(name);
    return u != std::string_view::npos && (u == 0 || name.substr(0, u).contains('.'));
}

bool keyword(std::string_view w) {
    static const std::unordered_set<std::string_view> words{"if", "else", "goto", "return", "switch", "case", "default", "try", "catch", "finally", "typedef", "static", "extern", "const", "volatile", "restrict", "struct", "union", "enum", "register", "resx", "eh_dispatch", "operator", "new", "delete", "while", "for", "__attribute__"};
    return words.contains(w);
}
bool type_word(std::string_view w) {
    static const std::unordered_set<std::string_view> words{"void", "bool", "_Bool", "char", "short", "int", "long", "unsigned", "signed", "float", "double", "_Float16", "__int128", "size_t", "wchar_t", "char8_t", "char16_t", "char32_t", "ssizetype", "sizetype", "vector", "complex", "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t"};
    return words.contains(w);
}

// A label's length, if one starts at `at`: <bb 4>, <D.3722>, <L7>.
size_t label_length(std::string_view l, size_t at) {
    if (l[at] != '<') return 0;
    size_t i = at + 1;
    if (l.substr(i).starts_with("bb ")) i += 3;
    else if (l.substr(i).starts_with("D.")) i += 2;
    else if (l.substr(i).starts_with("L")) i += 1;
    else return 0;
    const size_t from = i;
    while (i < l.size() && digit(l[i])) ++i;
    return i > from && i < l.size() && l[i] == '>' ? i + 1 - at : 0;
}

// Whether a line at the left edge is a function's heading ("int total (const
// struct Point * p, int n)"): where its name starts and ends, and where its
// parameters open.
bool heading(std::string_view l, size_t* name, size_t* name_to, size_t* params) {
    l = str_trim_right(l, " \t\r");
    if (l.empty() || !l.ends_with(')') || !(alpha(l[0]) || l[0] == '<') || l.starts_with("__attribute__")) return false;
    // The first " (" outside a template's arguments whose bracket goes to the
    // line's end, with a name before it. (A name's own, run(int)::, have no space before.)
    size_t i = 0;
    while (i < l.size()) {
        if (l[i] == '(' && i > 0 && l[i - 1] == ' ') {
            if (bracket_end(l, i) != l.size() || *name_to + 1 != i) return false;
            *params = i;
            return true;
        }
        if (alpha(l[i]) || l[i] == '~') {
            *name = i;
            i = std::max(name_end(l, i), i + 1);
            *name_to = i;
        } else if (l[i] == '<') {
            const size_t end = bracket_end(l, i);
            if (end == std::string_view::npos) return false;
            i = end;
        } else {
            ++i;
        }
    }
    return false;
}

// What follows a label where it stands ("<L0>:", "<bb 3> [local count: 7]:", "<bb 3> :").
bool labels(std::string_view rest) { return rest.starts_with(":") || ((rest.starts_with(" [") || rest.starts_with(" :")) && trim(rest).ends_with(':')); }

// A declaration's name ("  const char * t;", "  int d[4];", "  static int n = 3;"): where it is in the line (false: it is none).
bool declared(std::string_view l, size_t* at, size_t* len) {
    size_t from = l.find_first_not_of(' ');
    if (from == std::string_view::npos || !(alpha(l[from]) || l.substr(from).starts_with("<unnamed"))) return false;
    std::string_view t = str_trim_right(l, " \t\r");
    if (!t.ends_with(';')) return false;
    t.remove_suffix(1);
    const std::string_view first = t.substr(from, t.find_first_of(" (", from) - from);
    if (first == "return" || first == "goto" || first == "resx" || first == "typedef" || first == "if" || first == "switch") return false;
    if (const size_t eq = t.find(" = "); eq != std::string_view::npos) {
        if (first != "static" && first != "const") return false;
        t = t.substr(0, eq);
    }
    if (const size_t value = t.find(" [value-expr:"); value != std::string_view::npos) t = t.substr(0, value);
    while (t.ends_with(']')) {
        const size_t open = t.rfind('[');
        if (open == std::string_view::npos) return false;
        t = t.substr(0, open);
    }
    if (t.empty() || !ident(t.back())) return false;
    size_t start = t.size();
    while (start > from && (ident(t[start - 1]) || t[start - 1] == '.')) --start;
    if (start == from || !(alpha(t[start]) || t[start] == '.')) return false;
    if (const char before = t[start - 1]; before != ' ' && before != '*' && before != '&') return false;
    // (A call's or an assignment's words are not a type's.)
    if (t.substr(from, start - from).find_first_of("={;") != std::string_view::npos) return false;
    *at = start, *len = t.size() - start;
    return true;
}

// How a function's blocks go on to each other. After its control flow is
// made they are written as such (<bb 4>), a branch's two ways on lines of
// their own; before that ("GIMPLE") a block is what is between labels and
// jumps, in try and catch blocks that nest.
class Flow {
public:
    explicit Flow(IrReader& out) : out_(out) {}

    // A statement (or a label, a brace), without the places before it, on the line that starts at `at`.
    void statement(std::string_view text, size_t at, std::string_view t) {
        if (t.empty() || t.starts_with("# ") || t.starts_with("//")) return;
        if (t == "try") return void(tries_.push_back({braces_}));
        if (t == "{") {
            if (!tries_.empty() && !tries_.back().open && tries_.back().braces == braces_) {
                Try& of = tries_.back();
                of.open = true;
                if (!of.handler && falls()) of.first = now_;
            }
            return void(++braces_);
        }
        if (t == "}") return close();
        if (t == "finally" || t.starts_with("catch") || t.starts_with("<<<eh_filter") || t.starts_with("eh_filter")) return handler(t, at);
        if (const size_t n = label_length(t, 0); n && labels(t.substr(n))) {
            const std::string_view key = t.substr(0, n);
            if (key.starts_with("<bb ")) {
                begin(key, key.substr(1, n - 2), at, falls() && comes_from(text, at, last_));
                last_ = key.substr(4, n - 5);
                laid_ = true;
            } else {
                label(key, key.substr(1, n - 2), at);
            }
            return;
        }
        if (const size_t n = name_end(t, 0); n && t.substr(n) == ":" && alpha(t[0])) return label("<" + std::string(t.substr(0, n)) + ">", t.substr(0, n), at);
        // A statement: in the block there is, or, after a jump, one no label names.
        if (!laid_ && (!some_ || ended_)) begin({}, some_ ? std::string_view("after ") : "entry", at, false);
        fresh_ = false;
        if (t == "else") {
            when_ = "false";
        } else if (t.starts_with("goto ")) {
            go(t, 0, std::exchange(when_, {}));
            ended_ = true;
        } else if (t.starts_with("if (")) {
            when_ = "true";
            const size_t yes = t.find(") goto "), no = t.rfind("; else goto ");
            if (yes == std::string_view::npos || no == std::string_view::npos || no < yes) return;
            go(t, yes + 2, "true"), go(t, no + 7, "false");
            when_ = {};
            ended_ = true;
        } else if (t.starts_with("switch (")) {
            for (size_t p = t.find(": <"); p != std::string_view::npos; p = t.find(": <", p + 1)) {
                const size_t n = label_length(t, p + 2);
                std::string_view when = t.substr(0, p);
                const size_t value = when.rfind("case ");
                when = value == std::string_view::npos ? "default" : when.substr(value + 5);
                if (n) out_.way(t.substr(p + 2, n), when);
            }
            ended_ = true;
        } else if (t.starts_with("return") || t.starts_with("resx ") || never_returns(t)) {
            ended_ = true;
            if (Try* in = inside()) (t.starts_with("return") ? in->returns : in->throws).push_back(now_);
        }
    }

private:
    static constexpr u32 none() { return ~u32{0}; }
    struct Try {
        size_t braces;      // those open around it
        u32 first = none();  // the block it starts in, once there is one
        bool open = false;
        bool handler = false, skipped = false;  // what is open is its handler; which is gone past where nothing is thrown
        bool fell = false;                      // (a finally's:) what it is tried for ends by going on into it
        std::vector<u32> past{};                // the blocks that go past it
        std::vector<u32> throws{}, returns{};   // those that throw, and return, in what is tried
    };
    // The try a statement is in the tried part of.
    Try* inside() {
        for (size_t k = tries_.size(); k-- > 0;)
            if (tries_[k].open && !tries_[k].handler) return &tries_[k];
        return nullptr;
    }

    bool falls() const { return some_ && !ended_; }
    void begin(std::string_view key, std::string_view name, size_t at, bool from_above) {
        // (A block with nothing in it yet but its name is this one too.)
        if (some_ && fresh_ && !laid_ && !key.starts_with("<bb ")) {
            if (!key.empty()) out_.also(key);
            return;
        }
        std::string called = name == "after " ? "after " + name_ : std::string(name);
        if (key.empty())
            if (const u32 times = ++named_[called]; times > 1) called += " " + std::to_string(times);
        now_ = out_.block(key, called, at, from_above);
        if (name != "after ") name_ = std::string(name);
        for (const u32 b : std::exchange(join_, {})) out_.link(b, now_);
        for (Try& t : tries_)
            if (t.open && !t.handler && t.first == none()) t.first = now_;
        some_ = fresh_ = true;
        ended_ = false;
    }
    void label(std::string_view key, std::string_view name, size_t at) {
        if (laid_) out_.also(key);
        else begin(key, name, at, falls());
    }
    void go(std::string_view t, size_t at, std::string_view when) {
        at += 5;
        const std::string_view to = t.substr(at);
        if (const size_t n = to.empty() ? 0 : label_length(to, 0)) out_.way(to.substr(0, n), when);
        else out_.way("<" + std::string(to.substr(0, to.find(';'))) + ">", when);
    }
    // The end of a try's own code, or of what handles what it throws.
    void close() {
        braces_ -= braces_ > 0;
        if (tries_.empty() || !tries_.back().open || tries_.back().braces != braces_) return;
        Try& t = tries_.back();
        if (!t.handler) return void(t.open = false);
        // (After a catch goes on what threw nothing, too.)
        if (t.skipped && some_) {
            if (falls()) t.past.push_back(now_);
            if (!t.past.empty()) join_ = std::move(t.past), ended_ = true;
        } else if (!t.skipped && !t.fell) {
            ended_ = true;  // (what is returned or thrown goes on its way)
        }
        tries_.pop_back();
        // (What follows is a block of its own.)
        fresh_ = false;
    }
    void handler(std::string_view t, size_t at) {
        if (laid_) return;
        if (tries_.empty()) return;
        Try& of = tries_.back();
        if (of.open && of.handler && of.braces + 1 == braces_ && !fresh_) {  // (another of a catch's several)
            if (falls()) of.past.push_back(now_);
            of.past.insert(of.past.end(), join_.begin(), join_.end());
            join_.clear();
            begin({}, "catch", at, false);
            for (const u32 b : of.throws) out_.link(b, now_, "throws");
            return;
        }
        if (of.open || of.braces != braces_) return;
        of.handler = true;
        const bool always = t == "finally";
        of.skipped = !always;
        if (!always && falls()) of.past.push_back(now_);
        const u32 before = now_, first = of.first;
        of.fell = always && falls();
        fresh_ = false;
        begin({}, always ? "finally" : "catch", at, of.fell);
        if (first != none() && !std::ranges::contains(of.throws, first)) of.throws.insert(of.throws.begin(), first);
        std::erase_if(of.throws, [&](u32 b) { return of.fell && b == before; });
        for (const u32 b : of.throws) out_.link(b, now_, "throws");
        // What is thrown goes on from a finally to the try around it, and what
        // is returned from a catch's try too; a block that tries both is the
        // inner one's.
        Try* around = nullptr;
        for (size_t k = tries_.size() - 1; k-- > 0 && !around;)
            if (tries_[k].open && !tries_[k].handler) around = &tries_[k];
        if (always)
            for (const u32 b : of.returns) out_.link(b, now_, "returns");
        if (!around) return;
        if (always) around->throws.push_back(now_);
        if (always && !of.returns.empty()) around->returns.push_back(now_);
        if (!always) around->returns.insert(around->returns.end(), of.returns.begin(), of.returns.end());
        for (size_t k = tries_.size() - 1; k-- > 0;)
            if (tries_[k].first == first) tries_[k].first = now_;
    }
    // GCC writes no way on for a block whose call does not come back, as for
    // one that goes on into the next. Where the next one's PHIs name the
    // blocks it is come to from, they say which.
    static bool comes_from(std::string_view text, size_t at, std::string_view block) {
        const size_t l = text.find('\n', at);
        if (l == std::string_view::npos) return true;
        const std::string_view first = trim(text.substr(l + 1, text.find('\n', l + 1) - l - 1));
        return !first.starts_with("# ") || !first.contains(" = PHI <") || first.contains("(" + std::string(block) + ")");
    }
    static bool never_returns(std::string_view t) {
        static const std::unordered_set<std::string_view> names{"__builtin_unreachable", "__builtin_trap", "__builtin_abort", "__builtin_exit", "__builtin__exit", "abort", "exit", "_exit", "std::terminate", "terminate", "__cxa_throw", "__cxa_rethrow", "__cxa_throw_bad_array_new_length", "__cxa_bad_cast", "__assert_fail", "__assert_rtn", "__stack_chk_fail"};
        const std::string_view name = t.substr(0, t.find(" ("));
        return names.contains(name) || name.starts_with("std::__throw_");
    }

    IrReader& out_;
    bool laid_ = false;   // its blocks are written as such
    bool some_ = false, ended_ = false;  // there is a block; what comes next is not gone on to
    bool fresh_ = false;  // the block has only its labels
    u32 now_ = 0;         // the block's number
    size_t braces_ = 0;
    std::string name_;    // the last label's
    std::unordered_map<std::string, u32> named_;  // how many blocks have each of the names given here
    std::string_view last_, when_;
    std::vector<Try> tries_;
    std::vector<u32> join_;  // the blocks that go on to the next one, besides the one above it
};

struct Line {
    size_t at = 0;
    std::string_view s;
    size_t declares = ~size_t{0};  // the name it declares: where, in it
};

// One line's words and names. `out_of`: how many scopes out the function's is.
void read_words(const Line& ln, IrReader& out, u32 out_of) {
    const std::string_view l = ln.s;
    size_t i = l.find_first_not_of(' ');
    if (i == std::string_view::npos) return;
    auto comment = [&](size_t from, size_t to) { out.ink(ln.at + from, ln.at + to, IrInk::kComment); };
    // The places before the statement.
    for (size_t n; (n = place_length(l, i));) {
        comment(i, i + n);
        i = std::min(l.find_first_not_of(' ', i + n), l.size());
    }
    if (i >= l.size()) return;
    const bool debug = l.substr(i).starts_with("# DEBUG ");
    const bool phi = !debug && l[i] == '#';
    if (debug) {
        const size_t to = l.find_first_of(' ', i + 8);
        const std::string_view what = l.substr(i + 8, to == std::string_view::npos ? to : to - i - 8);
        if (what == "BEGIN_STMT" || what == "INLINE_ENTRY") return comment(i, l.size());
        comment(i, i + 7);
        i += 8;
    } else if (phi) {
        i = std::min(l.find_first_not_of(' ', i + 1), l.size());
    }
    const size_t statement = i;
    bool member = false;  // (after . or ->: a field, no variable)
    while (i < l.size()) {
        const char c = l[i];
        const size_t from = i;
        if (const size_t place = c == '[' ? place_length(l, i) : 0) {
            i += place;
            comment(from, i);
        } else if (c == '[' && (l.substr(i).starts_with("[local count") || l.substr(i).starts_with("[count") || l.substr(i).starts_with("[INV]") || (i + 1 < l.size() && digit(l[i + 1]) && l.find("%]", i) != std::string_view::npos && l.find("%]", i) < l.find(']', i)))) {
            i = std::min(l.find(']', i), l.size() - 1) + 1;  // (how often it runs, by the profile or a guess)
            comment(from, i);
        } else if (l.substr(i).starts_with("//")) {
            return comment(i, l.size());
        } else if (l.substr(i).starts_with("{v}") || (c == '[' && i > 0 && l[i - 1] == '/' && l.substr(i).find(']') == 3)) {  // (= {v}: volatile; /[ex]: how it rounds)
            i += c == '[' ? 4 : 3;
            comment(from, i);
        } else if (c == '"' || c == '\'') {
            ++i;
            while (i < l.size() && l[i] != c) i += l[i] == '\\' ? 2 : 1;
            i = std::min(i + 1, l.size());
            out.ink(ln.at + from, ln.at + i, IrInk::kString);
        } else if (const size_t n = label_length(l, i)) {
            i += n;
            const std::string_view rest = l.substr(i);
            const bool def = from == statement && labels(rest);
            out.ink(ln.at + from, ln.at + i, IrInk::kLabel);
            if (def) out.define(l.substr(from, n), ln.at + from, n, out_of);
            else out.use(l.substr(from, n), ln.at + from, n, out_of);
        } else if (digit(c)) {
            while (i < l.size() && (ident(l[i]) || l[i] == '.' || ((l[i] == '+' || l[i] == '-') && l[i - 1] == 'e'))) ++i;
            out.ink(ln.at + from, ln.at + i, IrInk::kNumber);
        } else if (alpha(c)) {
            size_t end = std::max(name_end(l, i), i + 1);
            std::string_view w = l.substr(i, end - i);
            if (keyword(w) || type_word(w)) {
                out.ink(ln.at + i, ln.at + end, keyword(w) ? IrInk::kKeyword : IrInk::kType);
                i = end;
                // (struct Point, enum Kind: a type's name, no variable's.)
                if ((w == "struct" || w == "union" || w == "enum") && i + 2 < l.size() && l[i] == ' ' && (alpha(l[i + 1]) || l[i + 1] == '.')) {
                    const size_t to = std::max(name_end(l, i + (l[i + 1] == '.' ? 2 : 1)), i + 2);
                    out.ink(ln.at + i + 1, ln.at + to, IrInk::kType);
                    i = to;
                }
                member = false;
                continue;
            }
            i = end;
            const std::string_view rest = l.substr(end);
            const bool called = rest.starts_with(" (") && !member;
            if (member) {
                member = false;
                continue;
            }
            if (w == "PHI" || w == "MEM" || w == "NULL" || w == "true" || w == "false" || w == "nullptr" || w == "CLOBBER" || w.ends_with("_REF") || w.ends_with("_EXPR")) {
                out.ink(ln.at + from, ln.at + end, IrInk::kConstant);
                if (w == "CLOBBER" && rest.starts_with("(")) i = std::min(rest.find(')'), rest.size() - 1) + 1 + end;  // (CLOBBER(eob): why)
                continue;
            }
            if (from == ln.declares) {
                out.ink(ln.at + from, ln.at + end, IrInk::kValue);
                if (made_by_compiler(w)) out.use(w, ln.at + from, w.size());
                else out.define(w, ln.at + from, w.size());
                continue;
            }
            if (ln.declares != ~size_t{0} && from < ln.declares) {  // (the type of what is declared)
                out.ink(ln.at + from, ln.at + end, IrInk::kType);
                continue;
            }
            if (called && !w.contains('$')) {
                if (versioned(w) != std::string_view::npos && made_by_compiler(w)) out.call({}, ln.at + from);
                else out.call(w, ln.at + from);
                out.ink(ln.at + from, ln.at + end, IrInk::kFunction);
                out.use(w, ln.at + from, w.size());
                continue;
            }
            // A label of the source's own ("out:", "goto out;").
            const bool label = (from == statement && trim(rest) == ":") || l.substr(statement, from - statement) == "goto ";
            out.ink(ln.at + from, ln.at + end, label ? IrInk::kLabel : IrInk::kValue);
            if (label) {
                const std::string key = "<" + std::string(w) + ">";
                if (from == statement) out.define(key, ln.at + from, w.size(), out_of);
                else out.use(key, ln.at + from, w.size(), out_of);
                continue;
            }
            const size_t base = versioned(w);
            if (rest.starts_with("(D)") && base != std::string_view::npos && base) {  // (the value it had on the way in: the variable's own)
                out.use(w.substr(0, base), ln.at + from, w.size());
                i += 3;
                if (l.substr(i).starts_with(" (")) out.call({}, ln.at + from);
                continue;
            }
            const bool assigned = from == statement && !debug && rest.starts_with(" =");
            if ((assigned && base != std::string_view::npos) || (debug && from == statement && w.starts_with("D#"))) out.define(w, ln.at + from, w.size(), out_of);
            else out.use(w, ln.at + from, w.size());
            // (A PHI's argument: the value, and the block it comes from, s_5(6).)
            if (phi && rest.starts_with("(")) {
                size_t to = end + 1;
                while (to < l.size() && digit(l[to])) ++to;
                if (to > end + 1 && to < l.size() && l[to] == ')') {
                    const std::string key = "<bb " + std::string(l.substr(end + 1, to - end - 1)) + ">";
                    out.ink(ln.at + end + 1, ln.at + to, IrInk::kLabel);
                    out.use(key, ln.at + end + 1, to - end - 1, out_of);
                    i = to + 1;
                }
            }
        } else if (phi && c == '(' && i > 0 && (digit(l[i - 1]) || l[i - 1] == '"' || l[i - 1] == ')')) {  // (a constant's block, 0(3))
            size_t to = i + 1;
            while (to < l.size() && digit(l[to])) ++to;
            if (to > i + 1 && to < l.size() && l[to] == ')') {
                const std::string key = "<bb " + std::string(l.substr(i + 1, to - i - 1)) + ">";
                out.ink(ln.at + i + 1, ln.at + to, IrInk::kLabel);
                out.use(key, ln.at + i + 1, to - i - 1, out_of);
            }
            i = to;
        } else {
            // (A field is what follows a . or ->: a place between them aside.)
            member = (c == '.' && i > 0 && !digit(l[i - 1])) || (c == '.' && i + 1 < l.size() && alpha(l[i + 1])) || (c == '>' && i > 0 && l[i - 1] == '-');
            ++i;
        }
    }
}

// A heading's parameters: the last name of each ("const struct Point * p"; "int (*<T5>) (int) cb").
void read_params(size_t at, std::string_view l, size_t params, IrReader& out) {
    const size_t end = str_trim_right(l, " \t\r").size() - 1;
    size_t from = params + 1;
    int depth = 0;
    for (size_t i = from; i <= end; ++i) {
        const char c = l[i];
        if (i < end && (c == '(' || c == '<' || c == '[')) ++depth;
        else if (i < end && (c == ')' || c == '>' || c == ']')) --depth;
        else if (i == end || (c == ',' && depth == 0)) {
            size_t start = i;
            while (start > from && (ident(l[start - 1]) || ((l[start - 1] == '.' || l[start - 1] == '#') && start < i && digit(l[start])))) --start;
            Line ln{at + from, l.substr(from, i - from), start > from && start < i && alpha(l[start]) ? start - from : ~size_t{0}};
            if (ln.declares != ~size_t{0}) read_words(ln, out, 0);
            from = i + 1;
        }
    }
}

void gimple_read(std::string_view text, IrReader& out) {
    struct Brace {
        size_t header = 0, block = ~size_t{0};  // the rows it folds under, and of the basic block being read in it
    };
    std::vector<Brace> braces;
    size_t row = 0, last_written = 0, before = 0;  // (the last rows with something in them)
    size_t head_at = 0, head_row = ~size_t{0}, name_at = 0;
    std::optional<Flow> flow(std::in_place, out);
    std::string_view name;
    for (size_t at = 0; at < text.size(); ++row) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = text.substr(at, nl - at);
        size_t from = std::min(l.find_first_not_of(' '), l.size());
        for (size_t n; (n = place_length(l, from));) from = std::min(l.find_first_not_of(' ', from + n), l.size());
        const std::string_view t = trim(l.substr(from));
        const size_t was_written = last_written;
        if (!t.empty()) before = std::exchange(last_written, row);
        size_t n = 0, n_to = 0, params = 0;
        if (braces.empty() && l.starts_with(";;")) {
            out.ink(at, nl, IrInk::kComment);
        } else if (braces.empty() && heading(l, &n, &n_to, &params)) {
            // The function itself is known everywhere; its parameters, in it.
            if (out.depth()) out.close();
            name = l.substr(n, n_to - n);
            name_at = at + n, head_at = at, head_row = row;
            Line before_name{at, l.substr(0, n), n};
            read_words(before_name, out, 0);
            out.ink(at + n, at + n_to, IrInk::kFunction);
            out.define(name, at + n, name.size());
            out.open();
            out.function(name, head_at, name_at);
            flow.emplace(out);
            read_params(at, l, params, out);
        } else if (t == "{" && (!braces.empty() || head_row != ~size_t{0})) {
            for (size_t i = 0; size_t k = place_length(l, std::min(l.find_first_not_of(' ', i), l.size()));) {
                i = l.find_first_not_of(' ', i);
                out.ink(at + i, at + i + k, IrInk::kComment);
                i += k;
            }
            // (Under the line that opens it: try, a function's heading. A block of its own folds under its brace.)
            const std::string_view up = trim(text.substr(0, at ? at - 1 : 0));
            const std::string_view above = up.substr(up.rfind('\n') + 1);
            const bool headed = braces.empty() || above.ends_with("try") || above.ends_with("finally") || above.ends_with("catch") || above.ends_with("else") || above.ends_with(')');
            if (!braces.empty()) out.open();
            braces.push_back({headed && last_written ? before : row});
            if (braces.size() > 1) flow->statement(text, at, t);
        } else if (t == "}" && !braces.empty()) {
            const Brace b = braces.back();
            braces.pop_back();
            if (b.block != ~size_t{0}) out.fold(b.block, was_written);
            if (row > b.header + 1) out.fold(b.header, row - 1);
            out.close();
            if (!braces.empty()) {
                flow->statement(text, at, t);
            } else {
                out.symbol(name, 12, head_at, nl, name_at);
                out.function_end(at);
                head_row = ~size_t{0};
            }
        } else if (!braces.empty()) {
            if (t.starts_with("<bb ") && t.ends_with(':')) {
                if (braces.back().block != ~size_t{0}) out.fold(braces.back().block, was_written);
                braces.back().block = row;
            }
            Line ln{at, l};
            size_t d = 0, d_len = 0;
            if (declared(l, &d, &d_len)) ln.declares = d;
            else flow->statement(text, at, t);
            read_words(ln, out, static_cast<u32>(braces.size() - 1));
        } else if (!t.empty()) {  // (what a pass said, a function's attributes)
            out.ink(at, nl, t.starts_with("__attribute__") || t.starts_with("[[") ? IrInk::kAttribute : IrInk::kComment);
        }
        at = nl + 1;
    }
    if (!braces.empty()) {  // (a function cut short)
        out.fold(braces.front().header, last_written);
        out.symbol(name, 12, head_at, text.size(), name_at);
    }
}

// ---------------------------------------------------------------- GCC's output beside the file

IrShown gimple_show(std::string_view text, std::string_view source, bool debug) {
    IrShown v;
    bool blank = true, goes_on = false;
    u32 line = 0, in = 0;  // (the place's line in the file compiled, and in the file it names)
    std::string_view named;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view l = text.substr(at, nl - at);
        at = nl + 1;
        if (l.ends_with('\r')) l.remove_suffix(1);
        const size_t indent = std::min(l.find_first_not_of(' '), l.size());
        size_t i = indent;
        std::string_view file;
        u32 of = 0;
        const size_t placed = place_length(l, i, &file, &of);
        for (size_t n; (n = place_length(l, i));) i = std::min(l.find_first_not_of(' ', i + n), l.size());
        const std::string_view t = trim(l.substr(i));
        // (An if's two ways out are on lines of their own, with no place: they are of its line.)
        const bool way = goes_on && (t == "else" || t.starts_with("goto "));
        if (!way) line = placed && same_source(file, source) ? of : 0, in = placed ? of : 0, named = file;
        goes_on = way || t.starts_with("if (");
        if (!debug) {
            if (t.starts_with("# DEBUG ") || (indent == 0 && (t.starts_with("Removing basic block ") || t.starts_with("Merging blocks ")))) continue;
        }
        if (t.empty() && blank) continue;
        blank = t.empty();
        if (debug) {
            v.text += l;
        } else {
            v.text.append(indent, ' ');
            // (The places in the statement go too, and strings stay as they are.)
            for (size_t k = i; k < l.size();) {
                if (const size_t n = place_length(l, k)) {
                    k += n;
                    if (k < l.size() && l[k] == ' ') ++k;
                } else if (l[k] == '"') {
                    const size_t from = k++;
                    while (k < l.size() && l[k] != '"') k += l[k] == '\\' ? 2 : 1;
                    k = std::min(k + 1, l.size());
                    v.text += l.substr(from, k - from);
                } else {
                    v.text += l[k++];
                }
            }
        }
        v.text += '\n';
        v.line.push_back(line);
        if (in) v.places.add(v.places.file(named), in);  // (no word of the call it was inlined at)
        v.places.line_done();
    }
    while (!v.text.empty() && v.text.back() == '\n') {
        v.text.pop_back();
        if (!v.text.empty() && v.text.back() == '\n') v.line.pop_back(), v.places.ends.pop_back();
    }
    return v;
}

// ---------------------------------------------------------------- GCC

std::vector<std::string> gimple_command(std::vector<std::string> command, size_t form) {
    const std::string pass = form == 1 ? "optimized" : "gimple";
    const std::vector<std::string> with{"-S", "-fdump-tree-" + pass + "-lineno=stdout", "-o", "/dev/null"};
    command.insert(command.begin() + 1, with.begin(), with.end());
    return command;
}

// sum.cpp.006t.gimple, sum.cpp.262t.optimized (a dump's own name), or NAME.gimple.
bool gimple_file(std::string_view name) { return name.ends_with(".gimple") || gcc_dump_file(name, 't'); }

}  // namespace

BLIT_IR(gimple, 200, {
    .lang = "gimple",
    .name = "GIMPLE",
    .forms = {"GIMPLE", "GIMPLE, optimized"},
    .last_form = 1,
    .maker = "gcc",
    .is_file = gimple_file,
    .read = gimple_read,
    .show = gimple_show,
    .makes = is_gcc,
    .compilers = gcc_compilers,
    .command = gimple_command,
})

}  // namespace blit
