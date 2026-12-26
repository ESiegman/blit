// Reading the signatures of a C or C++ file (signatures.hpp): its words
// (comments, strings and preprocessor lines out), then its namespaces and
// classes, and in them each statement that declares or defines a function.
#include "signatures.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <iterator>
#include <utility>

namespace blit {

namespace {

constexpr size_t kNone = ~size_t{0};

using Tok = SigToken;

bool name_start(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '$' || static_cast<unsigned char>(c) >= 0x80; }
bool name_char(char c) { return name_start(c) || std::isdigit(static_cast<unsigned char>(c)); }

template <size_t N>
bool one_of(std::string_view w, const std::string_view (&list)[N]) {
    return std::ranges::find(list, w) != std::end(list);
}

// The text's words, and where something new goes at its end: before the
// #endif of an include guard.
//
// Of an #if and its #else both are read, unless the first leaves a brace
// open or shuts one (the same function's first line written twice): then
// only the first is. `#if 0` is passed over.
class Lexer {
public:
    explicit Lexer(std::string_view text, u64 from, u64 to) : t_(text), i_(from), end_(std::min<u64>(to, text.size())) {}
    std::vector<Tok> toks;
    u64 guard = kNone;  // (the last #endif, when it ends what the first line of the file began)

    void run() {
        bool fresh = true;  // (nothing but spaces so far on this line)
        while (i_ < end_) {
            const char c = t_[i_];
            if (c == '\n') {
                fresh = true;
                ++i_;
            } else if (std::isspace(static_cast<unsigned char>(c)) || c == '\\') {
                ++i_;
            } else if (c == '/' && at(1) == '/') {
                line_end();
            } else if (c == '/' && at(1) == '*') {
                const size_t e = t_.find("*/", i_ + 2);
                i_ = e == std::string_view::npos ? end_ : e + 2;
            } else if (c == '#' && fresh) {
                directive();
            } else {
                fresh = false;
                word();
            }
        }
        if (guard_open_ && guard_end_ != kNone && toks.size() == guard_toks_) guard = guard_end_;
    }

private:
    struct Branch {
        i64 at_if = 0;       // the braces open where it began
        bool first = true, skip = false, zero = false, guard = false;
    };

    char at(size_t n) const { return i_ + n < end_ ? t_[i_ + n] : '\0'; }
    bool skipping() const {
        return std::ranges::any_of(open_, [](const Branch& b) { return b.skip; });
    }
    // To the end of the line (one ended by a backslash goes on; a /* in it is passed over).
    void line_end() {
        while (i_ < end_ && t_[i_] != '\n') {
            if (t_[i_] == '\\' && (at(1) == '\n' || (at(1) == '\r' && at(2) == '\n'))) i_ += at(1) == '\n' ? 2 : 3;
            else ++i_;
        }
    }
    void directive() {
        const u64 hash = i_++;
        while (i_ < end_ && (t_[i_] == ' ' || t_[i_] == '\t')) ++i_;
        const u64 w0 = i_;
        while (i_ < end_ && name_char(t_[i_])) ++i_;
        const std::string_view w = t_.substr(w0, i_ - w0);
        while (i_ < end_ && (t_[i_] == ' ' || t_[i_] == '\t')) ++i_;
        const bool zero = at(0) == '0' && !name_char(at(1));
        while (i_ < end_ && t_[i_] != '\n') {  // (a comment that begins here may end lines below)
            if (t_[i_] == '/' && at(1) == '*') {
                const size_t e = t_.find("*/", i_ + 2);
                i_ = e == std::string_view::npos ? end_ : e + 2;
            } else if (t_[i_] == '/' && at(1) == '/') {
                line_end();
            } else if (t_[i_] == '\\' && (at(1) == '\n' || (at(1) == '\r' && at(2) == '\n'))) {
                i_ += at(1) == '\n' ? 2 : 3;
            } else {
                ++i_;
            }
        }
        if (w == "if" || w == "ifdef" || w == "ifndef") {
            Branch b;
            b.at_if = braces_;
            b.zero = b.skip = w == "if" && zero;
            if (toks.empty() && open_.empty() && !guard_open_) b.guard = guard_open_ = true;
            open_.push_back(b);
        } else if ((w == "else" || w == "elif" || w == "elifdef" || w == "elifndef") && !open_.empty()) {
            Branch& b = open_.back();
            if (b.zero) b.zero = b.skip = false;
            else if (b.first) b.first = false, b.skip = braces_ != b.at_if;
        } else if (w == "endif" && !open_.empty()) {
            if (open_.back().guard) guard_end_ = hash, guard_toks_ = toks.size();
            open_.pop_back();
        }
    }
    void push(u64 a, u64 b, Tok::Kind k) {
        if (!skipping()) toks.push_back({a, b, k});
    }
    void quoted(u64 a, char q) {
        ++i_;
        while (i_ < end_ && t_[i_] != q && t_[i_] != '\n') i_ += t_[i_] == '\\' && i_ + 1 < end_ ? 2 : 1;
        i_ = std::min(i_ + 1, end_);
        push(a, i_, Tok::kString);
    }
    void word() {
        const u64 a = i_;
        const char c = t_[i_];
        if (c == '"' || c == '\'') return quoted(a, c);
        if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && std::isdigit(static_cast<unsigned char>(at(1))))) {
            while (i_ < end_ && (name_char(t_[i_]) || t_[i_] == '.' || (t_[i_] == '\'' && name_char(at(1))) ||
                                 ((t_[i_] == '+' || t_[i_] == '-') && std::string_view("eEpP").find(t_[i_ - 1]) != std::string_view::npos)))
                ++i_;
            return push(a, i_, Tok::kNumber);
        }
        if (name_start(c)) {
            while (i_ < end_ && name_char(t_[i_])) ++i_;
            const std::string_view w = t_.substr(a, i_ - a);
            if (at(0) == '"' || at(0) == '\'') {
                static constexpr std::string_view kRaw[] = {"R", "u8R", "uR", "UR", "LR"}, kPlain[] = {"u8", "u", "U", "L"};
                if (at(0) == '"' && one_of(w, kRaw)) {
                    const size_t paren = t_.find('(', i_);
                    if (paren != std::string_view::npos && paren < i_ + 18) {
                        const std::string shut = ")" + std::string(t_.substr(i_ + 1, paren - i_ - 1)) + "\"";
                        const size_t e = t_.find(shut, paren);
                        i_ = e == std::string_view::npos ? end_ : std::min<u64>(e + shut.size(), end_);
                        return push(a, i_, Tok::kString);
                    }
                }
                if (one_of(w, kPlain)) return quoted(a, at(0));
            }
            return push(a, i_, Tok::kName);
        }
        size_t n = 1;
        for (const std::string_view m : {"...", "::", "->", "&&", "||", "==", "!=", "<=", ">=", "<<", "##"})
            if (t_.substr(i_).starts_with(m) && i_ + m.size() <= end_) {
                n = m.size();
                break;
            }
        i_ += n;
        if (!skipping()) braces_ += c == '{' ? 1 : c == '}' ? -1 : 0;
        push(a, i_, Tok::kMark);
    }

