#include "postfix.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_set>

#include "codetext.hpp"

namespace blit {

namespace {

// ---------------------------------------------------------------- the templates

struct Row {
    const char* langs;
    const char* name;
    PostfixTemplate::Takes takes;
    const char* body;
    const char* desc;
    const char* also = "";
};

constexpr auto kValue = PostfixTemplate::kValue;
constexpr auto kStatement = PostfixTemplate::kStatement;
constexpr auto kWhole = PostfixTemplate::kWhole;

constexpr const char* kC = " c cpp cuda hip ";
constexpr const char* kCpp = " cpp cuda hip ";
constexpr const char* kScript = " javascript typescript tsx ";
constexpr const char* kBraces = " c cpp cuda hip javascript typescript tsx ";
constexpr const char* kTyped = " typescript tsx ";
constexpr const char* kRust = " rust ";
constexpr const char* kPython = " python ";

constexpr Row kTemplates[] = {
    {kBraces, "if", kStatement, "if ($EXPR) {\n\t$0\n}", "if (expr) {}"},
    {kBraces, "ifn", kStatement, "if (!$OPERAND) {\n\t$0\n}", "if (!expr) {}"},
    {kCpp, "for", kStatement, "for (const auto& ${1:x} : $EXPR) {\n\t$0\n}", "for (const auto& x : expr) {}"},
    {kC, "fori", kStatement, "for (size_t ${1:i} = 0; ${1:i} < $OPERAND; ++${1:i}) {\n\t$0\n}", "for (size_t i = 0; i < expr; ++i) {}"},
    {kScript, "for", kStatement, "for (const ${1:x} of $EXPR) {\n\t$0\n}", "for (const x of expr) {}"},
    {kScript, "fori", kStatement, "for (let ${1:i} = 0; ${1:i} < $OPERAND; ++${1:i}) {\n\t$0\n}", "for (let i = 0; i < expr; ++i) {}"},
    {kBraces, "while", kStatement, "while ($EXPR) {\n\t$0\n}", "while (expr) {}"},
    {kBraces, "switch", kStatement, "switch ($EXPR) {\n\tcase ${1:value}:\n\t\t$0\n\t\tbreak;\n}", "switch (expr) {}"},
    {kBraces, "ret", kStatement, "return $EXPR;$0", "return expr;"},
    {kCpp, "var", kStatement, "auto ${1:x} = $EXPR;$0", "auto x = expr;"},
    {kScript, "const", kStatement, "const ${1:x} = $EXPR;$0", "const x = expr;"},
    {kScript, "let", kStatement, "let ${1:x} = $EXPR;$0", "let x = expr;"},
    {" cpp cuda hip javascript typescript tsx ", "throw", kStatement, "throw $EXPR;$0", "throw expr;"},
    {kC, "assert", kStatement, "assert($EXPR);$0", "assert(expr);"},
    {kCpp, "print", kStatement, "std::println(\"{}\", $EXPR);$0", "std::println(\"{}\", expr);"},
    {kScript, "log", kStatement, "console.log($EXPR);$0", "console.log(expr);"},
    {kBraces, "not", kValue, "!$OPERAND$0", "!expr"},
    {" c cpp cuda hip rust ", "deref", kValue, "*$OPERAND$0", "*expr"},
    {kC, "ref", kValue, "&$OPERAND$0", "&expr"},
    {kCpp, "move", kValue, "std::move($EXPR)$0", "std::move(expr)"},
    {kCpp, "cast", kValue, "static_cast<${1:T}>($EXPR)$0", "static_cast<T>(expr)"},
    {kScript, "await", kValue, "await $OPERAND$0", "await expr"},
    {kTyped, "cast", kValue, "($OPERAND as ${1:T})$0", "(expr as T)"},

    {kRust, "if", kWhole, "if $EXPR {\n\t$0\n}", "if expr {}"},
    {kRust, "ifn", kWhole, "if !$OPERAND {\n\t$0\n}", "if !expr {}"},
    {kRust, "match", kWhole, "match $EXPR {\n\t${1:_} => $0,\n}", "match expr {}"},
    {kRust, "for", kStatement, "for ${1:x} in $EXPR {\n\t$0\n}", "for x in expr {}"},
    {kRust, "while", kStatement, "while $EXPR {\n\t$0\n}", "while expr {}"},
    {kRust, "ret", kStatement, "return $EXPR;$0", "return expr;", " return "},
    {kRust, "let", kStatement, "let ${1:x} = $EXPR;$0", "let x = expr;"},
    {kRust, "letm", kStatement, "let mut ${1:x} = $EXPR;$0", "let mut x = expr;"},
    {kRust, "not", kValue, "!$OPERAND$0", "!expr"},
    {kRust, "ref", kValue, "&$OPERAND$0", "&expr"},
    {kRust, "refm", kValue, "&mut $OPERAND$0", "&mut expr"},
    {kRust, "some", kValue, "Some($EXPR)$0", "Some(expr)"},
    {kRust, "ok", kValue, "Ok($EXPR)$0", "Ok(expr)"},
    {kRust, "err", kValue, "Err($EXPR)$0", "Err(expr)"},
    {kRust, "box", kValue, "Box::new($EXPR)$0", "Box::new(expr)"},
    {kRust, "dbg", kValue, "dbg!($EXPR)$0", "dbg!(expr)"},

    {kPython, "if", kStatement, "if $EXPR:\n\t$0", "if expr:"},
    {kPython, "ifn", kStatement, "if not $OPERAND:\n\t$0", "if not expr:"},
    {kPython, "for", kStatement, "for ${1:x} in $EXPR:\n\t$0", "for x in expr:"},
    {kPython, "fori", kStatement, "for ${1:i}, ${2:x} in enumerate($EXPR):\n\t$0", "for i, x in enumerate(expr):"},
    {kPython, "while", kStatement, "while $EXPR:\n\t$0", "while expr:"},
    {kPython, "with", kStatement, "with $EXPR as ${1:f}:\n\t$0", "with expr as f:"},
    {kPython, "match", kStatement, "match $EXPR:\n\tcase ${1:_}:\n\t\t$0", "match expr:"},
    {kPython, "ret", kStatement, "return $EXPR$0", "return expr"},
    {kPython, "var", kStatement, "${1:x} = $EXPR$0", "x = expr"},
    {kPython, "raise", kStatement, "raise $EXPR$0", "raise expr"},
    {kPython, "assert", kStatement, "assert $EXPR$0", "assert expr"},
    {kPython, "print", kStatement, "print($EXPR)$0", "print(expr)"},
    {kPython, "not", kValue, "not $OPERAND$0", "not expr"},
    {kPython, "len", kValue, "len($EXPR)$0", "len(expr)"},
    {kPython, "await", kValue, "await $OPERAND$0", "await expr"},

    {" c cpp cuda hip javascript typescript tsx rust python ", "par", kValue, "($EXPR)$0", "(expr)"},
};

// ---------------------------------------------------------------- the expression

// What the reader below has to know of a language, beside its CodeStyle.
struct Lang {
    const char* langs = "";
    // Words that are no value: none is called, indexed or an operand.
    const char* reserved = "";
    const char* ops = "";       // those that join or start operands ("not a", "a as T")
    const char* prefixes = "";  // those of `ops` that go with the call after them: "await f()", "new T()"
    const char* labels = "";    // what starts a line whose ":" a statement may follow
    bool lines = false;         // a line's end ends a statement (outside brackets)
    bool question = false;      // a ? after a value belongs to it (Rust's)
    bool bang = false;          // and a ! (TypeScript's)
    bool macros = false;        // name!( ) is a call, and |a| starts a closure (Rust's)
};

constexpr Lang kLangs[] = {
    {.langs = " c cpp cuda hip metal objc ",
     .reserved = " return if else for while do switch case default break continue goto throw catch try using namespace template typename class struct union enum "
                 "co_return co_yield const constexpr static auto void delete new sizeof co_await not and or typedef public private protected operator ",
     .ops = " not and or sizeof co_await new delete ",
     .prefixes = " new co_await sizeof ",
     .labels = " case default public private protected "},
    {.langs = " javascript typescript tsx ",
     .reserved = " return if else for while do switch case default break continue throw catch try finally function class const let var import export extends "
                 "enum interface yield of await new typeof void delete in instanceof as satisfies ",
     .ops = " await new typeof void delete in instanceof as satisfies ",
     .prefixes = " await new ",
     .labels = " case default ",
     .bang = true},
    {.langs = " rust ",
     .reserved = " return if else for while loop match let fn mod use pub impl trait struct enum type const static where move unsafe break continue mut ref in as ",
     .ops = " as mut ",
     .question = true,
     .macros = true},
    {.langs = " python ",
     .reserved = " return if elif else for while with try except finally def class import from raise assert del global nonlocal pass break continue yield async lambda "
                 "await not and or in is as ",
     .ops = " not and or in is if else await ",
     .prefixes = " await ",
     .labels = " if elif else for while with try except finally case class def ",
     .lines = true},
};

constexpr int kNone = -1;

struct Tok {
    CodeToken::Kind kind;
    u64 s, e;
    bool nl = false;  // a line's end between it and the one before
};

struct Reader {
    std::string_view t;
    const CodeStyle& st;
    Lang lang;
    std::vector<Tok> toks;
    std::vector<int> open;  // for a closing bracket: where it was opened
    int lo = 0;             // the first token inside the brackets the end is in
    char inside = 0;        // those brackets (0: none)