    std::string_view t_;
    u64 i_, end_;
    i64 braces_ = 0;
    std::vector<Branch> open_;
    bool guard_open_ = false;
    u64 guard_end_ = kNone;
    size_t guard_toks_ = 0;
};

constexpr std::string_view kNumbers[] = {"unsigned", "signed", "short", "long", "int", "char"};
constexpr std::string_view kBuiltin[] = {"void", "bool", "char", "wchar_t", "char8_t", "char16_t", "char32_t", "short", "int", "long", "signed", "unsigned", "float", "double", "auto", "_Bool", "__int128"};
constexpr std::string_view kElaborate[] = {"struct", "class", "enum", "union", "typename", "register", "template", "this", "restrict", "__restrict", "__restrict__"};
constexpr std::string_view kSpecifiers[] = {"static", "extern", "inline", "virtual", "explicit", "friend", "constexpr", "consteval", "constinit", "register", "thread_local", "_Thread_local", "mutable", "__inline", "__inline__", "__forceinline", "_Noreturn", "__extension__"};
constexpr std::string_view kGrouped[] = {"__attribute__", "__attribute", "__declspec", "alignas", "_Alignas", "explicit"};  // (what goes with a specifier, in parentheses)
constexpr std::string_view kAfter[] = {"const", "volatile", "noexcept", "override", "final", "requires", "throw", "try", "asm", "__asm__", "__asm", "__attribute__", "__attribute"};
constexpr std::string_view kNotNames[] = {
    "alignas", "alignof", "asm", "auto", "bool", "break", "case", "catch", "char", "char16_t", "char32_t", "char8_t", "class", "co_await", "co_return", "co_yield", "concept",
    "const", "const_cast", "consteval", "constexpr", "constinit", "continue", "decltype", "default", "delete", "do", "double", "dynamic_cast", "else", "enum", "explicit", "export",
    "extern", "false", "float", "for", "friend", "goto", "if", "inline", "int", "long", "mutable", "namespace", "new", "noexcept", "nullptr", "operator", "private", "protected",
    "public", "register", "reinterpret_cast", "requires", "return", "short", "signed", "sizeof", "static", "static_assert", "static_cast", "struct", "switch", "template", "this",
    "thread_local", "throw", "true", "try", "typedef", "typeid", "typename", "union", "unsigned", "using", "virtual", "void", "volatile", "wchar_t", "while"};

// A word in capitals is a macro more often than a type (EXPORT, WINAPI, Q_OBJECT).
bool capitals(std::string_view w) {
    if (w.size() < 2) return false;
    if (w.starts_with("__") && w.ends_with("__") && w.size() > 4) return true;  // (__global__, __host__)
    bool any = false;
    for (const char c : w) {
        if (std::islower(static_cast<unsigned char>(c))) return false;
        any = any || std::isupper(static_cast<unsigned char>(c));
    }
    return any;
}

std::string join_scope(const std::string& a, const std::string& b) { return a.empty() ? b : b.empty() ? a : a + "::" + b; }

// Where the reader is: the namespaces and classes around it.
struct Around {
    std::string scope;                 // whole
    std::string space;                 // only its namespaces
    std::vector<std::string> parts;    // each one's name, without its arguments
    std::vector<std::string> params;   // the class templates' parameters, outermost first
    std::string cls;                   // the class it is in, by its last name ("" in none)
    bool nameless = false;
};

struct Id {
    struct Part {
        std::string name;
        size_t at = 0;            // its token
        size_t lt = 0, gt = 0;    // its arguments' brackets (0: none)
    };
    std::vector<Part> parts;
    size_t from = 0, to = 0;  // (its tokens, the last one's end past it)
    bool op = false, conversion = false;
};

class Reader {
public:
    Reader(std::string_view text, SigFile& out) : t_(text), out_(out) {
        Lexer lex(text, 0, text.size());
        lex.run();
        k_ = std::move(lex.toks);
        out_.end = lex.guard != kNone ? lex.guard : text.size();
        match();
    }
    void run() { block(0, k_.size(), {}); }

private:
    std::string_view w(size_t i) const { return i < k_.size() ? t_.substr(k_[i].a, k_[i].b - k_[i].a) : std::string_view(); }
    bool is(size_t i, std::string_view s) const { return i < k_.size() && k_[i].kind != Tok::kString && w(i) == s; }
    bool word_at(size_t i) const { return i < k_.size() && k_[i].kind == Tok::kName; }
    bool named(size_t i) const { return word_at(i) && !one_of(w(i), kNotNames); }
    size_t past(size_t i) const { return i < pair_.size() && pair_[i] != kNone ? pair_[i] + 1 : kNone; }  // (past the group that opens at i)
    SigRange range(size_t i, size_t j) const { return j > i ? SigRange{k_[i].a, k_[j - 1].b} : SigRange{}; }

    void match() {
        pair_.assign(k_.size(), kNone);
        std::vector<size_t> open;
        for (size_t i = 0; i < k_.size(); ++i) {
            if (k_[i].kind != Tok::kMark || k_[i].b != k_[i].a + 1) continue;
            const char c = t_[k_[i].a];
            if (c == '(' || c == '[' || c == '{') {
                open.push_back(i);
            } else if (c == ')' || c == ']' || c == '}') {
                const char want = c == ')' ? '(' : c == ']' ? '[' : '{';
                // (One of another kind left open is the mistake, if this one's own is under it.)
                size_t n = open.size();
                while (n && t_[k_[open[n - 1]].a] != want) --n;
                if (!n) continue;
                pair_[open[n - 1]] = i;
                pair_[i] = open[n - 1];
                open.resize(n - 1);
            }
        }
    }

    // The ">" of the "<" at i; kNone when it is no template's.
    size_t angle(size_t i, size_t end) const {
        int depth = 0;
        for (size_t j = i, n = 0; j < end && n < 4000; ++j, ++n) {
            if (k_[j].kind != Tok::kMark) continue;
            const std::string_view m = w(j);
            if (m == "<") ++depth;
            else if (m == ">") {
                if (--depth == 0) return j;
            } else if (m == "(" || m == "[" || m == "{") {
                if (past(j) == kNone) return kNone;
                j = pair_[j];
            } else if (m == ";" || m == "}" || m == ")" || m == "]") {
                return kNone;
            }
        }
        return kNone;
    }

    bool id(size_t i, size_t end, Id* out) const {
        *out = {};
        out->from = i;
        size_t j = i;
        if (is(j, "::")) ++j;
        for (;;) {
            if (is(j, "template")) ++j;
            Id::Part p;
            p.at = j;
            if (is(j, "~") && named(j + 1)) {
                p.name = "~" + std::string(w(j + 1));
                j += 2;
            } else if (is(j, "operator")) {
                if (!operator_name(&j, end, &p.name, &out->conversion)) return false;
                out->op = true;
                out->parts.push_back(std::move(p));
                break;
            } else if (named(j)) {
                p.name = w(j);
                ++j;
            } else {
                return false;
            }
            if (is(j, "<") && j < end)
                if (const size_t gt = angle(j, end); gt != kNone) p.lt = j, p.gt = gt, j = gt + 1;
            out->parts.push_back(std::move(p));
            if (!is(j, "::") || j + 1 >= end || !(named(j + 1) || is(j + 1, "~") || is(j + 1, "operator") || is(j + 1, "template"))) break;
            ++j;
        }
        out->to = std::min(j, end);
        return j <= end;
    }

    bool operator_name(size_t* at, size_t end, std::string* name, bool* conversion) const {
        size_t j = *at + 1;
        *name = "operator";
        if (is(j, "(") && is(j + 1, ")")) {
            *name += "()", j += 2;
        } else if (is(j, "[") && is(j + 1, "]")) {
            *name += "[]", j += 2;
        } else if (is(j, "new") || is(j, "delete")) {
            *name += " " + std::string(w(j++));
            if (is(j, "[") && is(j + 1, "]")) *name += "[]", j += 2;
        } else if (is(j, "co_await")) {
            *name += " co_await", ++j;
        } else if (j < k_.size() && k_[j].kind == Tok::kString) {  // (operator""_ms, or with a space)
            *name += w(j++);
            if (named(j)) *name += w(j++);
        } else if (j < k_.size() && k_[j].kind == Tok::kMark && !is(j, "::")) {
            for (int n = 0; n < 4 && j < end && k_[j].kind == Tok::kMark && !is(j, "(") && (n == 0 || k_[j].a == k_[j - 1].b); ++n) *name += w(j++);
        } else {  // (a conversion: the type up to its parentheses)
            *conversion = true;
            const size_t from = j;
            while (j < end && !is(j, "(")) {
                if (is(j, ";") || is(j, "{")) return false;
                if (is(j, "<")) {
                    const size_t gt = angle(j, end);
                    if (gt == kNone) return false;
                    j = gt;
                }
                ++j;
            }
            SigWords words;
            canon(from, j, kNone, {}, {}, &words);
            for (const std::string& x : words) *name += " " + x;
        }
        *at = j;
        return j < end;
    }

    // ------------------------------------------------------------ types as words

    using Names = std::map<std::string, std::string, std::less<>>;  // (a parameter's name to what stands for it)

    void id_words(const Id& x, const Names& names, const std::vector<std::string>& scope, SigWords* out) const {
        size_t from = 0;
        while (from + 1 < x.parts.size() && std::ranges::find(scope, x.parts[from].name) != scope.end()) ++from;
        std::string word;
        for (size_t p = from; p < x.parts.size(); ++p) {
            const Id::Part& part = x.parts[p];
            if (p == from && x.parts.size() == from + 1)
                if (const auto it = names.find(part.name); it != names.end()) word = it->second;
            if (word.empty() || p > from) word += (p > from ? "::" : "") + part.name;
            if (!part.lt) continue;
            SigWords args = {"<"};
            bool own = std::ranges::find(scope, part.name) != scope.end();  // (Widget<T> in Widget: itself)
            size_t a = part.lt + 1;
            for (size_t j = a; j <= part.gt; ++j) {
                if (is(j, "<")) {
                    if (const size_t gt = angle(j, part.gt); gt != kNone) j = gt;
                } else if (is(j, "(") || is(j, "[") || is(j, "{")) {
                    j = std::min(pair_[j], part.gt);
                } else if (is(j, ",") || j == part.gt) {
                    SigWords arg;
                    canon(a, j, kNone, names, scope, &arg);
                    own = own && !arg.empty() && arg[0].starts_with("$");
                    if (args.size() > 1) args.emplace_back(",");
                    args.insert(args.end(), arg.begin(), arg.end());
                    a = j + 1;
                }
            }
            args.emplace_back(">");
            if (own) continue;
            out->push_back(std::exchange(word, {}));
            out->insert(out->end(), args.begin(), args.end());
        }
        if (!word.empty()) out->push_back(std::move(word));
    }

    // The words of tokens i to j, but for the one at `skip` (a parameter's name).
    void canon(size_t i, size_t j, size_t skip, const Names& names, const std::vector<std::string>& scope, SigWords* out) const {
        bool lead = true, is_const = false, is_volatile = false;
        std::map<std::string, int> num;
        SigWords head;
        auto flush = [&] {
            lead = false;
            if (is_const) out->emplace_back("const");
            if (is_volatile) out->emplace_back("volatile");
            if (!num.empty()) {
                const bool u = num.contains("unsigned"), s = num.contains("signed");
                if (num.contains("char")) out->emplace_back(u ? "unsigned char" : s ? "signed char" : "char");
                else if (std::ranges::find(head, std::string_view("double")) != head.end()) out->emplace_back("long");
                else out->emplace_back(std::string(u ? "unsigned " : "") + (num.contains("short") ? "short" : num.contains("long") ? (num["long"] > 1 ? "long long" : "long") : "int"));
            }
            out->insert(out->end(), head.begin(), head.end());
        };
        while (i < j) {
            const std::string_view x = w(i);
            if (i == skip) {
                ++i;
            } else if (is(i, "[") && is(i + 1, "[") && past(i) != kNone) {
                i = past(i);
            } else if (word_at(i) && one_of(x, kGrouped) && is(i + 1, "(") && past(i + 1) != kNone) {
                i = past(i + 1);
            } else if (word_at(i) && one_of(x, kElaborate)) {
                ++i;
            } else if (lead && (is(i, "const") || is(i, "volatile"))) {
                (x == "const" ? is_const : is_volatile) = true;
                ++i;
            } else if (lead && word_at(i) && one_of(x, kNumbers)) {
                ++num[std::string(x)];
                ++i;
            } else if (Id at; (named(i) || is(i, "::")) && id(i, j, &at)) {
                id_words(at, names, scope, lead ? &head : out);
                i = at.to;
            } else if (lead && word_at(i) && !is(i, "decltype")) {
                head.emplace_back(x);
                ++i;
            } else {
                if (lead) flush();
                out->emplace_back(x);
                if (is(i, "(") && pair_[i] != kNone && pair_[i] < j && !is(i + 1, "*") && !is(i + 1, "&") && !is(i + 1, "&&") && !is(i + 1, "^") && !(i && is(i - 1, "decltype"))) {
                    // (A function's type: its parameters' names are no part of it.)
                    std::vector<SigParam> ps;
                    std::vector<Span> spans = std::exchange(spans_, {});
                    bool plain = true;
                    const bool list = params(i + 1, pair_[i], false, &ps, &plain) && plain;
                    std::swap(spans, spans_);
                    if (list) {
                        param_words(ps, spans, false, names, scope);
                        for (size_t n = 0; n < ps.size(); ++n) {
                            if (n) out->emplace_back(",");
                            out->insert(out->end(), ps[n].type.begin(), ps[n].type.end());
                        }
                        i = pair_[i];
                        continue;
                    }
                }
                ++i;
            }
        }
        if (lead) flush();
    }

    // ------------------------------------------------------------ parameters