    Reader(std::string_view text, std::string_view name, const CodeStyle& style) : t(text), st(style) {
        const auto l = std::ranges::find_if(kLangs, [&](const Lang& x) { return word_in(name, x.langs); });
        if (l != std::end(kLangs)) {
            lang = *l;
        } else {  // (one with no row: by its blocks and comments)
            lang.reserved = " return if else for while do switch case let var const func fn def end then and or not in is as new await ";
            lang.ops = " and or not in is as new await ";
            lang.lines = std::string_view(style.block_open) != "{";
        }
    }

    std::string_view text(int i) const { return t.substr(toks[static_cast<size_t>(i)].s, toks[static_cast<size_t>(i)].e - toks[static_cast<size_t>(i)].s); }
    const Tok& tok(int i) const { return toks[static_cast<size_t>(i)]; }
    char sign(int i) const { return i >= 0 && tok(i).kind == CodeToken::kSign ? t[tok(i).s] : '\0'; }
    bool word(int i) const { return i >= 0 && tok(i).kind == CodeToken::kWord; }
    bool word_of(int i, const char* list) const { return word(i) && word_in(text(i), list); }
    bool number(int i) const { return word(i) && std::isdigit(static_cast<unsigned char>(t[tok(i).s])); }
    bool name(int i) const { return word(i) && !word_in(text(i), lang.reserved); }
    bool touch(int i) const { return i > lo && tok(i - 1).e == tok(i).s; }  // (nothing between it and the one before)
    // Whether the token before i can be of the same statement as i is.
    bool joined(int i) const { return i > lo && !(tok(i).nl && lang.lines && !(inside == '(' || inside == '[' || inside == '{')); }