    // The parameters between tokens i and j; false: this is no list of
    // parameters (a variable's first value). `plain` false: one of them
    // could not be read.
    bool params(size_t i, size_t j, bool of_template, std::vector<SigParam>* out, bool* plain) const {
        if (i >= j || (j == i + 1 && is(i, "void"))) return true;
        size_t from = i, eq = kNone;
        for (size_t n = i; n <= j; ++n) {
            if (n < j && !is(n, ",")) {
                if (is(n, "(") || is(n, "[") || is(n, "{")) {
                    if (past(n) == kNone) return false;
                    n = pair_[n];
                } else if (is(n, "<")) {
                    const size_t gt = angle(n, j);
                    // (In a default a "<" may be less than: a template's when what follows its ">" goes on so.)
                    if (gt != kNone && (eq == kNone || gt + 1 == j || is(gt + 1, "(") || is(gt + 1, "{") || is(gt + 1, "::") || is(gt + 1, ",") || is(gt + 1, ">"))) n = gt;
                } else if (is(n, "=") && eq == kNone) {
                    eq = n;
                }
                continue;
            }
            if (from == n) return false;
            SigParam p;
            if (!param(from, eq == kNone ? n : eq, of_template, &p, plain)) return false;
            p.all = range(from, n);
            if (eq != kNone) p.value = range(eq + 1, n);
            out->push_back(std::move(p));
            from = n + 1;
            eq = kNone;
        }
        return true;
    }

    bool param(size_t i, size_t j, bool of_template, SigParam* p, bool* plain) const {
        if (i >= j) return false;
        p->decl = range(i, j);
        for (size_t n = i; n < j; ++n) {  // (an expression's marks: a value, not a parameter)
            if (k_[n].kind == Tok::kNumber || k_[n].kind == Tok::kString || is(n, "true") || is(n, "false") || is(n, "nullptr") || is(n, ".") || is(n, "->") || is(n, "+") || is(n, "-") || is(n, "/") || is(n, "!"))
                return false;
            if (is(n, "[") || is(n, "(")) {
                if (past(n) == kNone) return false;
                n = pair_[n];
            } else if (is(n, "<")) {
                if (const size_t gt = angle(n, j); gt != kNone) n = gt;
            }
        }
        size_t name = kNone, last = j;
        bool type = false;  // (a word that is a type has come: what is last after it is the name)
        for (size_t n = i; n < j; ++n) {
            if (is(n, "[") && is(n + 1, "[") && past(n) != kNone) {
                if (last == j && type) last = n;
                n = pair_[n];
            } else if (word_at(n) && (one_of(w(n), kGrouped) || is(n, "decltype")) && is(n + 1, "(") && past(n + 1) != kNone) {
                type = type || is(n, "decltype");
                n = pair_[n + 1];
            } else if (is(n, "[")) {
                break;
            } else if (is(n, "(")) {
                if (past(n) == kNone) return false;
                const size_t shut = pair_[n];
                if (name != kNone && capitals(w(name)) && shut == n + 2 && named(n + 1)) {  // (int UNUSED(x))
                    *plain = false;
                } else if (is(n + 1, "*") || is(n + 1, "&") || is(n + 1, "&&") || is(n + 1, "^") || (named(n + 1) && is(n + 2, "::"))) {  // (void (*done)(int), int (&all)[4])
                    name = kNone;
                    for (size_t m = n + 1; m < shut && !is(m, "(") && !is(m, "["); ++m)
                        if (named(m) && !is(m + 1, "::")) name = m;
                }
                break;
            } else if (is(n, "*") || is(n, "&") || is(n, "&&") || is(n, "...") || is(n, "^")) {
                name = kNone;
                type = true;
            } else if (is(n, "class") || is(n, "typename")) {
                type = type || of_template;
            } else if (is(n, "struct") || is(n, "enum") || is(n, "union")) {
                if (Id at; id(n + 1, j, &at)) type = true, n = at.to - 1;
            } else if (is(n, "template") && is(n + 1, "<")) {  // (template <class> class C)
                const size_t gt = angle(n + 1, j);
                if (gt == kNone) return false;
                n = gt;
            } else if (word_at(n) && one_of(w(n), kBuiltin)) {
                type = true;
                name = kNone;
            } else if (Id at; (named(n) || is(n, "::")) && id(n, j, &at)) {
                name = type && at.parts.size() == 1 && !at.parts[0].lt && !is(n, "::") ? n : kNone;
                type = true;
                n = at.to - 1;
            } else if (!word_at(n)) {
                return false;
            }
        }
        p->type.clear();
        if (name != kNone) p->name = {k_[name].a, k_[name].b}, p->called = w(name);
        p->decl = range(i, last);
        spans_.push_back({i, last, name});
        return true;
    }

    // The words of each parameter's type, once the names that stand for
    // others are known (the spans kept while they were read).
    struct Span {
        size_t i = 0, j = 0, name = kNone;
    };
    mutable std::vector<Span> spans_;

    void param_words(std::vector<SigParam>& ps, const std::vector<Span>& spans, bool of_template, const Names& names, const std::vector<std::string>& scope) const {
        for (size_t n = 0; n < ps.size() && n < spans.size(); ++n) {
            const Span& s = spans[n];
            SigWords& out = ps[n].type;
            canon(s.i, s.j, s.name, names, scope, &out);
            if (of_template) {
                if (is(s.i, "class") || is(s.i, "typename")) out.insert(out.begin(), "typename");
                continue;
            }
            // `int a[]` is `int* a`; a const of the value itself is the function's own.
            const auto array = std::ranges::find(out, std::string_view("["));
            if (array != out.end() && std::find(out.begin(), array, std::string_view("(")) == array) {
                const auto shut = std::find(array, out.end(), std::string_view("]"));
                if (shut != out.end()) out.erase(array + 1, shut + 1), *std::ranges::find(out, std::string_view("[")) = "*";
            }
            const bool points = std::ranges::any_of(out, [](const std::string& x) { return x == "*" || x == "&" || x == "&&" || x == "(" || x == "[" || x == "^"; });
            if (!points)
                while (out.size() > 1 && (out[0] == "const" || out[0] == "volatile")) out.erase(out.begin());
            while (out.size() > 1 && (out.back() == "const" || out.back() == "volatile")) out.pop_back();
        }
    }

    // A "requires" at i: past its constraint (primaries joined by && and ||).
    size_t constraint(size_t i, size_t end) const {
        size_t j = i + 1;
        for (;;) {
            while (is(j, "!")) ++j;
            if (is(j, "(")) {
                j = past(j);
            } else if (is(j, "requires")) {
                ++j;
                if (is(j, "(")) j = past(j);
                if (j == kNone || !is(j, "{")) return kNone;
                j = past(j);
            } else if (Id at; id(j, end, &at)) {
                j = at.to;
                if (is(j, "(") && j > at.from && !is(j - 1, ">")) j = past(j);
            } else if (is(j, "true") || is(j, "false")) {
                ++j;
            } else {
                return kNone;
            }
            if (j == kNone || j >= end) return j == kNone ? kNone : end;
            if (!is(j, "&&") && !is(j, "||")) return j;
            ++j;
        }
    }

    // ------------------------------------------------------------ statements

    struct Header {
        SigTemplate t;
        std::vector<Span> spans;
        size_t need0 = 0, need1 = 0;
        std::vector<std::string> names() const {
            std::vector<std::string> out;
            for (const SigParam& p : t.params) out.push_back(p.called);
            return out;
        }
    };

    // Past the statement that is under way at j: its ";", or the "}" of a
    // body that nothing goes on after.
    size_t statement_end(size_t j, size_t end) const {
        while (j < end) {
            if (is(j, ";")) return j + 1;
            if (is(j, "}")) return j;
            if (is(j, "(") || is(j, "[") || is(j, "{")) {
                const bool brace = is(j, "{");
                const size_t to = past(j);
                if (to == kNone) {
                    if (brace) return end;
                    ++j;  // (half typed: what follows is read all the same)
                    continue;
                }
                j = to;
                if (brace && !(is(j, ";") || is(j, ",") || is(j, "=") || is(j, ".") || is(j, "(") || is(j, "[") || is(j, "*") || named(j))) return j;
                if (brace && named(j) && !is(j + 1, ";") && !is(j + 1, ",") && !is(j + 1, "=") && !is(j + 1, "[")) return j;
            } else {
                ++j;
            }
        }
        return end;
    }

    void add_type(const Around& in, const std::string& name) { out_.types.insert(join_scope(in.scope, name)); }

    void block(size_t i, size_t end, const Around& in) {
        while (i < end) {
            const size_t next = statement(i, end, in);
            i = next > i ? next : i + 1;
        }
    }

    size_t statement(size_t i, size_t end, const Around& in) {
        const size_t begin = i;
        if (is(i, ";") || is(i, "}")) return i + 1;
        if ((is(i, "public") || is(i, "private") || is(i, "protected") || is(i, "signals") || is(i, "Q_SIGNALS")) && (is(i + 1, ":") || is(i + 2, ":"))) return is(i + 1, ":") ? i + 2 : i + 3;
        while (i < end) {
            if (is(i, "[") && is(i + 1, "[") && past(i) != kNone) i = past(i);
            else if (is(i, "export")) ++i;
            else break;
        }
        if (is(i, "{")) return past(i) == kNone ? end : past(i);
        if (is(i, "extern") && i + 1 < end && k_[i + 1].kind == Tok::kString && is(i + 2, "{")) {
            const size_t to = past(i + 2);
            block(i + 3, to == kNone ? end : to - 1, in);
            return to == kNone ? end : to;
        }
        if (is(i, "namespace") || (is(i, "inline") && is(i + 1, "namespace"))) return space(i, end, in);
        std::vector<Header> headers;
        while (is(i, "template")) {
            if (!is(i + 1, "<")) return statement_end(i, end);  // (an instantiation)
            Header h;
            const size_t gt = angle(i + 1, end);
            if (gt == kNone) return statement_end(i, end);
            spans_.clear();
            bool plain = true;
            if (gt > i + 2 && !params(i + 2, gt, true, &h.t.params, &plain)) return statement_end(i, end);
            h.spans = std::exchange(spans_, {});
            h.t.inside = {k_[i + 1].b, k_[gt].a};
            size_t to = gt + 1;
            if (is(to, "requires")) {
                h.need0 = to;
                to = constraint(to, end);
                if (to == kNone) return statement_end(i, end);
                h.need1 = to;
                h.t.needs = range(h.need0, h.need1);
            }
            h.t.all = range(i, to);
            headers.push_back(std::move(h));
            i = to;
        }
        if (is(i, "using")) return use(i, end, in);
        if (is(i, "typedef")) return type_named(i, end, in);
        if (is(i, "friend") && (is(i + 1, "class") || is(i + 1, "struct") || is(i + 1, "union"))) return statement_end(i, end);
        for (const char* k : {"static_assert", "_Static_assert", "asm", "__asm__", "concept", "import", "module", "return", "if", "for", "while", "do", "switch", "case", "default", "else", "goto", "throw"})
            if (is(i, k)) return is(i, "import") || is(i, "module") ? (is(i + 1, "(") || is(i + 1, "=") ? function(begin, i, end, in, headers) : statement_end(i, end)) : statement_end(i, end);
        if (is(i, "enum")) {
            size_t j = i + 1;
            if (is(j, "class") || is(j, "struct")) ++j;
            if (named(j)) {
                size_t n = j + 1;
                if (is(n, ":"))
                    while (n < end && !is(n, "{") && !is(n, ";")) ++n;
                if (is(n, "{") || is(n, ";")) {
                    add_type(in, std::string(w(j)));
                    return statement_end(i, end);
                }
            } else {
                return statement_end(i, end);
            }
        }
        if (is(i, "class") || is(i, "struct") || is(i, "union")) {
            if (const size_t to = klass(i, end, in, headers); to != kNone) return to;
        }
        return function(begin, i, end, in, headers);
    }

    size_t space(size_t i, size_t end, const Around& in) {
        const bool clear = is(i, "inline");  // (an inline namespace's names are those of the one around it)
        size_t j = i + (clear ? 2 : 1);
        Around at = in;
        bool any = false;
        while (j < end && !is(j, "{")) {
            if (is(j, "=") || is(j, ";")) return statement_end(j, end);
            if (is(j, "[") && past(j) != kNone) {
                j = past(j);
                continue;
            }
            if (named(j) && !(capitals(w(j)) && (named(j + 1) || is(j + 1, "(")))) {
                any = true;
                if (!clear) {
                    at.scope = join_scope(at.scope, std::string(w(j)));
                    at.parts.emplace_back(w(j));
                }
            }
            ++j;
        }
        if (j >= end) return end;
        at.nameless = in.nameless || (!any && !clear);
        at.space = at.scope;
        const size_t to = past(j), shut = to == kNone ? end : to - 1;
        SigScope s;
        s.name = at.scope;
        s.nameless = at.nameless;
        s.inside = {k_[j].b, shut < k_.size() ? k_[shut].a : t_.size()};
        out_.scopes.push_back(std::move(s));
        block(j + 1, shut, at);
        return to == kNone ? end : to;
    }

    size_t use(size_t i, size_t end, const Around& in) {
        Id at;
        if (is(i + 1, "namespace")) {
            if (id(i + 2, end, &at)) {
                std::string name;
                for (const Id::Part& p : at.parts) name = join_scope(name, p.name);
                out_.used_spaces.push_back(name);
            }
        } else if (named(i + 1) && is(i + 2, "=")) {
            const std::string name(w(i + 1));
            add_type(in, name);
            const size_t to = statement_end(i, end);
            alias(name, i + 3, to - 1, in);
        } else if (id(i + 1, end, &at) && at.parts.size() > 1) {
            std::string from;
            for (size_t p = 0; p + 1 < at.parts.size(); ++p) from = join_scope(from, at.parts[p].name);
            out_.used_names[at.parts.back().name] = from;
        }
        return statement_end(i, end);
    }

    // `using name = ...`, a typedef: kept when it is a type's plain name or
    // a pointer to one (not a template's, nor a function's).
    void alias(const std::string& name, size_t i, size_t j, const Around& in) {
        if (j <= i || j - i > 12) return;
        for (size_t n = i; n < j; ++n)
            if (is(n, "(") || is(n, "{") || is(n, "[")) return;
        SigWords words;
        canon(i, j, kNone, {}, in.parts, &words);
        if (!words.empty() && !(words.size() == 1 && words[0] == name)) out_.aliases.emplace(name, SigAlias{join_scope(in.scope, name), std::move(words)});
    }