    // The text's tokens, comments and the preprocessor's lines left out; the
    // last is the dot. False if the dot is no sign of its own (in a comment,
    // a string, a preprocessor's line), or a comment comes right before it.
    bool read() {
        const u64 dot = t.size() - 1;
        bool nl = true, start = true, directive = false, comment = false, found = false;
        std::vector<int> stack;
        for (CodeLexer lex(t, st);;) {
            const CodeToken c = lex.next();
            if (c.kind == CodeToken::kEnd) break;
            if (c.kind == CodeToken::kNewline) {
                nl = start = true;
                directive = false;
                continue;
            }
            if (c.kind == CodeToken::kLineComment || c.kind == CodeToken::kComment) {
                comment = true;
                continue;
            }
            if (c.blank()) continue;
            if (start && st.directive && t[c.s] == st.directive) directive = true;
            start = false;
            if (directive) continue;
            if (c.kind == CodeToken::kSign && c.s == dot) {
                found = !comment && !toks.empty();
                toks.push_back({c.kind, c.s, c.e, nl});
                break;
            }
            const int at = static_cast<int>(toks.size());
            toks.push_back({c.kind, c.s, c.e, nl});
            open.push_back(kNone);
            nl = comment = false;
            if (c.kind != CodeToken::kSign) continue;
            const char ch = t[c.s];
            if (ch == '(' || ch == '[' || ch == '{') {
                stack.push_back(at);
            } else if (ch == ')' || ch == ']' || ch == '}') {
                const char want = ch == ')' ? '(' : ch == ']' ? '[' : '{';
                size_t k = stack.size();
                while (k > 0 && sign(stack[k - 1]) != want) --k;
                if (k == 0) continue;  // (closes nothing)
                open.back() = stack[k - 1];
                stack.resize(k - 1);
            }
        }
        if (!found) return false;
        open.push_back(kNone);
        if (!stack.empty()) lo = stack.back() + 1, inside = sign(stack.back());
        return joined(static_cast<int>(toks.size()) - 1);
    }

    // A > that closes a list of types (`max<int>(a)`): the token before its <.
    int before_angle(int i) const {
        if (!st.angles || sign(i) != '>' || sign(i - 1) == '-' || sign(i - 1) == '=') return kNone;
        int depth = 0;
        for (int k = i; k > lo && i - k < 200; --k) {
            const char c = sign(k);
            if (c == ')' || c == ']') {
                if (open[static_cast<size_t>(k)] < lo) return kNone;
                k = open[static_cast<size_t>(k)];
            } else if (c == '>') {
                ++depth;
            } else if (c == ';' || c == '{' || c == '}') {
                return kNone;
            } else if (c == '<' && --depth == 0) {
                if (!touch(k)) return kNone;
                if (sign(k - 1) == ':' && sign(k - 2) == ':') return name(k - 3) && k - 3 >= lo ? k - 3 : kNone;  // (Rust's f::<T>)
                return name(k - 1) ? k - 1 : kNone;
            }
        }
        return kNone;
    }

    // Whether a closing bracket ends the brackets of an `if (...)`, which are no value.
    bool control(int i) const {
        const int j = sign(i) == ')' ? open[static_cast<size_t>(i)] : kNone;
        return j > lo && word_of(j - 1, st.controls);
    }
    bool ends_value(int i) const {
        if (i < lo) return false;
        if (word(i)) return name(i) || (i > lo && sign(i - 1) == '.');
        const char c = sign(i);
        return tok(i).kind == CodeToken::kString || c == ']' || (c == ')' && !control(i)) || (c == '?' && lang.question) || (c == '!' && lang.bang && touch(i) && ends_value(i - 1));
    }