    size_t type_named(size_t i, size_t end, const Around& in) {
        const size_t to = statement_end(i, end);
        size_t last = to;
        while (last > i && (is(last - 1, ";") || last > end)) --last;
        if (last > i + 1 && named(last - 1)) {
            add_type(in, std::string(w(last - 1)));
            alias(std::string(w(last - 1)), i + 1, last - 1, in);
        } else {  // (typedef void (*Done)(int))
            for (size_t j = i; j + 2 < last; ++j)
                if (is(j, "(") && is(j + 1, "*") && named(j + 2)) {
                    add_type(in, std::string(w(j + 2)));
                    break;
                }
        }
        return to;
    }

    // A class's body, or one only declared; kNone: this is something else
    // that begins with "struct" (a function that returns one, a variable).
    size_t klass(size_t i, size_t end, const Around& in, const std::vector<Header>& headers) {
        size_t j = i + 1;
        Id name;
        bool have = false;
        while (j < end) {
            if (is(j, "[") && is(j + 1, "[") && past(j) != kNone) {
                j = past(j);
            } else if (word_at(j) && is(j + 1, "(") && (one_of(w(j), kGrouped) || capitals(w(j))) && past(j + 1) != kNone && !have) {
                j = past(j + 1);
            } else if (is(j, "final") && have) {
                ++j;
            } else if (Id at; (named(j) || is(j, "::")) && !is(j, "final") && id(j, end, &at)) {
                if (have && !capitals(name.parts.back().name)) return kNone;  // (struct A a...)
                name = std::move(at);
                have = true;
                j = name.to;
            } else {
                break;
            }
        }
        if (is(j, ";") && have && name.parts.size() == 1) {
            add_type(in, name.parts[0].name);
            return j + 1;
        }
        if (is(j, ":")) {
            while (j < end && !is(j, "{") && !is(j, ";")) {
                if (is(j, "<")) {
                    const size_t gt = angle(j, end);
                    j = gt == kNone ? j + 1 : gt + 1;
                } else {
                    j = is(j, "(") && past(j) != kNone ? past(j) : j + 1;
                }
            }
        }
        if (!is(j, "{")) return kNone;
        Around at = in;
        Names names;
        std::vector<std::string> own;
        for (const Header& h : headers)
            for (const std::string& n : h.names()) own.push_back(n);
        for (size_t n = 0; n < own.size(); ++n)
            if (!own[n].empty()) names[own[n]] = "$" + std::to_string(in.params.size() + n);
        if (have) {
            add_type(in, name.parts[0].name);
            for (const Id::Part& p : name.parts) {
                std::string part = p.name;
                if (p.lt) part += args_text(p, names);
                at.scope = join_scope(at.scope, part);
                at.parts.push_back(p.name);
            }
            at.cls = name.parts.back().name;
        } else {
            at.nameless = true;
            at.cls = "?";
        }
        at.params.insert(at.params.end(), own.begin(), own.end());
        const size_t to = past(j), shut = to == kNone ? end : to - 1;
        SigScope s;
        s.is_class = true;
        s.name = at.scope;
        s.nameless = at.nameless;
        s.params = at.params;
        s.inside = {k_[j].b, shut < k_.size() ? k_[shut].a : t_.size()};
        out_.scopes.push_back(std::move(s));
        block(j + 1, shut, at);
        return to == kNone ? end : statement_end(to, end);
    }

    // A specialization's arguments, as part of its name.
    std::string args_text(const Id::Part& p, const Names& names) const {
        SigWords words;
        canon(p.lt + 1, p.gt, kNone, names, {}, &words);
        std::string out = "<";
        for (const std::string& x : words) out += (out.size() > 1 ? " " : "") + x;
        return out + ">";
    }

    // What a declaration returns: the tokens from i to the name, but for
    // its specifiers, attributes and macros. False: no type is written so.
    bool returned(size_t i, size_t to, std::vector<size_t>* kept, size_t* constant) const {
        struct Unit {
            size_t i, j;
            bool real, caps;
        };
        std::vector<Unit> units;
        while (i < to) {
            if (is(i, "[") && is(i + 1, "[") && past(i) != kNone) {
                i = past(i);
            } else if (word_at(i) && one_of(w(i), kGrouped)) {
                i = is(i + 1, "(") && past(i + 1) != kNone ? past(i + 1) : i + 1;
            } else if (word_at(i) && one_of(w(i), kSpecifiers)) {
                if (is(i, "constexpr") || is(i, "consteval")) *constant = i;
                i += is(i, "extern") && i + 1 < to && k_[i + 1].kind == Tok::kString ? 2 : 1;
            } else if (is(i, "decltype") && is(i + 1, "(") && past(i + 1) != kNone) {
                units.push_back({i, past(i + 1), true, false});
                i = past(i + 1);
            } else if (named(i) && is(i + 1, "(") && past(i + 1) != kNone) {  // (a macro with arguments)
                i = past(i + 1);
            } else if (Id at; (named(i) || is(i, "::")) && id(i, to, &at)) {
                units.push_back({i, at.to, true, at.parts.size() == 1 && !at.parts[0].lt && capitals(at.parts[0].name)});
                i = at.to;
            } else if (word_at(i)) {
                units.push_back({i, i + 1, one_of(w(i), kBuiltin), false});
                ++i;
            } else if (is(i, "*") || is(i, "&") || is(i, "&&") || is(i, "^")) {
                units.push_back({i, i + 1, false, false});
                ++i;
            } else {
                return false;
            }
        }
        size_t real = static_cast<size_t>(std::ranges::count_if(units, &Unit::real));
        for (size_t n = units.size(); n-- > 0 && real > 1;)
            if (units[n].caps) units.erase(units.begin() + static_cast<std::ptrdiff_t>(n)), --real;
        if (!units.empty() && !real) return false;
        for (const Unit& u : units)
            for (size_t n = u.i; n < u.j; ++n) kept->push_back(n);
        return true;
    }