    // Where the value that ends at token i starts: a name, a string or
    // brackets, and before it all it is a member, a call or an element of.
    int value(int i) const {
        while (true) {
            if (i < lo) return kNone;
            const char c = sign(i);
            if (c == ')' || c == ']' || c == '}') {
                const int j = open[static_cast<size_t>(i)], p = j - 1;
                if (j < lo) return kNone;
                if (c == '}') {  // (T{1, 2}: only right after its type)
                    if (!touch(j)) return kNone;
                    if (const int a = before_angle(p); a != kNone) i = a;
                    else if (name(p)) i = p;
                    else return kNone;
                    continue;
                }
                if (!joined(j)) return j;
                if (const int a = touch(j) ? before_angle(p) : kNone; a != kNone) i = a;
                else if (ends_value(p)) i = p;
                else if (lang.macros && sign(p) == '!' && touch(p) && name(p - 1)) i = p - 1;
                else if (sign(p) == '.' && sign(p - 1) == '?' && p - 2 >= lo) i = p - 2;  // (a?.[0], a?.(b))
                else return j;
                continue;
            }
            if ((c == '?' && lang.question) || (c == '!' && lang.bang && touch(i))) {
                --i;
                continue;
            }
            if (tok(i).kind == CodeToken::kString) return i;
            if (!word(i)) return kNone;
            if (joined(i) && sign(i - 1) == '.') {
                int p = i - 1;
                if (sign(p - 1) == '.') return i;  // (a range's end)
                if (sign(p - 1) == '?' && !lang.question) --p;
                if (!joined(p)) return kNone;
                i = p - 1;
                continue;
            }
            if (i - 2 > lo && sign(i - 1) == '>' && sign(i - 2) == '-' && touch(i - 1)) {
                i -= 3;
                continue;
            }
            if (i - 2 >= lo && sign(i - 1) == ':' && sign(i - 2) == ':') {
                const int q = i - 3;
                if (q >= lo && touch(i - 2)) {
                    if (name(q)) {
                        i = q;
                        continue;
                    }
                    if (const int a = before_angle(q); a != kNone) {
                        i = a;
                        continue;
                    }
                }
                return i - 2;  // (::name)
            }
            return name(i) ? i : kNone;
        }
    }
    int with_prefixes(int s) const {
        while (s != kNone && joined(s) && word_of(s - 1, lang.prefixes)) --s;
        return s;
    }

    // What ends the statement or the list the expression is in, right before
    // token b: whether a statement can start at b.
    bool statement_at(int b) const {
        if (b <= lo) return inside == 0 || (inside == '{' && !lang.lines);
        if (inside != 0 && (inside != '{' || lang.lines)) return false;
        const int p = b - 1;
        const char c = sign(p);
        if (!joined(b) || c == ';' || control(p) || word_of(p, " else do ")) return true;
        if (c == '}') return tok(b).nl;
        if (c == ':') return word_of(segment(p), lang.labels);
        return tok(b).nl && (ends_value(p) || (c == '>' && before_angle(p) != kNone));
    }
    // The first token of the statement that token i is in.
    int segment(int i) const {
        while (i > lo) {
            if (!joined(i)) return i;
            const char c = sign(i - 1);
            if (c == ';' || c == '{' || (c == '}' && tok(i).nl)) return i;
            const int j = c == ')' || c == ']' || c == '}' ? open[static_cast<size_t>(i - 1)] : kNone;
            i = j >= lo ? j : i - 1;
        }
        return lo;
    }

    // The whole expression whose last operand starts at s: back over the
    // operators and the operands before it, to an assignment, a comma, an
    // open bracket or the start of the statement.
    int whole(int s) const {
        static constexpr std::string_view kOps = "+-*/%&|^~!<>=?:@.";
        int b = s;
        while (b != kNone && joined(b)) {
            const int p = b - 1;
            int r = b;
            if (word_of(p, lang.ops)) {
                // (one that joins two, with nothing before it, is a statement's: Python's "if a")
                if (!word_in(text(p), " not await new typeof void delete sizeof co_await mut ") && !(joined(p) && (ends_value(p - 1) || word_of(p - 1, " not ")))) break;
                r = p;
            } else if (const char c = sign(p); c && kOps.find(c) != std::string_view::npos && !(c == '>' && tok(b).nl && before_angle(p) != kNone)) {
                r = p;
                while (r > lo && touch(r) && sign(r - 1) && kOps.find(sign(r - 1)) != std::string_view::npos) --r;
                if (sign(r) == '?' && lang.question) ++r;  // (a value's own: a? + b)
                if (r > p) break;
                const int from = after_assignment(r, p);
                if (from != kNone) return from;
                if (c == ':' && r == p && !ternary(p)) break;
                if (lang.macros && c == '|' && closure(r, p)) break;
            } else {
                break;
            }
            b = r;
            if (!joined(b) || !ends_value(b - 1)) continue;
            // (`}` or a control's brackets before: the operator is a prefix's, and starts the statement)
            b = with_prefixes(value(b - 1));
        }
        return b;
    }
    // Of the operator in tokens [r, p]: where what is after its assignment or
    // its arrow starts; none, if it has neither.
    int after_assignment(int r, int p) const {
        const std::string_view op = t.substr(tok(r).s, tok(p).e - tok(r).s);
        for (size_t i = 0; i < op.size();) {
            const std::string_view rest = op.substr(i);
            size_t skip = 0;
            for (const std::string_view same : {"..=", "===", "!==", "<=>", "==", "!=", "<=", ">="})
                if (rest.starts_with(same)) {
                    skip = same.size();
                    break;
                }
            if (rest.starts_with("<<=") || rest.starts_with(">>=")) return r + static_cast<int>(i) + 3;
            if (rest.starts_with("=>")) return r + static_cast<int>(i) + 2;
            if (!skip && rest[0] == '=') return r + static_cast<int>(i) + 1;
            i += skip ? skip : 1;
        }
        return kNone;
    }
    // Whether the | in tokens [r, p] end a closure's parameters.
    bool closure(int r, int p) const {
        if (p > r) return !(joined(r) && ends_value(r - 1));
        for (int i = p - 1; i >= lo && sign(i) != ';'; --i) {
            if (sign(i) == '|') return !(joined(i) && ends_value(i - 1));
            if (const int j = open[static_cast<size_t>(i)]; j >= lo) i = j;
        }
        return false;
    }
    bool ternary(int colon) const {
        for (int i = colon - 1; i >= lo && sign(i) != ';' && sign(i) != ','; --i) {
            if (sign(i) == '?' && sign(i + 1) != '.') return true;
            if (const int j = open[static_cast<size_t>(i)]; j >= lo) i = j;
        }
        return false;
    }
};

// ---------------------------------------------------------------- the snippet

// An expression as it goes in a snippet: its lines after the first without
// the blanks its own line starts with (they are put back with the rest of
// the snippet's), and what a snippet reads as its own escaped. False if it
// can't be put back as it was: a string over lines that would move.
bool escaped(const Reader& r, int a, int b, std::string* out) {
    const std::string_view t = r.t;
    const u64 s = r.tok(a).s, e = r.tok(b).e;
    for (int i = a; i <= b; ++i)
        if (r.tok(i).kind == CodeToken::kString && r.text(i).find('\t') != std::string_view::npos) return false;  // (a tab in a snippet is a level of indentation)
    const size_t nl = s == 0 ? std::string_view::npos : t.rfind('\n', s - 1);
    const u64 line = nl == std::string_view::npos ? 0 : nl + 1;
    u64 end = line;
    while (end < s && (t[end] == ' ' || t[end] == '\t')) ++end;
    const std::string_view lead = t.substr(line, end - line);
    int in = a;
    for (u64 i = s; i < e; ++i) {
        const char c = t[i];
        if (c == '\\' || c == '$' || c == '}') *out += '\\';
        *out += c;
        if (c != '\n' || lead.empty()) continue;
        while (in < b && r.tok(in).e <= i) ++in;
        const bool string = r.tok(in).kind == CodeToken::kString && r.tok(in).s <= i;
        const std::string_view rest = t.substr(i + 1, e - i - 1);
        if (rest.starts_with(lead) && !(string && rest.substr(lead.size()).starts_with('\n'))) i += lead.size();
        else if (string && !rest.starts_with('\n')) return false;
        else if (!string)
            while (i + 1 < e && (t[i + 1] == ' ' || t[i + 1] == '\t')) ++i;
    }
    return true;
}

// The brackets round all of [a, b] taken off, where what is in them stands without.
void unwrap(const Reader& r, int* a, int* b) {
    while (r.sign(*a) == '(' && r.open[static_cast<size_t>(*b)] == *a && *b - *a > 1) {
        for (int i = *a + 1; i <= *b; ++i) {
            if (r.lang.lines && r.tok(i).nl) return;  // (lines the brackets hold together)
            const char c = r.sign(i);
            if (c == ',' || c == ';' || c == '{' || (c == '=' && r.sign(i - 1) == ':') || r.word_of(i, " for yield lambda ")) return;
            // (what is in brackets of its own may have commas)
            if (c == '(' || c == '[') {
                int k = i + 1;
                while (k < *b && r.open[static_cast<size_t>(k)] != i) ++k;
                i = k;
            }
        }
        ++*a, --*b;
    }
}

std::string filled(std::string_view body, std::string_view expr, std::string_view operand) {
    std::string out;
    for (size_t i = 0; i < body.size();) {
        if (body[i] == '\\' && i + 1 < body.size()) {
            out += body.substr(i, 2);
            i += 2;
            continue;
        }
        bool done = false;
        for (const auto& [name, value] : {std::pair{std::string_view("EXPR"), expr}, {std::string_view("OPERAND"), operand}}) {
            const bool braces = body.substr(i).starts_with("${");
            const std::string_view rest = body.substr(std::min(body.size(), i + (braces ? 2 : 1)));
            if (body[i] != '$' || !rest.starts_with(name)) continue;
            const char after = rest.size() > name.size() ? rest[name.size()] : '\0';
            if (braces ? after != '}' : std::isalnum(static_cast<unsigned char>(after)) || after == '_') continue;
            out += value;
            i += (braces ? 3 : 1) + name.size();
            done = true;
            break;
        }
        if (!done) out += body[i++];
    }
    return out;
}

}  // namespace

std::vector<PostfixOffer> postfix_offers(std::string_view text, std::string_view lang, std::span<const PostfixTemplate> own) {
    std::vector<PostfixOffer> out;
    if (!text.ends_with('.')) return out;
    std::vector<PostfixTemplate> all;
    for (const PostfixTemplate& p : own)
        if (p.langs.empty() || word_in(lang, p.langs.c_str())) all.push_back(p);
    for (const Row& row : kTemplates)
        if (word_in(lang, row.langs) && std::ranges::find(all, row.name, &PostfixTemplate::name) == all.end())
            all.push_back({row.name, row.langs, row.body, row.desc, row.takes, row.also});
    if (all.empty()) return out;

    Reader r(text, lang, code_style(lang));
    if (!r.read()) return out;
    const int last = static_cast<int>(r.toks.size()) - 2;
    if (r.number(last) && r.sign(last - 1) != '.') return out;  // (3.f)
    const int bare = r.value(last), value = r.with_prefixes(bare);
    if (value == kNone) return out;
    const int whole = r.whole(value);

    // (The expression, the ways the templates have it: found once each.)
    struct Taken {
        bool ok = false;
        std::string expr, operand;
    };
    auto take = [&](int from, bool compound) {
        Taken k;
        int a = from, b = last;
        unwrap(r, &a, &b);
        k.ok = escaped(r, a, b, &k.expr) && escaped(r, from, last, &k.operand);
        if (compound) k.operand = "(" + k.operand + ")";
        return k;
    };
    const Taken small = take(value, value != bare);
    const Taken large = whole == kNone ? Taken{} : take(whole, whole != bare);
    const bool statement = whole != kNone && r.statement_at(whole);
    std::unordered_set<std::string_view> members;  // (names that come after a dot elsewhere)
    for (int i = 0; i < last; ++i)
        if (r.sign(i) == '.' && r.word(i + 1)) members.insert(r.text(i + 1));
    for (const PostfixTemplate& p : all) {
        const bool is_value = p.takes == PostfixTemplate::kValue;
        const Taken& k = is_value ? small : large;
        if (!k.ok || (p.takes == PostfixTemplate::kStatement && !statement)) continue;
        out.push_back({p.name, filled(p.body, k.expr, k.operand), p.desc, p.also, r.tok(is_value ? value : whole).s, p.takes == PostfixTemplate::kStatement,
                       members.contains(p.name)});
    }
    return out;
}

bool postfix_same(std::string_view name, std::string_view also, std::string_view label, u8 kind) {
    constexpr u8 kSnippet = 15;
    while (label.starts_with(' ')) label.remove_prefix(1);
    label = label.substr(0, label.find_first_of(" (!{"));
    return kind == kSnippet && !label.empty() && (label == name || word_in(label, std::string(also).c_str()));
}

}  // namespace blit