    size_t function(size_t begin, size_t d, size_t end, const Around& in, std::vector<Header>& headers) {
        // The first name with parentheses after it is what is declared.
        Id name;
        size_t j = d;
        bool found = false, typed = false;
        while (j < end && !found) {
            if (is(j, ";")) return j + 1;
            if (is(j, "}")) return j;
            if (j > d && !in.cls.empty() && (is(j, "public") || is(j, "private") || is(j, "protected")) && (is(j + 1, ":") || is(j + 2, ":"))) return j;  // (macros with no ";" before it)
            if (is(j, "[") && is(j + 1, "[") && past(j) != kNone) {
                j = past(j);
            } else if (word_at(j) && (one_of(w(j), kGrouped) || is(j, "decltype")) && is(j + 1, "(") && past(j + 1) != kNone) {
                j = past(j + 1);
            } else if (is(j, "operator") || is(j, "~") || is(j, "::") || named(j)) {
                Id at;
                if (!id(j, end, &at)) return statement_end(j, end);
                if (!is(at.to, "(")) {
                    typed = typed || !(at.parts.size() == 1 && capitals(at.parts[0].name));
                    j = at.to;
                    continue;
                }
                const size_t to = past(at.to);
                if (to == kNone) return statement_end(j, end);
                const bool simple = at.parts.size() == 1 && !at.op && !at.parts[0].name.starts_with("~");
                const bool caps_after = named(to) && capitals(w(to));
                const bool said_after = contract(to) || (typed && named(to) && w(to).starts_with("__") && is(to + 1, "("));  // (pre(x > 0), __must_hold(x): of this function)
                const bool type_after = (word_at(to) && !one_of(w(to), kAfter) && !caps_after && !said_after) || is(to, "::") || is(to, "~") || (is(to, "[") && is(to + 1, "["));
                if (simple && (type_after || (caps_after && !typed && capitals(at.parts[0].name)))) {  // (a macro, before what it is about)
                    j = to;
                    continue;
                }
                name = std::move(at);
                found = true;
            } else if (word_at(j) || is(j, "*") || is(j, "&") || is(j, "&&") || is(j, "^")) {
                typed = typed || (word_at(j) && one_of(w(j), kBuiltin));
                j += is(j, "extern") && j + 1 < end && k_[j + 1].kind == Tok::kString ? 2 : 1;
            } else {
                return statement_end(j, end);
            }
        }
        if (!found) return end;

        Signature s;
        const size_t open = name.to, shut = pair_[open];
        std::vector<size_t> kept;
        size_t constant = kNone;
        if (!returned(d, name.from, &kept, &constant)) return statement_end(open, end);
        const bool qualified = name.parts.size() > 1;
        const std::string& last = name.parts.back().name;
        if (kept.empty()) {  // (only a constructor, a destructor and a conversion say no type)
            const std::string of = qualified ? name.parts[name.parts.size() - 2].name : in.cls;
            if (!(name.conversion || (!of.empty() && (last == of || last == "~" + of)))) return statement_end(open, end);
        }
        bool is_static = false, is_friend = false;
        for (size_t n = d; n < name.from; ++n) is_static = is_static || is(n, "static"), is_friend = is_friend || is(n, "friend");
        spans_.clear();
        if (!params(open + 1, shut, false, &s.params, &s.plain)) return statement_end(open, end);
        const std::vector<Span> spans = std::exchange(spans_, {});

        // Whose it is, and which headers are its class's.
        const bool member = !in.cls.empty() && !is_friend;
        s.around = is_friend ? in.space : in.scope;
        s.scope = s.around;
        std::vector<std::string> parts = in.parts;
        size_t of_class = 0;
        for (size_t p = 0; p + 1 < name.parts.size(); ++p) of_class += name.parts[p].lt != 0;
        of_class = std::min(of_class, headers.size());
        s.outer_names = in.params;
        for (size_t h = 0; h < of_class; ++h) {
            for (const std::string& n : headers[h].names()) s.outer_names.push_back(n);
            s.outer.push_back(headers[h].t);
        }
        Names names;
        for (size_t n = 0; n < s.outer_names.size(); ++n)
            if (!s.outer_names[n].empty()) names[s.outer_names[n]] = "$" + std::to_string(n);
        for (size_t p = 0; p + 1 < name.parts.size(); ++p) {
            std::string part = name.parts[p].name;
            if (name.parts[p].lt) {  // (Widget<T>: Widget; Widget<int>: a specialization, itself)
                bool generic = true;
                for (size_t n = name.parts[p].lt + 1; n < name.parts[p].gt; ++n) generic = generic && (is(n, ",") || is(n, "...") || (named(n) && names.contains(w(n))));
                if (!generic) part += args_text(name.parts[p], names);
            }
            s.scope = join_scope(s.scope, part);
            parts.push_back(name.parts[p].name);
        }
        if (headers.size() > of_class) {
            Header& h = headers[of_class];
            s.templated = true;
            s.own_template = h.t;
            for (size_t n = 0; n < h.t.params.size(); ++n)
                if (!h.t.params[n].called.empty()) names[h.t.params[n].called] = "%" + std::to_string(n);
            param_words(s.own_template.params, h.spans, true, names, parts);
            if (h.need1) loose(h.need0 + 1, h.need1, names, parts, &s.own_template.needs_words);
        }
        s.name = last;
        if (name.parts.back().lt) s.name += args_text(name.parts.back(), names);
        param_words(s.params, spans, false, names, parts);
        s.decl_at = k_[d].a;
        s.named = range(name.from, name.to);
        s.last_name = {k_[name.parts.back().at].a, k_[name.to - 1].b};
        if (name.parts.back().lt) s.last_name.b = k_[name.parts.back().lt - 1].b;
        s.inside = {k_[open].b, k_[shut].a};
        if (constant != kNone) s.constexpr_at = range(constant, constant + 1), s.constant = is(constant, "constexpr") ? Signature::kConstexpr : Signature::kConsteval;
        if (!kept.empty()) {
            s.returns = {k_[kept.front()].a, k_[kept.back()].b};
            // (Only what was kept: a macro among them is no part of the type.)
            size_t a = 0;
            SigWords words;
            while (a < kept.size()) {
                size_t b = a + 1;
                while (b < kept.size() && kept[b] == kept[b - 1] + 1) ++b;
                canon(kept[a], kept[b - 1] + 1, kNone, names, parts, &words);
                a = b;
            }
            s.returns_words = std::move(words);
        }

        // What follows the parameters.
        Names all = names;
        for (size_t n = 0; n < s.params.size(); ++n)
            if (!s.params[n].called.empty()) all[s.params[n].called] = "#" + std::to_string(n);
        size_t n = shut + 1;
        s.tail = k_[shut].b;
        size_t q0 = kNone, q1 = 0;
        bool finished = false, other = false;
        while (n < end && !finished) {
            if (is(n, "const") || is(n, "volatile") || is(n, "&") || is(n, "&&")) {
                if (q0 == kNone) q0 = n;
                s.quals_text += (s.quals_text.empty() ? "" : " ") + std::string(w(n));
                q1 = ++n;
            } else if (is(n, "noexcept") || is(n, "throw")) {
                const size_t from = n++;
                if (is(n, "(")) {
                    const size_t to = past(n);
                    if (to == kNone) return end;
                    SigWords arg;
                    loose(n + 1, to - 1, all, parts, &arg);
                    if (is(from, "throw")) s.noexcept_words = arg.empty() ? SigWords{"noexcept"} : SigWords{};
                    else if (arg == SigWords{"true"}) s.noexcept_words = {"noexcept"};
                    else if (arg != SigWords{"false"}) s.noexcept_words = std::move(arg), s.noexcept_words.insert(s.noexcept_words.begin(), "noexcept(");
                    n = to;
                } else {
                    s.noexcept_words = {"noexcept"};
                }
                s.noexcept_at = range(from, n);
            } else if (is(n, "[") && is(n + 1, "[") && past(n) != kNone) {
                n = past(n);
            } else if (is(n, "->")) {
                const size_t from = ++n;
                while (n < end && !is(n, "{") && !is(n, ";") && !is(n, "=") && !is(n, ":") && !is(n, "requires") && !is(n, "override") && !is(n, "final") && !is(n, "try") && !(n > from && contract(n))) {
                    if (is(n, "<")) {
                        const size_t gt = angle(n, end);
                        n = gt == kNone ? n + 1 : gt + 1;
                    } else {
                        n = (is(n, "(") || is(n, "[")) && past(n) != kNone ? past(n) : n + 1;
                    }
                }
                if (n == from) return statement_end(n, end);
                s.trailing = range(from, n);
                s.returns_words.clear();
                canon(from, n, kNone, all, parts, &s.returns_words);
            } else if (is(n, "requires")) {
                const size_t to = constraint(n, end);
                if (to == kNone) return statement_end(n, end);
                s.needs = range(n, to);
                loose(n + 1, to, all, parts, &s.needs_words);
                n = to;
            } else if (is(n, "override") || is(n, "final")) {
                other = true;
                ++n;
                continue;
            } else if (word_at(n) && is(n + 1, "(") && (one_of(w(n), kAfter) || capitals(w(n)) || w(n).starts_with("__")) && past(n + 1) != kNone) {
                n = past(n + 1);  // (__must_hold(x): Linux's kernel writes its macros so)
                continue;
            } else if (contract(n)) {  // (C++26's; each is the declaration's own, never carried to a definition)
                other = true;
                ++n;
                while (is(n, "[")) n = past(n);
                n = past(n);
                continue;
            } else if (named(n) && capitals(w(n))) {
                ++n;
                continue;
            } else {
                finished = true;
                break;
            }
            if (!other) s.tail = k_[n - 1].b;
        }
        if (q0 != kNone) s.quals = range(q0, q1);
        if (!finished) return end;
        size_t to = n;
        if (is(n, ";")) {
            to = n + 1;
        } else if (is(n, ",")) {  // (int f(), g();)
            to = statement_end(n, end);
        } else if (is(n, "=") && (is(n + 1, "default") || is(n + 1, "delete") || is(n + 1, "0"))) {
            const bool made = is(n + 1, "default");
            to = statement_end(n, end);
            s.defined = made && qualified;
            s.no_other = !s.defined;
        } else if (is(n, "{") || is(n, ":") || is(n, "try")) {
            const size_t from = n;
            if (is(n, "try")) ++n;
            if (is(n, ":")) {
                ++n;
                for (;;) {
                    Id base;
                    if (!id(n, end, &base)) return statement_end(n, end);
                    n = base.to;
                    if (!is(n, "(") && !is(n, "{")) return statement_end(n, end);
                    n = past(n);
                    if (n == kNone) return end;
                    if (is(n, "...")) ++n;
                    if (!is(n, ",")) break;
                    ++n;
                }
            }
            if (!is(n, "{")) return statement_end(n, end);
            s.brace = k_[n].a;
            to = past(n);
            if (to == kNone) return end;
            while (is(to, "catch") && is(to + 1, "(") && past(to + 1) != kNone && is(past(to + 1), "{") && past(past(to + 1)) != kNone) to = past(past(to + 1));
            s.defined = true;
            s.body = range(from, to);
        } else {
            return statement_end(n, end);
        }
        s.in_class = !in.cls.empty();
        if (s.in_class && s.defined) s.no_other = true;
        s.own = in.nameless || (is_static && !member && !qualified) || (s.name == "main" && s.scope.empty());
        s.all = range(begin, to);
        out_.sigs.push_back(std::move(s));
        return to;
    }

    // Whether a contract of the function begins at n: pre(x > 0), post [[attributes]] (r: r != 0).
    bool contract(size_t n) const {
        if (!is(n, "pre") && !is(n, "post")) return false;
        for (++n; is(n, "[") && is(n + 1, "[") && past(n) != kNone;) n = past(n);
        return is(n, "(") && past(n) != kNone;
    }

    // An expression's words (a noexcept's, a constraint's).
    void loose(size_t i, size_t j, const Names& names, const std::vector<std::string>& scope, SigWords* out) const {
        while (i < j) {
            if (Id at; (named(i) || is(i, "::")) && id(i, j, &at)) {
                id_words(at, names, scope, out);
                i = at.to;
            } else {
                out->emplace_back(w(i++));
            }
        }
    }

    std::string_view t_;
    SigFile& out_;
    std::vector<Tok> k_;
    std::vector<size_t> pair_;
};

constexpr std::string_view kHeaderEnds[] = {".h", ".hpp", ".hh", ".hxx", ".h++", ".inl", ".ipp", ".tpp", ".tcc", ".cuh"};
constexpr std::string_view kSourceEnds[] = {".cpp", ".cc", ".cxx", ".c", ".c++", ".cu", ".hip", ".m", ".mm", ".cppm", ".ixx", ".mpp", ".cxxm", ".ccm", ".ino"};

std::string_view ending(std::string_view path) {
    const size_t slash = path.rfind('/'), dot = path.rfind('.');
    return dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash) ? std::string_view() : path.substr(dot);
}

}  // namespace

SigFile sig_read(std::string_view text) {
    SigFile out;
    Reader(text, out).run();
    return out;
}

std::vector<SigToken> sig_tokens(std::string_view text, SigRange in) {
    Lexer lex(text, in.a, in.b);
    lex.run();
    return std::move(lex.toks);
}

bool sig_keyword(std::string_view word) { return one_of(word, kNotNames); }

std::string sig_line(std::string_view text, const Signature& s) {
    std::string out;
    u64 last = 0;
    for (const SigToken& t : sig_tokens(text, {s.decl_at, s.tail})) {
        if (!out.empty() && t.a > last) out += ' ';
        out += text.substr(t.a, t.b - t.a);
        last = t.b;
    }
    return out;
}

size_t sig_at(const SigFile& f, std::string_view text, u64 off) {
    size_t best = ~size_t{0};
    for (size_t i = 0; i < f.sigs.size(); ++i) {
        const SigRange& r = f.sigs[i].all;
        if (off < r.a || off > r.b) continue;
        if (best == ~size_t{0} || r.b - r.a < f.sigs[best].all.b - f.sigs[best].all.a) best = i;
    }
    if (best != ~size_t{0} || off > text.size()) return best;
    // Beside it on its line: in its indent, or after its end.
    const size_t nl = off ? text.rfind('\n', off - 1) : std::string_view::npos, next = text.find('\n', off);
    const u64 from = nl == std::string_view::npos ? 0 : nl + 1, to = next == std::string_view::npos ? text.size() : next;
    u64 near = ~u64{0};
    for (size_t i = 0; i < f.sigs.size(); ++i) {
        const SigRange& r = f.sigs[i].all;
        const u64 gap = r.a > off && r.a < to ? r.a - off : r.b < off && r.b >= from ? off - r.b : ~u64{0};
        if (gap < near) near = gap, best = i;
    }
    return best;
}

std::span<const std::string_view> c_header_endings() { return kHeaderEnds; }
std::span<const std::string_view> c_source_endings() { return kSourceEnds; }
bool sig_header(std::string_view path) { return one_of(ending(path), kHeaderEnds); }
bool sig_file(std::string_view path) { return sig_header(path) || one_of(ending(path), kSourceEnds); }

}  // namespace blit
