#include "vim.hpp"
#include "strutil.hpp"
#include "paste.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <type_traits>

#include "casemap.hpp"
#include "keymap.hpp"
#include "fuzzy.hpp"
#include "threads.hpp"
#include "calc.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr u64 kNone = ~0ull;
constexpr u32 kG = 0x10000;  // a key that came after "g": g + e is kG | 'e'
constexpr u32 kLB = 0x20000, kRB = 0x40000;  // and after "[" or "]"
constexpr u32 kZ = 0x80000;                  // and after "z"
constexpr u32 kEndCol = 0x7FFFFFFF;  // the column wanted after "$": the end of whatever line
constexpr char kOpComment = 1;       // the operator "gc" (no key of its own)
constexpr char kOpFormat = 2;        // the operator "gq": the language server formats the lines (asked of the application)
constexpr char kOpSurround = 3;      // "ys": what it goes over gets a pair of characters around it (typed next)
constexpr char kOpSurroundLines = 4; // "yS": the same, the text on lines of its own between them, a level in
constexpr char kOpExchange = 5;      // "cx": the first time marks the text, the second swaps the two
constexpr char kOpPlace = 6;         // "zq": a cursor at each place a motion goes to, again and again
constexpr char kOpFold = 7;          // "zf": the lines it goes over folded (a fold of one's own, Vim's manual one)
constexpr u32 kBack = 8;             // the Backspace key, as a motion

std::string_view trimmed(std::string_view s) { return str_trim(s, " \t"); }

// Bytes of the document by offset, read a window at a time.
struct Peek {
    const Buffer& b;
    u64 base = 0, len = 0;
    char win[512];
    explicit Peek(const Buffer& buf) : b(buf) {}
    u8 at(u64 off) {
        if (off < base || off >= base + len) {
            base = off >= 128 ? off - 128 : 0;
            len = b.read(base, win, sizeof win);
        }
        return off - base < len ? static_cast<u8>(win[off - base]) : 0;
    }
};

// 0 white space, 1 punctuation, 2 a word's characters. For W, B and E
// everything that is not white space is a word.
int kind_of(u8 c, bool big) {
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == 0) return 0;
    if (big) return 2;
    return std::isalnum(c) || c == '_' || c >= 0x80 ? 2 : 1;
}

// The same for the character at `at` (or the one a byte in the middle of
// a character is in), by its code point: past ASCII as Vim's utf_class()
// has it (word_class), so an em dash or a curly quote is punctuation, an
// emoji a word of its own, and a run of CJK ideographs a word.
int kind_at(Peek& p, u64 at, bool big) {
    u8 c = p.at(at);
    if (c < 0x80) return kind_of(c, big);
    for (int k = 0; k < 3 && is_cont(c) && at > 0; ++k) c = p.at(--at);
    const u8 b[4] = {c, p.at(at + 1), p.at(at + 2), p.at(at + 3)};
    const u32 w = word_class(decode_utf8(b, 4).cp);
    return w == 0 ? 0 : big ? 2 : static_cast<int>(w);
}

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

// The display columns text takes from column `col` on: a tab to the next
// stop, a wide character two, a mark or what is joined to an emoji none
// (as Editor::col_between counts them in the document).
u32 columns_in(std::string_view s, u32 col, u32 tab_width) {
    const u32 from = col;
    Joiner join;
    for (size_t i = 0; i < s.size();) {
        const u8 b = static_cast<u8>(s[i]);
        if (b == '\t') {
            col = (col / std::max<u32>(1, tab_width) + 1) * std::max<u32>(1, tab_width);
            join.reset();
            ++i;
        } else if (b < 0x80) {
            ++col;
            join.reset();
            ++i;
        } else {
            const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
            col += join.width(d.cp);
            i += d.len;
        }
    }
    return col - from;
}

// White space taken off up to k in s: one fewer if a mark is on the last
// space (it stays, with its mark, a character of its own).
size_t keep_marked(std::string_view s, size_t k) {
    if (k == 0 || k >= s.size() || static_cast<u8>(s[k]) < 0x80) return k;
    const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + k, s.size() - k);
    return cp_extends(d.cp) || d.cp == 0x200D ? k - 1 : k;
}

// Where the character (a grapheme cluster, as Editor::next_char has them)
// that starts at i in a piece of text ends: "\r\n" is one, any other
// control character ends one, and nothing in ASCII goes on with one.
size_t char_end_in(std::string_view s, size_t i) {
    const u8* q = reinterpret_cast<const u8*>(s.data());
    if (i >= s.size()) return s.size();
    if (q[i] == '\r' && i + 1 < s.size() && q[i + 1] == '\n') return i + 2;
    if (q[i] < 0x20 || q[i] == 0x7F) return i + 1;
    Decoded d = decode_utf8(q + i, s.size() - i);
    Joiner join;
    join.joins(d.cp);
    for (i += d.len; i < s.size() && q[i] >= 0x80; i += d.len) {
        d = decode_utf8(q + i, s.size() - i);
        if (!join.extends(d.cp)) break;
    }
    return i;
}

// Where the last character (a grapheme cluster, as Editor has them) of a
// piece of text starts.
size_t last_char_start(std::string_view s) {
    size_t last = 0;
    Joiner join;
    for (size_t i = 0; i < s.size();) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
        const bool joined = d.cp >= 0x80 && join.extends(d.cp);  // (asked of the first one too: it is what the next goes on with)
        const bool goes_on = i > 0 && ((d.cp == '\n' && s[i - 1] == '\r') || joined);
        if (d.cp < 0x80) join.reset();
        if (!goes_on) last = i;
        i += d.len;
    }
    return last;
}

// ~ u U and g?: letters to the other case, to lower, to upper, or thirteen along the alphabet.
std::string recase(std::string text, char op) {
    size_t i = 0;
    for (; i < text.size() && (op == '?' || static_cast<u8>(text[i]) < 0x80); ++i) {  // (g? turns ASCII letters only, as in Vim)
        char& ch = text[i];
        const bool up = ch >= 'A' && ch <= 'Z', low = ch >= 'a' && ch <= 'z';
        if (op == '?') {
            if (up || low) ch = static_cast<char>((up ? 'A' : 'a') + (ch - (up ? 'A' : 'a') + 13) % 26);
        } else if (low && (op == 'U' || op == '~')) {
            ch = static_cast<char>(ch - 32);
        } else if (up && (op == 'u' || op == '~')) {
            ch = static_cast<char>(ch + 32);
        }
    }
    if (i == text.size()) return text;
    // Past ASCII, a character at a time, by Unicode's case, as Vim's
    // swapchar() has it: one that has an upper case goes up (gU, ~) and is
    // otherwise left as it is ("ǅ"), else one that has a lower case goes
    // down (gu, ~). What becomes another length is put in afresh.
    std::string out(text, 0, i);
    out.reserve(text.size());
    while (i < text.size()) {
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(text.data()) + i, text.size() - i);
        const u32 up = case_upper(d.cp);
        u32 to = up != d.cp ? (op == 'u' ? d.cp : up) : (op == 'U' ? d.cp : case_lower(d.cp));
        if (cp_extends(d.cp)) to = d.cp;  // (a mark goes with the letter it is on, and keeps its own case: U+0345)
        if (to == d.cp) out.append(text, i, d.len);
        else out += utf8_of(to);
        i += d.len;
    }
    return out;
}

// Lines as Vim counts them: the nothing after a final newline is not one.
u64 count_lines(const Editor& ed) {
    const u64 n = ed.buf.line_count(), size = ed.buf.size();
    if (n > 1 && size > 0) {
        char last = 0;
        ed.buf.read(size - 1, &last, 1);
        if (last == '\n') return n - 1;
    }
    return n;
}

u64 line_last(const Editor& ed, u64 line) {  // the last character of a line; its start if it is empty
    const u64 s = ed.buf.line_start(line), e = ed.line_end(line);
    return e > s ? ed.prev_char(e) : s;
}

// A character (a grapheme cluster) starts at `at`: not in the middle of
// one, as a mark on a space, the second half of a flag, or an emoji joined
// to the one before are. (ASCII stands alone, but for the "\n" of "\r\n".)
bool at_char(const Editor& ed, Peek& p, u64 at) {
    if (at == 0 || at >= ed.buf.size()) return true;
    const u8 b = p.at(at);
    if (b < 0x80) return b != '\n' || p.at(at - 1) != '\r';
    return ed.prev_char(ed.next_char(at)) == at;
}

// The character after the one at `at`, and where the one before `at`
// starts: a byte at a time through ASCII, where they are bytes, as Vim's
// own loops through white space went; Editor's clusters elsewhere (so that
// a mark on a space goes with it).
u64 char_after(const Editor& ed, Peek& p, u64 at) { return p.at(at) < 0x80 && p.at(at + 1) < 0x80 ? at + 1 : ed.next_char(at); }
u64 char_before(const Editor& ed, Peek& p, u64 at) { return p.at(at - 1) < 0x80 ? at - 1 : ed.prev_char(at); }

u64 first_nonblank(const Editor& ed, u64 line) {
    Peek p(ed.buf);
    u64 at = ed.buf.line_start(line);
    const u64 e = ed.line_end(line);
    while (at < e && (p.at(at) == ' ' || p.at(at) == '\t')) ++at;
    // (A mark on the last space makes it a character that is not blank: the cursor goes on to it, not into it.)
    if (at < e && p.at(at) >= 0x80) at = ed.prev_char(ed.next_char(at));
    return at;
}

// The rule for an exclusive motion that ends in the first column of a later
// line (:help exclusive): it ends at the end of the line before instead; and
// if it began at or before that line's first non-blank, it is for whole lines
// (true: those from lo's line to hi's). This is why "d}" leaves the empty line
// the paragraph ends at.
bool exclusive_trim(const Editor& ed, u64* lo, u64* hi) {
    if (*hi <= *lo || *hi >= ed.buf.size()) return false;
    const u64 end_line = ed.buf.line_of(*hi), start_line = ed.buf.line_of(*lo);
    if (end_line <= start_line || *hi != ed.buf.line_start(end_line)) return false;
    *hi = ed.line_end(end_line - 1);
    return *lo <= first_nonblank(ed, start_line);
}

// Vim's rule in op_delete(): a delete of characters over more than one
// line, from at or before the first non-blank of its first line, that
// leaves only blanks on its last, is of the lines whole. (`lines`: how
// many the text has; past them there is no line to keep.)
bool deletes_lines(const Editor& ed, u64 lo, u64 hi, u64 lines) {
    if (hi <= lo || hi > ed.buf.size()) return false;
    const u64 first = ed.buf.line_of(lo), last = ed.buf.line_of(hi);
    if (last <= first || last >= lines || lo > first_nonblank(ed, first)) return false;
    Peek p(ed.buf);
    for (u64 at = hi, e = ed.line_end(last); at < e; ++at)
        if (p.at(at) != ' ' && p.at(at) != '\t') return false;
    return true;
}

// What a line break typed is: what the text's lines end in.
const char* line_break(const Editor& ed) { return ed.crlf() ? "\r\n" : "\n"; }

std::string indent_of(const Editor& ed, u64 line) {
    const u64 s = ed.buf.line_start(line);
    return ed.buf.text(s, first_nonblank(ed, line) - s);
}

// ---- indentation by the language's rules (Vim::indent_rules)

// (Any byte past ASCII too, as kind_of has it: "größe" is one word.)
bool word_byte(char c) { return kind_of(static_cast<u8>(c), false) == 2; }

// Whether a word is one of those between spaces in `words`.
bool one_of(const char* words, std::string_view w) {
    if (w.empty() || !*words) return false;
    for (const char* at = std::strstr(words, std::string(w).c_str()); at; at = std::strstr(at + 1, std::string(w).c_str()))
        if ((at == words || at[-1] == ' ') && (at[w.size()] == ' ' || at[w.size()] == 0)) return true;
    return false;
}

// The code of a line up to `end`: its blanks at either end and a comment
// after it left out (one whose marker comes first on the line or after a
// blank, so that one in a string mostly stays).
std::string code_of(const Editor& ed, u64 line, u64 end, std::string_view marker) {
    const u64 start = ed.buf.line_start(line);
    std::string t = ed.buf.text(start, std::min<u64>(end - start, 4096));
    while (!marker.empty() && marker.back() == ' ') marker.remove_suffix(1);
    if (!marker.empty())
        for (size_t at = t.find(marker); at != std::string::npos; at = t.find(marker, at + 1))
            if (at == 0 || t[at - 1] == ' ' || t[at - 1] == '\t') {
                t.resize(at);
                break;
            }
    const size_t a = t.find_first_not_of(" \t\r"), b = t.find_last_not_of(" \t\r");
    return a == std::string::npos ? std::string() : t.substr(a, b - a + 1);
}

std::string_view first_word(std::string_view t) {
    size_t n = 0;
    while (n < t.size() && word_byte(t[n])) ++n;
    return t.substr(0, n);
}

std::string_view last_word(std::string_view t) {
    size_t n = t.size();
    while (n > 0 && word_byte(t[n - 1])) --n;
    return t.substr(n);
}

// C's: a label ("public:", "protected:", "case 1:", "default:"; not "a::b").
bool c_label(std::string_view t) {
    if (t.size() < 2 || t.back() != ':' || t[t.size() - 2] == ':') return false;
    const std::string_view w = first_word(t);
    if (w == "case") return true;
    return (w == "public" || w == "private" || w == "protected" || w == "default") && t.size() == w.size() + 1;
}

std::string_view trim_left(std::string_view t) { return str_trim_left(t, " \t"); }

// C's: a head with no brace, whose one statement is on the next line ("if
// (x)", "} else if (x)", "for (...)", "while (...)", "else", "do").
bool c_bare_head(std::string_view t) {
    while (!t.empty() && (t[0] == '}' || t[0] == ' ' || t[0] == '\t')) t.remove_prefix(1);
    const std::string_view w = first_word(t);
    if (w != "if" && w != "for" && w != "while" && w != "else" && w != "do") return false;
    if (t.ends_with('{') || t.ends_with(';') || t.ends_with('}') || t.ends_with(',')) return false;
    if (w == "do" || (w == "else" && first_word(trim_left(t.substr(4))) != "if")) return t.size() == w.size();
    if (w == "else") t = trim_left(t.substr(4));  // ("else if (x)": as "if (x)")
    // (Its condition closed on this line: "if (a &&" goes on, its own continuation.)
    int depth = 0;
    for (size_t i = 0; i < t.size(); ++i) {
        const char c = t[i];
        if (c == '"' || c == '\'') {  // (a literal's are text; the "'" in 1'000 starts none)
            const std::string_view before = last_word(t.substr(0, i));
            size_t e = i + 1;
            while (e < t.size() && t[e] != c) e += t[e] == '\\' ? 2 : 1;
            if (e < t.size() && !(c == '\'' && !before.empty() && std::isdigit(static_cast<u8>(before[0])))) i = e;
            continue;
        }
        depth += c == '(' ? 1 : c == ')' ? -1 : 0;
    }
    return depth == 0 && t.ends_with(')');
}

// Whether the line after this code is a level further in.
bool opens(const IndentRules& r, std::string_view t) {
    if (t.empty()) return false;
    if (r.c_like && (c_label(t) || c_bare_head(t))) return true;
    const char e = t.back();
    if (r.brackets && (e == '(' || e == '[' || e == '{')) return true;
    if (r.colon && e == ':') return true;
    const std::string_view last = last_word(t);
    if (one_of(r.last, last)) return true;
    if (one_of(r.closers, last)) return false;  // (it closed what it opened: "if x then return end")
    if (one_of(r.first, first_word(t))) return true;
    if (!*r.anywhere) return false;
    // One of those words (Lua's function) opens a level unless the line
    // closes it again: each opener on the line counts one in, each closer
    // one out ("f(function() if a then b() end end)" opens none, as "else"
    // and "elseif ... then" open none). Words in a string are text.
    int open = 0;
    bool seen = false;
    for (size_t i = 0; i < t.size();) {
        if (t[i] == '"' || t[i] == '\'') {
            const char q = t[i];
            for (++i; i < t.size() && t[i] != q; ++i)
                if (t[i] == '\\') ++i;
            ++i;
            continue;
        }
        if (t[i] == '[' && i + 1 < t.size() && t[i + 1] == '[') {  // (Lua's [[long string]])
            const size_t close = t.find("]]", i + 2);
            i = close == std::string_view::npos ? t.size() : close + 2;
            continue;
        }
        if (!word_byte(t[i])) {
            ++i;
            continue;
        }
        const std::string_view w = first_word(t.substr(i));
        if (one_of(r.anywhere, w)) {
            seen = true;
            ++open;
        } else if (one_of(r.last, w)) {
            ++open;
        }
        if (one_of(r.closers, w)) --open;
        i += w.size();
    }
    return seen && open > 0;
}

// Whether this code starts by closing a level.
bool closes(const IndentRules& r, std::string_view t) {
    if (t.empty()) return false;
    if (r.c_like && c_label(t)) return true;
    if (r.brackets && (t[0] == ')' || t[0] == ']' || t[0] == '}')) return true;
    return one_of(r.closers, first_word(t));
}

// An indent a level further out: a tab fewer, or a level's spaces.
std::string outdent(const Editor& ed, std::string indent, std::string_view unit) {
    const size_t width = unit == "\t" ? ed.tab_width : unit.size();
    if (!indent.empty() && indent.back() == '\t') indent.pop_back();
    else
        for (size_t n = 0; n < width && !indent.empty() && indent.back() == ' '; ++n) indent.pop_back();
    return indent;
}

// The bytes of a line that stand in display columns [col0, col1). (A
// character that is only partly in them counts.)
std::pair<u64, u64> columns_of(const Editor& ed, u64 line, u32 col0, u32 col1) {
    const u64 start = ed.buf.line_start(line), end = ed.line_end(line);
    const u32 width = ed.col_between(start, end);
    if (width <= col0) return {end, end};
    u64 a = ed.off_at(line, col0);
    // (A character of no width just before, a mark alone or a zero width
    // space, stands at the same column: it is in the block too.)
    for (Peek p(ed.buf); a > start && p.at(a - 1) >= 0x80;) {
        const u64 before = ed.prev_char(a);
        if (ed.col_between(start, before) != ed.col_between(start, a)) break;
        a = before;
    }
    const u64 b = col1 > width ? end : std::min(end, ed.next_char(ed.off_at(line, col1 - 1)));
    return {a, std::max(a, b)};
}

// A place in the text as Vim's own loops step through it (its inc(),
// dec(), incl() and decl()): a character at a time, with the end of each
// line, where Vim's lines have their NUL, a place of its own. The word and
// sentence objects and ( and ) are Vim's code over this, so that they go
// where Vim's go, counts and ends of the text and all.
struct Walk {
    const Editor& ed;
    Peek& p;
    u64 at;
    bool eol() {  // at the end of a line ("\r\n" is one place)
        if (at >= ed.buf.size()) return true;
        const u8 b = p.at(at);
        return b == '\n' || (b == '\r' && p.at(at + 1) == '\n');
    }
    bool bol() { return at == 0 || p.at(at - 1) == '\n'; }
    bool empty() { return bol() && eol(); }    // on an empty line
    u8 ch() { return eol() ? 0 : p.at(at); }  // (0 at a line's end, as Vim's gchar_pos() has it)
    bool white() { return ch() == ' ' || ch() == '\t'; }
    int cls(bool big) { return eol() ? 0 : kind_at(p, at, big); }
    bool last_line() {
        const u64 e = ed.line_end(ed.buf.line_of(at));
        return e >= ed.buf.size() || e + (p.at(e) == '\r' ? 2 : 1) >= ed.buf.size();
    }
    // Along the line: 0, or 2 onto its end. From the end of a line: 1 onto
    // the next, or -1 (staying) if it was the last.
    int inc() {
        if (!eol()) {
            at = char_after(ed, p, at);
            return eol() ? 2 : 0;
        }
        if (last_line()) return -1;
        at += p.at(at) == '\r' ? 2 : 1;
        return 1;
    }
    // Back along the line: 0. From its start: 1 onto the end of the line
    // before, or -1 (staying) at the start of the text.
    int dec() {
        if (!bol()) {
            at = char_before(ed, p, at);
            return 0;
        }
        if (at == 0) return -1;
        at -= at >= 2 && p.at(at - 2) == '\r' ? 2 : 1;
        return 1;
    }
    int incl() {  // inc(), and past the end of a line it gets to
        const int r = inc();
        return r >= 1 && !bol() ? inc() : r;
    }
    int decl() {  // dec(), and back over the end of a line it gets to
        const int r = dec();
        return r == 1 && !bol() ? dec() : r;
    }
    bool left() {  // Vim's oneleft(): back along the line, if there is any of it
        if (bol()) return false;
        at = char_before(ed, p, at);
        return true;
    }
};

// Vim's back_in_line(): back to where the run (a word, signs or blanks)
// that w is in starts on its line.
void back_in_line(Walk& w, bool big) {
    const int k = w.cls(big);
    while (!w.bol()) {
        w.dec();
        if (w.cls(big) != k) {
            w.inc();
            break;
        }
    }
}

// Vim's fwd_word() for one word, stopping at the end of a line (as "aw"
// uses it): past the word and the blanks after it. False when w was at the
// end of the last line, or got to it.
bool fwd_word(Walk& w, bool big) {
    const int k = w.cls(big);
    const bool last = w.last_line();
    const int i = w.inc();
    if (i == -1 || (i >= 1 && last)) return false;
    if (i >= 1) return true;
    if (k != 0)
        while (w.cls(big) == k)
            if (w.inc() != 0) return true;
    while (w.cls(big) == 0 && !w.empty())  // (an empty line is a word)
        if (w.inc() != 0) return true;
    return true;
}

// Vim's end_word() for one word, stopping at an empty line: onto the last
// character of this word, or (if w is at its end and `stop` is not set,
// or on blanks) of the next. False at the end of the text.
bool end_word(Walk& w, bool big, bool stop) {
    const int k = w.cls(big);
    if (w.inc() == -1) return false;
    if (k != 0 && w.cls(big) == k) {
        while (w.cls(big) == k)
            if (w.inc() == -1) return false;
    } else if (!stop || k == 0) {
        while (w.cls(big) == 0) {
            if (w.empty()) return true;
            if (w.inc() == -1) return false;
        }
        const int next = w.cls(big);
        while (w.cls(big) == next)
            if (w.inc() == -1) return false;
    }
    w.dec();  // (one past it)
    return true;
}

bool sentence_mark(u8 c, const char* set) { return c && std::strchr(set, c); }

// Vim's findsent(): on from w to where the count-th sentence after it
// starts, or back to where this one (then the one before) starts. A
// sentence ends at ".", "!" or "?" (and any ")", "]", '"' and "'" after
// it) with a blank or the end of a line after that; an empty line is one
// of its own. False, w as it was, when the text runs out with sentences
// still to go (the last sentence's end, if it ends with a full stop,
// counts as one more).
bool find_sentence(Walk& w, bool forward, u32 count) {
    constexpr u64 kFar = 1 << 20;  // (a sentence longer than this is not looked through)
    Walk pos = w;
    auto step = [&](Walk& x) { return forward ? x.incl() : x.decl(); };
    while (count--) {
        const u64 prev = pos.at;
        bool noskip = false, found = false;
        if (pos.ch() == 0) {  // on an empty line: on to one that is not (going on, that is where the next starts)
            do {
                if (step(pos) == -1) break;
            } while (pos.ch() == 0);
            found = forward;
        } else if (!forward) {
            pos.decl();
        }
        if (!found) {
            // Back to the last character that is no blank, full stop or the like.
            for (bool dot = false; pos.white() || sentence_mark(pos.ch(), ".!?)]\"'");) {
                Walk t = pos;
                if (t.decl() == -1 || (t.empty() && forward) || dot) break;
                const u8 c = pos.ch();
                if (sentence_mark(c, ".!?")) dot = true;
                if (sentence_mark(c, ")]\"'") && !sentence_mark(t.ch(), ".!?)]\"'")) break;
                pos.decl();
            }
            // Then on (or back) to where the sentence ends.
            const u64 from_line = w.ed.buf.line_of(pos.at);
            for (u64 steps = 0;; ++steps) {
                const u8 c = pos.ch();
                if (c == 0) {  // an empty line (going back: the sentence starts at the line after it)
                    if (!forward && w.ed.buf.line_of(pos.at) != from_line) pos.at += pos.p.at(pos.at) == '\r' ? 2 : 1;
                    break;
                }
                if (sentence_mark(c, ".!?")) {
                    Walk t = pos;
                    int r;
                    do r = t.inc();
                    while (r != -1 && sentence_mark(t.ch(), ")]\"'"));
                    if (r == -1 || t.white() || t.ch() == 0) {
                        pos.at = t.at;
                        if (pos.ch() == 0) pos.inc();  // (past the end of the line)
                        break;
                    }
                }
                if (step(pos) == -1 || steps > kFar) {
                    if (count) return false;
                    noskip = true;
                    break;
                }
            }
        }
        while (!noskip && pos.white())
            if (pos.incl() == -1) break;
        if (pos.at == prev) {  // it did not move: one step, and look again
            if (step(pos) == -1) {
                if (count) return false;
                break;
            }
            ++count;
        }
    }
    w.at = pos.at;
    return true;
}

// Vim's find_first_blank(): back to the first of the blanks before w (or
// it stays).
void first_blank(Walk& w) {
    while (w.decl() != -1) {
        if (!w.white()) {
            w.incl();
            break;
        }
    }
}

// Vim's findsent_forward(): over `count` halves, sentences and the blanks
// between them in turn, from the start of a sentence (`at_start`) or from
// blanks.
void sentences_on(Walk& w, u32 count, bool at_start) {
    while (count--) {
        find_sentence(w, true, 1);
        if (at_start) first_blank(w);
        if (count == 0 || at_start) w.decl();
        at_start = !at_start;
    }
}

// What a text object went over, from `start` to w (and the later of the
// two itself, if inclusive), as the bytes [lo, hi). One that ends at the
// start of a later line without it ends at the end of the line before, as
// an exclusive motion does there, and is of whole lines if it starts at or
// before its first line's first non-blank (exclusive_trim()); not in
// Visual mode.
bool walked(const Editor& ed, Walk& w, u64 start, bool inclusive, bool trim, u64* lo, u64* hi, bool* linewise) {
    if (w.eol()) w.left();  // (the cursor, which the end is, stands on a line's last character, not past it)
    Walk end{ed, w.p, std::max(start, w.at)};
    *lo = std::min(start, w.at);
    *hi = inclusive ? (end.eol() ? end.at : ed.next_char(end.at)) : end.at;
    if (!trim && inclusive && end.empty() && !end.last_line()) *hi = ed.buf.line_start(ed.buf.line_of(end.at) + 1);  // (Visual mode: selected, an empty line is its line break)
    if (!inclusive && trim && exclusive_trim(ed, lo, hi)) {
        *linewise = true;
        const u64 last = ed.buf.line_of(*hi);
        *lo = ed.buf.line_start(ed.buf.line_of(*lo));
        *hi = last + 1 < ed.buf.line_count() ? ed.buf.line_start(last + 1) : ed.buf.size();
    }
    return true;
}

// Enter, or Ctrl-J or Ctrl-M (in Insert mode, the same).
bool is_enter(const VimKey& k) { return k.kind == VimKey::kEnter || (k.ctrl && (k.ch == 'j' || k.ch == 'm')); }

// Is the line that starts at `s` empty ("\r" alone counts as empty)? Not
// asked of the nothing after a final newline.
bool blank_at(const Buffer& buf, u64 s) {
    char b[2] = {};
    const u64 got = buf.read(s, b, 2);
    return got > 0 && (b[0] == '\n' || (b[0] == '\r' && got == 2 && b[1] == '\n'));
}

// The start of the line after the one `off` is on (size() if it is the last).
u64 next_line_start(const Buffer& buf, u64 off) {
    u64 cs = off;
    for (Buffer::Reader r = buf.reader(off); !r.at_end();) {
        const std::string_view c = r.chunk();
        if (const void* q = std::memchr(c.data(), '\n', c.size())) return cs + static_cast<u64>(static_cast<const char*>(q) - c.data()) + 1;
        cs += c.size();
        r.advance(static_cast<u32>(c.size()));
    }
    return buf.size();
}

// The starts of the lines after places asked for in order (each one at or
// after where the last answer was): one pass through the text, rather than
// a walk down the tree and a new start for each.
class NextLines {
public:
    explicit NextLines(const Buffer& b) : buf_(b) {}
    u64 after(u64 off) {
        if (!started_ || off < pos_) {
            r_ = buf_.reader(off);
            pos_ = off;
            started_ = true;
        }
        while (pos_ < off && !r_.at_end()) {
            const u64 k = std::min<u64>(r_.chunk().size(), off - pos_);
            r_.advance(static_cast<u32>(k));
            pos_ += k;
        }
        for (; !r_.at_end();) {
            const std::string_view c = r_.chunk();
            if (const void* q = std::memchr(c.data(), '\n', c.size())) {
                const u64 k = static_cast<u64>(static_cast<const char*>(q) - c.data()) + 1;
                pos_ += k;
                if (k < c.size()) r_.advance(static_cast<u32>(k));
                else r_.advance(static_cast<u32>(c.size()));
                return pos_;
            }
            pos_ += c.size();
            r_.advance(static_cast<u32>(c.size()));
        }
        return buf_.size();
    }

private:
    const Buffer& buf_;
    Buffer::Reader r_{};
    u64 pos_ = 0;
    bool started_ = false;
};

// Past so many lines an operation on lines is made as few edits as it takes
// (see substitute(), shift_lines(), join_lines()): a change to every line of
// a large file is otherwise millions of edits, each an undo record and a walk
// down the tree. Below it each line has its own edit, so that marks and the
// like on a line stay on it.
constexpr u64 kManyLines = 2000;
constexpr u64 kEditGap = 4096;      // unchanged text an edit may take in, to join two
constexpr u64 kEditMost = 1 << 20;  // and an edit's most

// Lines line0..line1 made over a megabyte at a time, one edit each (for an
// operation on many lines: see kManyLines). `fn` is given each line without
// its line break (and without a "\r" before it) and adds what it becomes to
// `out`.
void rewrite_lines(Editor& ed, u64 line0, u64 line1, const std::function<void(std::string_view, std::string&)>& fn) {
    u64 a = ed.buf.line_start(line0);
    u64 end = line1 + 1 < ed.buf.line_count() ? ed.buf.line_start(line1 + 1) - 1 : ed.buf.size();  // line1's newline, not taken in
    std::string was, out;
    while (a < end) {
        u64 b = std::min(end, a + kEditMost);
        was = ed.buf.text(a, b - a);
        if (b < end) {
            if (const size_t nl = was.rfind('\n'); nl != std::string::npos) {
                was.resize(nl);  // (up to a line's newline, not taken in)
                b = a + nl;
            } else {  // one line longer than all that: the whole of it
                b = std::min(end, next_line_start(ed.buf, b) - 1);
                was = ed.buf.text(a, b - a);
            }
        }
        out.clear();
        for (size_t from = 0;;) {
            const size_t nl = was.find('\n', from);
            std::string_view line(was.data() + from, (nl == std::string::npos ? was.size() : nl) - from);
            const bool cr = !line.empty() && line.back() == '\r';
            if (cr) line.remove_suffix(1);
            fn(line, out);
            if (cr) out += '\r';
            if (nl == std::string::npos) break;
            out += '\n';
            from = nl + 1;
        }
        if (out != was && !ed.replace(a, b, out)) out = was;  // (refused: as it was)
        end = end + out.size() - (b - a);
        a += out.size() + 1;  // (past the newline it stopped at)
    }
}

// The start of the first empty line that starts in (from, to), or ~0. The
// text is gone through a piece at a time with memchr, newline to newline.
u64 next_blank(const Buffer& buf, u64 from, u64 to) {
    to = std::min(to, buf.size());
    u64 cs = from;
    for (Buffer::Reader r = buf.reader(from); cs < to && !r.at_end();) {
        const std::string_view c = r.chunk();
        const char* const end = c.data() + c.size();
        for (const char* q = static_cast<const char*>(std::memchr(c.data(), '\n', c.size())); q; q = static_cast<const char*>(std::memchr(q + 1, '\n', static_cast<size_t>(end - q - 1)))) {
            const u64 s = cs + static_cast<u64>(q - c.data()) + 1;
            if (s >= to) return ~0ull;
            if (q + 1 < end && q[1] != '\n' && q[1] != '\r') continue;  // (the usual case, told without leaving the piece)
            if (blank_at(buf, s)) return s;
            if (q + 1 == end) break;
        }
        cs += c.size();
        r.advance(static_cast<u32>(c.size()));
    }
    return ~0ull;
}

// The start of the last empty line that starts before `to`, or ~0: the
// stretches before it are gone through in turn, nearest first.
u64 prev_blank(const Buffer& buf, u64 to) {
    constexpr u64 kStretch = 1 << 20;
    for (u64 b = to; b > 1;) {
        const u64 a = b > kStretch ? b - kStretch : 0;
        u64 best = ~0ull;
        for (u64 at = a == 0 ? 0 : a - 1, s; (s = next_blank(buf, at, b)) != ~0ull; at = s) best = s;
        if (best != ~0ull) return best;
        b = a;
    }
    return ~0ull;
}

// Where a match of `p` starts in `hay`, at or after `from` and before
// `limit`; npos if nowhere. Bytes outside that stretch are still looked at
// to tell whether a match is a whole word.
size_t find_in(std::string_view hay, const Vim::Pattern& p, size_t from, size_t limit) {
    const size_t n = p.text.size();
    for (size_t at = find_text(hay, p.text, p.ignore_case, from, limit); at != std::string_view::npos; at = find_text(hay, p.text, p.ignore_case, at + 1, limit))
        if (!p.word || !(word_ends(hay, at) || word_starts(hay, at + n))) return at;
    return std::string_view::npos;
}

}  // namespace

// (Asked several times a key, and it reads the far end of the file: it is
// kept until the text changes.)
u64 Vim::lines_of(const Editor& ed) {
    if (lines_rev_ != ed.revision() || lines_buf_ != &ed || lines_size_ != ed.buf.size()) {
        lines_rev_ = ed.revision();
        lines_buf_ = &ed;
        lines_size_ = ed.buf.size();
        lines_ = count_lines(ed);
    }
    return lines_;
}

// ---------------------------------------------------------------- searching

namespace {

// A pattern compiled: text as it stands when nothing in it is special.
Vim::Pattern compiled(std::string_view typed, const VimRegex::Options& o) {
    Vim::Pattern p;
    std::string error;
    const std::shared_ptr<const VimRegex> re = VimRegex::compile(typed, o, &error);
    if (!re) {
        p.text = std::string(typed);
        p.error = std::move(error);
        return p;
    }
    p.ignore_case = re->ignore_case();
    if (re->plain()) {  // looked for as text, the fastest way there is
        p.text = re->plain_text();
        p.word = re->plain_word();
        return p;
    }
    p.text = std::string(typed);
    p.re = re;
    return p;
}

// How many searches with p have given up so far (see VimRegex::overruns):
// a search that finds nothing says why by comparing this with what it was.
u32 overruns(const Vim::Pattern& p) { return p.re ? p.re->overruns() : 0; }
std::string not_found(const Vim::Pattern& p, u32 before) { return overruns(p) != before ? std::string(VimRegex::kTooSlow) : "E486: Pattern not found: " + p.text; }

RegexMatch plain_match(u64 at, u64 len) {
    RegexMatch m;
    m.start = m.anchor = at;
    m.end = at + len;
    m.group[0][0] = at;
    m.group[0][1] = at + len;
    for (u32 g = 1; g < 10; ++g) m.group[g][0] = m.group[g][1] = RegexMatch::kUnset;
    return m;
}

// The place after the character at `at` (a regular expression starts only
// where a character does).
u64 after_char(const Buffer& buf, u64 at) {
    char b = 0;
    buf.read(at, &b, 1);
    const u8 c = static_cast<u8>(b);
    return at + (c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4);
}
u64 after_char(std::string_view s, u64 at) {
    const u8 c = at < s.size() ? static_cast<u8>(s[at]) : 0;
    return at + (c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4);
}
// The first place at or after `at` where a character starts.
u64 align(const Buffer& buf, u64 at) {
    char b[4] = {};
    const u64 got = buf.read(at, b, 4);
    u64 k = 0;
    while (k < got && k < 3 && is_cont(static_cast<u8>(b[k]))) ++k;
    return at + k;
}

// Where a regular expression's matches may start: up to the end of the
// text, but not after a final newline (Vim has no line there).
u64 regex_top(const Buffer& buf) {
    const u64 size = buf.size();
    char last = 0;
    if (size > 0) buf.read(size - 1, &last, 1);
    return size + (size > 0 && last == '\n' ? 0 : 1);
}
u64 regex_top(std::string_view s) { return s.size() + (!s.empty() && s.back() == '\n' ? 0 : 1); }

u64 line_after(const Buffer& buf, u64 off) { return next_line_start(buf, off); }
u64 line_after(std::string_view s, u64 off) {
    const size_t nl = s.find('\n', off);
    return nl == std::string_view::npos ? s.size() : nl + 1;
}

}  // namespace

Vim::Pattern Vim::parse_pattern(std::string_view typed, const std::string& last_sub) {
    VimRegex::Options o;
    o.last_sub = last_sub;
    return compiled(typed, o);
}

Vim::Pattern Vim::make_pattern(std::string_view typed, bool regex, bool exact_case, bool whole_word, bool smart_case) {
    if (regex) {
        VimRegex::Options o;
        o.ignore_case = !exact_case;
        o.smart_case = smart_case;
        // (Whole words: the pattern between \< and \>, its groups numbered as typed.)
        if (whole_word && !typed.empty()) {
            Pattern p = compiled("\\<\\%(" + std::string(typed) + "\\)\\>", o);
            if (p.re) p.text = std::string(typed);  // (a pattern: as typed, for what is shown of it)
            return p;
        }
        return compiled(typed, o);
    }
    // Capitals typed: they count; none: neither do the text's.
    Pattern p;
    p.text = std::string(typed);
    p.ignore_case = !exact_case && (!smart_case || std::none_of(p.text.begin(), p.text.end(), [](char ch) { return ch >= 'A' && ch <= 'Z'; }));
    p.word = whole_word;
    return p;
}

size_t Vim::match_in(std::string_view hay, const Pattern& p, size_t from, RegexMatch* m) {
    if (p.bad() || p.empty()) return std::string_view::npos;
    if (!p.re) {
        const size_t at = find_in(hay, p, from, hay.size());
        if (m && at != std::string_view::npos) *m = plain_match(at, p.text.size());
        return at;
    }
    RegexMatch got;
    if (!p.re->search(hay, from, regex_top(hay), &got)) return std::string_view::npos;
    if (m) *m = got;
    return static_cast<size_t>(got.start);
}

// The text is looked at where it lies, a piece of the document at a time;
// only a match that runs from one piece into the next is copied out to be
// compared.
u64 Vim::each_match(const Buffer& buf, const Pattern& p, u64 lo, u64 hi, const std::function<bool(u64)>& hit) {
    if (p.bad()) return kNone;
    if (p.re) {  // (each place a match starts, one after another)
        VimRegex::Searcher s(*p.re);
        RegexMatch m;
        hi = std::min(hi, regex_top(buf));
        for (u64 at = align(buf, lo); at < hi && s.next(buf, at, hi, &m); at = after_char(buf, m.anchor))
            if (hit(m.start)) return m.start;
        return kNone;
    }
    const u64 size = buf.size(), len = p.text.size();
    if (len == 0 || size < len) return kNone;
    hi = std::min(hi, size - len + 1);
    if (lo >= hi) return kNone;
    // Whether the match at `i` in `c`, which starts at `cs`, is a whole word.
    auto whole = [&](std::string_view c, u64 cs, size_t i) {
        // (The characters beside it, of up to 4 bytes, may run into the pieces beside this one.)
        const u64 at = cs + i, end = at + len;
        if (i >= 4 || cs == 0) {
            if (word_ends(c, i)) return false;
        } else if (const std::string near = buf.text(at - std::min<u64>(at, 4), std::min<u64>(at, 4)); word_ends(near, near.size())) {
            return false;
        }
        if (i + len + 4 <= c.size() || cs + c.size() == size) return !word_starts(c, i + len);
        return !word_starts(buf.text(end, std::min<u64>(size - end, 4)), 0);
    };
    std::string seam;
    u64 cs = lo;
    for (Buffer::Reader r = buf.reader(lo); cs < hi && !r.at_end();) {
        const std::string_view c = r.chunk();
        const u64 ce = cs + c.size();
        if (c.size() >= len) {
            const size_t stop = static_cast<size_t>(std::min(hi, ce - len + 1) - cs);
            for (size_t i = find_text(c, p.text, p.ignore_case, 0, stop); i != std::string_view::npos; i = find_text(c, p.text, p.ignore_case, i + 1, stop))
                if ((!p.word || whole(c, cs, i)) && hit(cs + i)) return cs + i;
        }
        // The matches that start in this piece and end in a later one.
        const u64 s0 = std::max(cs, ce + 1 >= len ? ce + 1 - len : 0), s1 = std::min(hi, ce);
        if (len > 1 && s0 < s1) {
            seam.resize(std::min(size - s0, s1 - s0 + len - 1));
            buf.read(s0, seam.data(), seam.size());
            const size_t stop = static_cast<size_t>(s1 - s0);
            for (size_t i = find_text(seam, p.text, p.ignore_case, 0, stop); i != std::string_view::npos; i = find_text(seam, p.text, p.ignore_case, i + 1, stop))
                if ((!p.word || whole(seam, s0, i)) && hit(s0 + i)) return s0 + i;
        }
        cs = ce;
        r.advance(static_cast<u32>(c.size()));
    }
    return kNone;
}

namespace {

// The matches one after another (see each_whole), in a Buffer or a string.
template <class Hay>
void whole_matches(const Hay& hay, const Vim::Pattern& p, u64 lo, u64 hi, bool per_line, const std::function<bool(const RegexMatch&)>& fn) {
    if (p.bad() || p.empty()) return;
    if (!p.re) {
        const u64 len = p.text.size();
        u64 free_from = lo;  // where the next may start: not inside the last, nor (per line) on its line
        if constexpr (std::is_same_v<Hay, Buffer>) {
            NextLines lines_after(hay);
            Vim::each_match(hay, p, lo, hi, [&](u64 at) {
                if (at < free_from) return false;
                if (!fn(plain_match(at, len))) return true;
                free_from = per_line ? std::max(at + len, lines_after.after(at)) : at + len;
                return false;
            });
        } else {
            const u64 top = std::min<u64>(hi, hay.size());
            for (size_t at = find_in(hay, p, lo, top); at != std::string_view::npos && at < top; at = find_in(hay, p, free_from, top)) {
                if (!fn(plain_match(at, len))) return;
                free_from = per_line ? std::max(at + len, line_after(hay, at)) : at + len;
                if (free_from >= top) return;
            }
        }
        return;
    }
    VimRegex::Searcher s(*p.re);
    RegexMatch m;
    hi = std::min(hi, regex_top(hay));
    u64 at = lo, last_end = kNone;
    while (at < hi && s.next(hay, at, hi, &m)) {
        if (m.start == m.end && m.start == last_end) {  // nothing, just where the last one ended: not again
            at = after_char(hay, std::max(at, m.anchor));
            continue;
        }
        if (!fn(m)) return;
        last_end = m.end;
        at = std::max(m.end, m.anchor);
        if (per_line) at = std::max(at, line_after(hay, m.start));
    }
}

}  // namespace

void Vim::each_whole(const Buffer& buf, const Pattern& p, u64 lo, u64 hi, bool per_line, const std::function<bool(const RegexMatch&)>& fn) {
    whole_matches(buf, p, lo, hi, per_line, fn);
}

void Vim::each_whole(std::string_view text, const Pattern& p, u64 lo, u64 hi, bool per_line, const std::function<bool(const RegexMatch&)>& fn) {
    whole_matches(text, p, lo, hi, per_line, fn);
}

u64 Vim::find(const Buffer& buf, const Pattern& p, u64 from, bool forward, bool wrap, bool* wrapped, u64 reach, RegexMatch* out) {
    if (wrapped) *wrapped = false;
    if (p.empty() || p.bad()) return kNone;
    const u64 len = p.re ? 0 : p.text.size();
    if (buf.size() < len) return kNone;
    // (A regular expression may match nothing at the very end.)
    const u64 size = p.re ? regex_top(buf) : buf.size();
    // The first or the last match in [lo, hi), the stretch nearest `from`
    // looked through first. Most searches end in the first few megabytes,
    // looked through on this thread; past them the parts of a long stretch
    // are taken by several threads at once, nearest first, and no part is
    // started once a nearer one has a match.
    constexpr u64 kAlone = 8 << 20, kPart = 16 << 20, kStretch = 1 << 20;
    auto in_part = [&](u64 a, u64 b, bool want_first, RegexMatch* got) -> bool {
        if (!p.re) {
            u64 best = kNone;
            if (want_first) {
                best = each_match(buf, p, a, b, [](u64) { return true; });
            } else {
                for (u64 top = b; top > a && best == kNone;) {  // (backward: the stretches before b in turn)
                    const u64 bottom = top - a > kStretch ? top - kStretch : a;
                    each_match(buf, p, bottom, top, [&](u64 at) {
                        best = at;
                        return false;
                    });
                    top = bottom;
                }
            }
            if (best == kNone) return false;
            *got = plain_match(best, len);
            return true;
        }
        VimRegex::Searcher s(*p.re);
        RegexMatch m;
        a = align(buf, a);
        if (want_first) {
            // (A match that \zs says starts here may have begun earlier on the line.)
            u64 at = p.re->has_zs() && a > 0 ? buf.line_start(buf.line_of(a)) : a;
            for (; at < b && s.next(buf, at, b, &m); at = after_char(buf, m.anchor))
                if (m.start >= a) return *got = m, true;
            return false;
        }
        for (u64 top = b; top > a;) {
            const u64 bottom = top - a > kStretch ? align(buf, top - kStretch) : a;
            bool any = false;
            for (u64 at = bottom; at < top && s.next(buf, at, top, &m); at = after_char(buf, m.anchor))
                if (m.start < b) *got = m, any = true;
            if (any) return true;
            top = bottom;
        }
        return false;
    };
    auto look = [&](u64 lo, u64 hi, bool want_first, RegexMatch* got) -> bool {
        if (lo >= hi) return false;
        const u64 near = hi - lo <= kAlone ? (want_first ? hi : lo) : want_first ? lo + kAlone : hi - kAlone;
        const bool hit = want_first ? in_part(lo, near, true, got) : in_part(near, hi, false, got);
        if (hit || near == (want_first ? hi : lo)) return hit;
        const u64 far_lo = want_first ? near : lo, far_hi = want_first ? hi : near;
        const size_t parts = static_cast<size_t>((far_hi - far_lo + kPart - 1) / kPart);
        std::vector<RegexMatch> found(parts);
        std::vector<char> any(parts, 0);
        std::atomic<size_t> next{0}, nearest{parts};
        auto work = [&] {
            for (size_t k; (k = next.fetch_add(1)) < parts && k < nearest.load();) {
                const u64 a = want_first ? far_lo + k * kPart : (far_hi - far_lo > (k + 1) * kPart ? far_hi - (k + 1) * kPart : far_lo);
                const u64 b = want_first ? std::min(far_hi, a + kPart) : far_hi - k * kPart;
                any[k] = in_part(a, b, want_first, &found[k]);
                if (any[k])
                    for (size_t was = nearest.load(); k < was && !nearest.compare_exchange_weak(was, k);) {
                    }
            }
        };
        on_threads(static_cast<unsigned>(std::min<size_t>(parts, cores())), work);
        if (nearest.load() >= parts) return false;
        *got = found[nearest.load()];
        return true;
    };
    auto first = [&](u64 lo, u64 hi, RegexMatch* got) { return look(lo, hi, true, got); };
    auto last = [&](u64 lo, u64 hi, RegexMatch* got) { return look(lo, hi, false, got); };
    RegexMatch m;
    bool hit;
    if (forward) {
        const u64 lo = from + 1;  // (from may be ~0: then everything)
        const u64 span = lo < size ? size - lo : 0;
        hit = first(lo, span > reach ? lo + reach : size, &m);
        if (!hit && wrap && reach > span) {
            hit = first(0, std::min(lo, reach - span), &m);
            if (hit && wrapped) *wrapped = true;
        }
    } else {
        const u64 to = std::min(from, size);
        hit = last(to > reach ? to - reach : 0, to, &m);
        if (!hit && wrap && reach > to) {
            const u64 left = reach - to;
            hit = last(size - to > left ? size - left : to, size, &m);
            if (hit && wrapped) *wrapped = true;
        }
    }
    if (!hit) return kNone;
    if (out) *out = m;
    return m.start;
}

void Vim::replacement(const RegexMatch& m, std::string_view with, bool rules, const std::function<std::string(u64, u64)>& text, std::string* out, std::string_view nl) {
    if (!rules) out->append(with);
    else regex_expand(with, m, text, out, nl);
}

void Vim::match_case(std::string_view matched, std::string* made) {
    struct Seen {
        u32 upper = 0, lower = 0;
        bool capital = false;  // the first letter is one
    };
    auto look = [](std::string_view s) {
        Seen out;
        for (size_t at = 0; at < s.size();) {
            const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at);
            const bool up = case_lower(d.cp) != d.cp, low = case_upper(d.cp) != d.cp;
            if (up && !out.upper && !out.lower) out.capital = true;
            out.upper += up, out.lower += low;
            at += d.len;
        }
        return out;
    };
    // The letters made capitals or small, all of them or the first only.
    auto cased = [](std::string_view s, bool to_upper, bool first_only) {
        std::string out;
        for (size_t at = 0; at < s.size();) {
            const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + at, s.size() - at);
            const u32 to = to_upper ? case_upper(d.cp) : case_lower(d.cp);
            const bool letter = case_upper(d.cp) != d.cp || case_lower(d.cp) != d.cp;
            if (to != d.cp) append_utf8(&out, to);
            else out.append(s, at, d.len);
            at += d.len;
            if (letter && first_only) return out.append(s.substr(at));
        }
        return out;
    };
    const Seen all = look(matched);
    if (!all.upper && !all.lower) return;
    if (!all.lower && all.upper >= 2) return void(*made = cased(*made, true, false));
    if (!all.upper) return void(*made = cased(*made, false, false));
    // Words joined by _ or -, as many in the one as in the other: each by its own.
    auto parts = [](std::string_view s) {
        std::vector<std::string_view> out;
        for (size_t at = 0; at <= s.size();) {
            const size_t end = std::min(s.find_first_of("_-", at), s.size());
            out.push_back(s.substr(at, end - at));
            at = end + 1;
        }
        return out;
    };
    const std::vector<std::string_view> was = parts(matched), now = parts(*made);
    if (was.size() < 2 || was.size() != now.size()) return void(*made = cased(*made, all.capital, true));
    std::string out;
    for (size_t i = 0; i < now.size(); ++i) {
        std::string one(now[i]);
        match_case(was[i], &one);
        out += one;
        if (const size_t end = static_cast<size_t>(now[i].data() - made->data()) + now[i].size(); end < made->size()) out += (*made)[end];
    }
    *made = std::move(out);
}

u64 Vim::replace_all(Editor& ed, const Pattern& p, std::string_view with, bool rules, u64 lo, u64 hi, bool per_line, u64* lines_out, u64* last_out) {
    // The matches are found first, where the text lies, and what each
    // becomes is made while the text is as it was (a group may be before
    // the match itself, after a \zs). When every match becomes the same
    // there is one copy of it.
    struct Found {
        u64 start, end, off;  // the match, and where what it becomes starts in `made`
    };
    std::vector<Found> found;
    std::string made;
    const bool same = (!rules || regex_replacement_plain(with)) && !p.keep_case;
    auto text = [&](u64 a, u64 b) { return ed.buf.text(a, b > a ? b - a : 0); };
    const std::string_view nl = line_break(ed);  // (what \r puts in)
    if (same) replacement(plain_match(0, 0), with, rules, text, &made, nl);
    const u32 runs = overruns(p);
    each_whole(ed.buf, p, lo, hi, per_line, [&](const RegexMatch& m) {
        found.push_back({m.start, m.end, same ? 0 : made.size()});
        if (!same && !p.keep_case) replacement(m, with, rules, text, &made, nl);
        if (p.keep_case) {
            std::string one;
            replacement(m, with, rules, text, &one, nl);
            match_case(text(m.start, m.end), &one);
            made += one;
        }
        return true;
    });
    if (found.empty() || overruns(p) != runs) return 0;  // (one that gave up part of the way changes nothing)
    auto made_of = [&](size_t i) {
        if (same) return std::string_view(made);
        const u64 to = i + 1 < found.size() ? found[i + 1].off : made.size();
        return std::string_view(made).substr(found[i].off, to - found[i].off);
    };
    // The matches by line (the one each starts on): [begin, end) of `found`.
    struct Run {
        size_t begin, end;
    };
    std::vector<Run> by_line;
    {
        NextLines lines_after(ed.buf);
        for (size_t i = 0, line_end = 0; i < found.size(); ++i) {
            if (i == 0 || found[i].start >= line_end) {
                by_line.push_back({i, i});
                line_end = lines_after.after(found[i].start);
            }
            by_line.back().end = i + 1;
        }
    }
    // The edits: each from the first match of a run of lines to the end of
    // its last. Each line its own, unless there are many: then lines close
    // together go into one edit (see kManyLines).
    std::vector<Run> edits;
    const bool many = by_line.size() > kManyLines;
    for (const Run& ln : by_line) {
        if (many && !edits.empty()) {
            const Run& e = edits.back();
            const u64 gap = found[ln.begin].start - found[e.end - 1].end, span = found[ln.end - 1].end - found[e.begin].start;
            if (gap <= kEditGap && span <= kEditMost) {
                edits.back().end = ln.end;
                continue;
            }
        }
        edits.push_back(ln);
    }
    // (The cursor stays where it was in the text, which the edits before it
    // move; one inside an edit goes to its start. Whoever wants it
    // elsewhere, :s, puts it there.)
    const u64 cursor = ed.cursor();
    u64 cursor_to = cursor;
    ed.begin_group();
    i64 moved = 0;  // what the edits made so far (all before the rest) have added
    u64 last = 0;
    std::string out;
    for (const Run& e : edits) {
        const u64 a = found[e.begin].start, b = found[e.end - 1].end;
        const u64 at = static_cast<u64>(static_cast<i64>(a) + moved);
        const std::string was = ed.buf.text(at, b - a);
        out.clear();
        for (size_t i = e.begin; i < e.end; ++i) {
            if (i > e.begin) out.append(was, found[i - 1].end - a, found[i].start - found[i - 1].end);
            if (i + 1 == found.size()) last = at + out.size();
            out += made_of(i);
        }
        ed.replace(at, at + (b - a), out);
        moved += static_cast<i64>(out.size()) - static_cast<i64>(b - a);
        if (b <= cursor) cursor_to = static_cast<u64>(static_cast<i64>(cursor) + moved);
        else if (a < cursor) cursor_to = at;
    }
    ed.end_group();
    ed.move_to(std::min(cursor_to, ed.buf.size()), false);
    if (lines_out) *lines_out = by_line.size();
    if (last_out) *last_out = last;
    return found.size();
}

void Vim::replace_each(std::string_view text, const Pattern& p, std::string_view with, bool rules, const std::function<void(u64, u64, std::string&&)>& each) {
    auto part = [&](u64 a, u64 b) { return std::string(text.substr(a, b > a ? b - a : 0)); };
    const size_t first_nl = text.find('\n');
    const std::string_view nl = first_nl != std::string_view::npos && first_nl > 0 && text[first_nl - 1] == '\r' ? "\r\n" : "\n";  // (by its first line, as Editor reads a file's)
    each_whole(text, p, 0, regex_top(text), false, [&](const RegexMatch& m) {
        std::string one;
        replacement(m, with, rules, part, &one, nl);
        if (p.keep_case) match_case(text.substr(m.start, m.end - m.start), &one);
        each(m.start, m.end, std::move(one));
        return true;
    });
}

std::string Vim::replace_text(std::string_view text, const Pattern& p, std::string_view with, bool rules, u64* count) {
    std::string out;
    u64 from = 0, n = 0;
    replace_each(text, p, with, rules, [&](u64 start, u64 end, std::string&& now) {
        out.append(text.substr(from, start - from));
        out += now;
        from = end;
        ++n;
    });
    out.append(text.substr(std::min<u64>(from, text.size())));
    if (count) *count = n;
    return out;
}

size_t Vim::search_offset_at(std::string_view typed, char sep) {
    for (size_t i = 0; i < typed.size(); ++i) {
        const char c = typed[i];
        if (c == '\\') {
            ++i;
        } else if (c == '[') {  // (a collection, if it is closed: a `/` in it is its own)
            size_t j = i + 1;
            if (j < typed.size() && typed[j] == '^') ++j;
            if (j < typed.size() && typed[j] == ']') ++j;
            for (; j < typed.size() && typed[j] != ']'; ++j)
                if (typed[j] == '\\') ++j;
            if (j < typed.size()) i = j;
        } else if (c == sep) {
            return i;
        }
    }
    return std::string_view::npos;
}

bool Vim::parse_search_offset(std::string_view s, SearchOffset* o, std::string_view* chain) {
    *o = {};
    *chain = {};
    size_t i = 0;
    if (i < s.size() && (s[i] == 'e' || s[i] == 's' || s[i] == 'b')) o->kind = s[i++] == 'e' ? 'e' : 's';
    i64 sign = 0;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) sign = s[i++] == '-' ? -1 : 1;
    const size_t digits = i;
    i64 n = 0;
    while (i < s.size() && std::isdigit(static_cast<u8>(s[i]))) n = std::min<i64>(n * 10 + (s[i++] - '0'), 1'000'000'000);
    if (i == digits && sign) n = 1;  // (+ and - alone: one)
    if (!o->kind && (sign || i > digits)) o->kind = 'l';
    o->n = (sign ? sign : 1) * n;
    if (i < s.size() && s[i] == ';') *chain = s.substr(i + 1);
    else if (i < s.size()) return false;
    return true;
}

bool Vim::search(Editor& ed, bool forward, u32 count) {
    if (pattern_.empty()) {
        message_ = "E35: No previous regular expression";
        return false;
    }
    if (pattern_.bad()) {
        message_ = pattern_.error;
        return false;
    }
    u64 at = ed.cursor();
    const u64 size = ed.buf.size();
    auto chars = [&](u64 from, i64 n) {  // n characters on (or back), within the text
        for (; n > 0 && from < size; --n) from = ed.next_char(from);
        for (; n < 0 && from > 0; ++n) from = ed.prev_char(from);
        return from;
    };
    // (With an offset, from the match the cursor was put by, not from where
    // the offset put it: n neither finds that one again nor skips one.)
    const SearchOffset off = search_off_;
    if (off.kind == 's' || off.kind == 'e') {
        at = chars(at, -off.n);
    } else if (off.kind == 'l') {
        const i64 l = static_cast<i64>(ed.buf.line_of(at)) - off.n;
        const u64 line = static_cast<u64>(std::clamp<i64>(l, 0, static_cast<i64>(ed.buf.line_count()) - 1));
        at = forward ? ed.line_end(line) : ed.buf.line_start(line);
    }
    bool wrapped_any = false;
    const u32 runs = overruns(pattern_);
    RegexMatch m;
    for (u32 i = 0; i < std::max<u32>(1, count); ++i) {
        bool wrapped = false;
        const u64 hit = find(ed.buf, pattern_, at, forward, true, &wrapped, ~0ull, &m);
        if (hit == kNone) {
            message_ = not_found(pattern_, runs);
            return false;
        }
        wrapped_any |= wrapped;
        at = hit;
    }
    if (off.kind == 's') {
        at = chars(at, off.n);
    } else if (off.kind == 'e') {
        at = chars(m.end > at ? ed.prev_char(std::min(m.end, size)) : at, off.n);
    } else if (off.kind == 'l') {
        const i64 l = static_cast<i64>(ed.buf.line_of(at)) + off.n;
        at = ed.buf.line_start(static_cast<u64>(std::clamp<i64>(l, 0, static_cast<i64>(ed.buf.line_count()) - 1)));
    }
    highlight_on_ = true;
    go(ed, at);
    if (wrapped_any) message_ = forward ? "search hit BOTTOM, continuing at TOP" : "search hit TOP, continuing at BOTTOM";
    return true;
}

// ---------------------------------------------------------------- small things

bool Vim::refuse() {
    if (!read_only) return false;
    message_ = read_only_why.empty() ? std::string("E21: Cannot make changes, 'modifiable' is off") : read_only_why;
    return true;
}

void Vim::clear_pending() {
    force_ = 0;
    count_ = op_count_ = 0;
    counted_ = false;
    op_ = 0;
    reg_ = 0;
    await_ = kNothing;
    shown_.clear();
    labels_.clear();
    jump_typed_.clear();
}

// Outside Insert mode the cursor is on a character, not after the last one,
// and never on the nothing after a final newline.
void Vim::clamp(Editor& ed) {
    if (mode_ == kInsert || mode_ == kReplace) return;
    u64 line = ed.buf.line_of(ed.cursor());
    const u64 n = lines_of(ed);
    if (line >= n) line = n - 1;
    const u64 last = line_last(ed, line);
    if (ed.cursor() > last || ed.buf.line_of(ed.cursor()) != line) ed.move_to(last, false);
    else if (ed.has_selection()) ed.move_to(ed.cursor(), false);
}

void Vim::go(Editor& ed, u64 off, bool keep_column) {
    ed.move_to(std::min(off, ed.buf.size()), false);
    clamp(ed);
    if (!keep_column) {
        vis_eol_ = false;
        const u64 line = ed.buf.line_of(ed.cursor());
        want_col_ = ed.col_between(ed.buf.line_start(line), ed.cursor());
        // On a tab Vim's cursor stands at its last column (in Visual mode,
        // only after where the selection began), and that is the column
        // that j and k keep.
        char c = 0;
        if (ed.tab_width > 0 && ed.buf.read(ed.cursor(), &c, 1) == 1 && c == '\t' && !(visual() && ed.cursor() <= vstart_))
            want_col_ = (want_col_ / ed.tab_width + 1) * ed.tab_width - 1;
    }
}

void Vim::store(char name, std::string text, bool linewise, bool yank, const char* nl, bool blockwise) {
    if (name == '_') return;
    auto r = std::make_shared<const Register>(Register{std::move(text), linewise, blockwise});
    if (!yank && !name) {
        // What was deleted: whole lines (or more than one line) go to "1,
        // pushing what was there along to "2 and on up to "9; less than a
        // line goes to "-.
        if (linewise || r->text.find('\n') != std::string::npos) {
            for (char n = '9'; n > '1'; --n) {
                const auto it = regs_.find(static_cast<char>(n - 1));
                if (it != regs_.end()) regs_[n] = it->second;
            }
            regs_['1'] = r;
        } else {
            regs_['-'] = r;
        }
    }
    if (yank && on_yank) on_yank(*r);  // (the clipboard history's)
    if (name == '*' && primary_set) {  // (on Linux "* is the PRIMARY selection, "+ the clipboard, as in Vim)
        primary_set(r->text);
    } else if (name == '+' || name == '*') {
        if (clipboard_set) clipboard_set(r->text);
    } else if (name >= 'A' && name <= 'Z') {
        std::shared_ptr<const Register>& into = regs_[lower(name)];
        Register more = into ? *into : Register{};
        if (more.text.empty()) {
            more = *r;
        } else if (linewise && !more.linewise) {  // lines added to characters: a line of their own
            more.text += nl;
            more.text += r->text;
        } else if (!linewise && more.linewise) {  // characters added to lines: a line of their own, so the register stays well-formed
            more.text += r->text;
            if (more.text.back() != '\n') more.text += nl;
        } else {
            more.text += r->text;
        }
        more.linewise = more.linewise || linewise;
        into = std::make_shared<const Register>(std::move(more));
        r = into;  // (what "" holds is the whole register)
    } else if (name) {
        regs_[name] = r;
    }
    if (yank && !name) regs_['0'] = r;
    // (With 'clipboard': a yank or delete with no register on the system's
    // clipboard too, "+ for unnamedplus and "* for unnamed.)
    if (!name && clipboard) {
        if ((clipboard & 2 || !primary_set) && clipboard_set) clipboard_set(r->text);
        if (clipboard & 1 && primary_set) primary_set(r->text);
        clip_put_ = r->text;
    }
    regs_['"'] = std::move(r);
}

void Vim::set_register(char name, std::string text, bool linewise, bool blockwise) {
    auto r = std::make_shared<const Register>(Register{std::move(text), linewise, blockwise});
    if (name && name != '"') regs_[lower(name)] = r;
    regs_['"'] = std::move(r);
}

std::shared_ptr<const Vim::Register> Vim::fetch(char name) {
    auto made = [](std::string text) { return std::make_shared<const Register>(Register{std::move(text)}); };
    if (name == '+' || name == '*') {
        Register r;
        if (name == '*' && primary_get) r.text = primary_get();
        else if (clipboard_get) r.text = clipboard_get();
        r.linewise = !r.text.empty() && r.text.back() == '\n';
        return std::make_shared<const Register>(std::move(r));
    }
    if ((!name || name == '"') && clipboard) {
        // (With 'clipboard': what another program copied since the last
        // yank here is what p puts; else the register, linewise or blockwise as it was.)
        std::string now = (clipboard & 2 || !primary_get) ? (clipboard_get ? clipboard_get() : std::string()) : primary_get();
        if (!now.empty() && now != clip_put_) {
            Register r{std::move(now)};
            r.linewise = r.text.back() == '\n';
            return std::make_shared<const Register>(std::move(r));
        }
    }
    if (name == '.') return made(last_inserted_);
    if (name == '/') return made(pattern_.text);
    if (name == ':') {
        // (The history holds searches too: the last one that is a command.)
        for (auto it = history_.rbegin(); it != history_.rend(); ++it)
            if (!it->empty() && (*it)[0] == ':') return made(it->substr(1));
        return made({});
    }
    const auto it = regs_.find(name ? lower(name) : '"');
    if (it != regs_.end() && it->second) return it->second;
    static const auto none = std::make_shared<const Register>();
    return none;
}

void Vim::visual_range(const Editor& ed, u64* lo, u64* hi) const {
    const u64 a = std::min(vstart_, ed.cursor()), b = std::max(vstart_, ed.cursor()), size = ed.buf.size();
    if (mode_ == kVisualLine) {
        *lo = ed.buf.line_start(ed.buf.line_of(a));
        const u64 line = ed.buf.line_of(std::min(b, size));
        *hi = line + 1 < ed.buf.line_count() ? ed.buf.line_start(line + 1) : size;
    } else {
        *lo = a;
        *hi = b < size ? ed.next_char(b) : size;
        // After "$" the selection takes the end of the line in (as in Vim, where the cursor then stands past the last character).
        if (vis_eol_ && mode_ == kVisual && ed.cursor() >= vstart_) *hi = std::min(ed.line_end(ed.buf.line_of(b)) + 1, size);
    }
}

std::string Vim::status() const {
    if (mode_ == kCommand) return std::string(1, cmd_kind_) + cmd_;
    std::string s = message_.text;
    if (s.empty()) s = mode_ == kInsert ? "-- INSERT --" : mode_ == kReplace ? "-- REPLACE --" : mode_ == kVisual ? "-- VISUAL --" : mode_ == kVisualLine ? "-- VISUAL LINE --" : mode_ == kVisualBlock ? "-- VISUAL BLOCK --" : "";
    if (macro_into_) s += std::string(s.empty() ? "" : "  ") + "recording @" + macro_into_;
    return s;
}

std::string Vim::showcmd() const { return shown_; }

int Vim::status_cursor() const {
    if (mode_ != kCommand) return -1;
    return 1 + static_cast<int>(columns_in(std::string_view(cmd_).substr(0, cmd_cursor()), 1, 8));  // (in cells: a wide character two, a mark none)
}

void Vim::suspend(Editor& ed) {
    confirm_end(ed);
    if (mode_ == kInsert || mode_ == kReplace || insert_once_) leave_insert(ed);
    if (visual()) leave_visual(ed);
    shelved_[buffer_id] = Places{std::move(jumps_), jump_at_, prev_jump_, last_change_, last_insert_at_, last_vstart_, last_vend_, last_vmode_, std::move(changes_), change_at_,
                                 exchange_, placed_, std::move(saved_carets_), ed.revision()};
    forget();
}

void Vim::forget() {
    confirm_.on = false;  // (its undo step ends with the document, which has gone)
    mode_ = kNormal;
    cmd_return_ = kNormal;
    cmd_op_ = 0;
    clear_pending();
    insert_once_ = 0;
    block_insert_.on = false;
    jumps_.clear();
    jump_at_ = 0;
    prev_jump_ = 0;
    changes_.clear();
    change_at_ = 0;
    uline_at_ = kNone;
    uline_text_.clear();
    last_change_ = last_insert_at_ = last_vstart_ = last_vend_ = kNone;
    last_vmode_ = kVisual;
    exchange_ = {};
    placed_ = kNone;
    saved_carets_.clear();
    lines_buf_ = nullptr;
    lines_rev_ = lines_size_ = kNone;
}

// A place at the end of the jump list. A line is in the list once: one
// that was there for the same line goes.
void Vim::list_jump(const Editor& ed, u64 off) {
    const u64 size = ed.buf.size(), line = ed.buf.line_of(std::min(off, size));
    // (Its line as a stretch of bytes, so that the others need no looking up.)
    const u64 from = ed.buf.line_start(line), to = line + 1 >= ed.buf.line_count() ? ~0ull : ed.buf.line_start(line + 1);
    std::erase_if(jumps_, [&](u64 at) { return std::min(at, size) >= from && std::min(at, size) < to; });
    jumps_.push_back(off);
    if (jumps_.size() > 100) jumps_.erase(jumps_.begin());
}

// A change made at `off`: the end of the change list (g; g,). One on the
// same line as the last takes its place, as Vim's do when near.
void Vim::note_change(const Editor& ed, u64 off) {
    const u64 size = ed.buf.size();
    if (!changes_.empty() && ed.buf.line_of(std::min(changes_.back(), size)) == ed.buf.line_of(std::min(off, size))) changes_.back() = off;
    else changes_.push_back(off);
    if (changes_.size() > 100) changes_.erase(changes_.begin());
    change_at_ = changes_.size();
}

// A command changed the text: if all it changed was the line the cursor
// was on (no line came or went), that line is U's, as it was before the
// first of the changes made on it one after another.
void Vim::note_line_change(const Editor& ed) {
    const u64 l = ed.buf.line_of(std::min(ed.cursor(), ed.buf.size()));
    if (pre_line_ == kNone || ed.buf.line_count() != pre_lines_ || l != pre_line_) {
        uline_at_ = kNone;
        return;
    }
    const u64 ls = ed.buf.line_start(l);
    if (uline_at_ != ls) uline_at_ = ls, uline_text_ = pre_text_;
}

// A long move is about to start from `off`: <C-o> and '' come back to it.
void Vim::remember_jump(const Editor& ed, u64 off) {
    jumped_ = true;
    if (on_jump) on_jump(off);
    prev_jump_ = off;
    list_jump(ed, off);
    jump_at_ = jumps_.size();
}

void Vim::jump(Editor& ed, u64 off) {
    if (mode_ == kInsert || mode_ == kReplace || mode_ == kCommand) return;
    remember_jump(ed, ed.cursor());
    go(ed, off);
}

void Vim::resume(Editor& ed) {
    mode_ = kNormal;
    clear_pending();
    if (const auto it = shelved_.find(buffer_id); it != shelved_.end()) {
        Places& p = it->second;
        const u64 size = ed.buf.size();
        jumps_ = std::move(p.jumps);
        for (u64& j : jumps_) j = std::min(j, size);
        jump_at_ = std::min(p.jump_at, jumps_.size());
        prev_jump_ = p.prev_jump, last_change_ = p.last_change, last_insert_at_ = p.last_insert_at;
        last_vstart_ = p.last_vstart, last_vend_ = p.last_vend, last_vmode_ = p.last_vmode;
        changes_ = std::move(p.changes);
        for (u64& j : changes_) j = std::min(j, size);
        change_at_ = std::min(p.change_at, changes_.size());
        if (p.revision == ed.revision()) exchange_ = p.exchange, placed_ = p.placed, saved_carets_ = std::move(p.saved_carets);
        shelved_.erase(it);
    }
    if (ed.has_selection()) ed.move_to(ed.cursor(), false);
    go(ed, ed.cursor());
}

void Vim::edited(u64 start, u64 old_end, u64 new_end) {
    auto fix = [&](u64& at) {
        if (at == kNone) return;
        if (at >= old_end) at = at - old_end + new_end;
        else if (at > start) at = start;
    };
    for (auto& [key, at] : marks_)
        if (key >> 8 == buffer_id) fix(at);
    for (u64& at : jumps_) fix(at);
    for (u64& at : changes_) fix(at);
    fix(uline_at_);
    fix(prev_jump_), fix(last_change_), fix(last_insert_at_), fix(last_vstart_), fix(last_vend_), fix(placed_);
    for (u64& at : saved_carets_) fix(at);
    // The lines :g and :normal have still to visit: one whose line break
    // went (or whose start went with the end of the text) is gone.
    for (LineMarks& list : line_marks_) list.edited(start, old_end, new_end);
    // The text cx marked: moved along, grown or shrunk by an edit inside it, forgotten if one cut across its ends.
    if (exchange_.set) {
        if (old_end <= exchange_.lo) {
            exchange_.lo = exchange_.lo - old_end + new_end;
            exchange_.hi = exchange_.hi - old_end + new_end;
        } else if (start >= exchange_.hi) {
        } else if (start >= exchange_.lo && old_end <= exchange_.hi) {
            exchange_.hi = exchange_.hi - old_end + new_end;
        } else {
            exchange_.set = false;
        }
    }
}

void Vim::LineMarks::add(u64 start, u64 nl_at) {
    ls.push_back(start);
    nl.push_back(nl_at);
    gone.push_back(false);
    moved.push_back(0);
}

u64 Vim::LineMarks::shift(size_t k) const {
    u64 sum = 0;
    for (size_t i = k + 1; i > 0; i -= i & (~i + 1)) sum += moved[i - 1];
    return sum;
}

void Vim::LineMarks::move_from(size_t k, u64 by) {
    for (size_t i = k + 1; i <= moved.size(); i += i & (~i + 1)) moved[i - 1] += by;
}

void Vim::LineMarks::edited(u64 start, u64 old_end, u64 new_end) {
    if (here || next >= ls.size()) return;
    const size_t n = ls.size();
    // (The first not yet visited whose line break is at or after start:
    // those before it are not touched by the edit. Then the first whose
    // start is after old_end: it and those after it only move.)
    auto first = [&](size_t lo, auto&& before) {
        size_t hi = n;
        while (lo < hi) {
            const size_t mid = lo + (hi - lo) / 2;
            if (before(mid)) lo = mid + 1;
            else hi = mid;
        }
        return lo;
    };
    const size_t a = first(next, [&](size_t k) { return nl[k] + shift(k) < start; });
    const size_t b = first(a, [&](size_t k) { return ls[k] + shift(k) <= old_end; });
    auto fix = [&](u64 at) { return at >= old_end ? at - old_end + new_end : at > start ? start : at; };
    for (size_t k = a; k < b; ++k) {
        const u64 s = shift(k), l = ls[k] + s, e = nl[k] + s;
        if (!gone[k] && ((e >= start && e < old_end) || (l > start && l <= old_end && e == old_end))) gone[k] = true;
        ls[k] = fix(l) - s;  // (a line gone kept in order too, for the halving)
        nl[k] = fix(e) - s;
    }
    if (b < n && new_end != old_end) move_from(b, new_end - old_end);
}

bool Vim::LineMarks::take(u64* start) {
    if (next >= ls.size()) return false;
    const size_t k = next++;
    *start = here || gone[k] ? kNone : ls[k] + shift(k);
    return true;
}

// ---------------------------------------------------------------- Visual Block mode

bool Vim::block(const Editor& ed, u64* line0, u64* line1, u32* col0, u32* col1) const {
    if (mode_ != kVisualBlock) return false;
    const u64 size = ed.buf.size(), a = std::min(vstart_, size), b = std::min(ed.cursor(), size);
    const u64 la = ed.buf.line_of(a), lb = ed.buf.line_of(b);
    // The columns a character takes up: a tab or a wide one, more than one.
    auto span = [&](u64 off, u64 line, u32* from, u32* to) {
        const u64 start = ed.buf.line_start(line), end = ed.line_end(line);
        *from = ed.col_between(start, off);
        *to = off < end ? std::max(ed.col_between(start, ed.next_char(off)), *from + 1) : *from + 1;  // (a mark alone, no wider than nothing, still has its column)
    };
    u32 a0, a1, b0, b1;
    span(a, la, &a0, &a1);
    span(b, lb, &b0, &b1);
    *line0 = std::min(la, lb);
    *line1 = std::max(la, lb);
    *col0 = std::min(a0, b0);
    *col1 = want_col_ == kEndCol ? kEndCol : std::max(a1, b1);  // after "$": to the end of every line
    return true;
}

// Visual Block mode's commands, on the rectangle: d y c; D and C (from its
// left edge to the end of every line); I and A; ~ u U ? (the letters' case,
// and rot13); r (every character becomes `arg`); < and > (by `arg`
// levels); p (the register in its place). Visual mode ends.
void Vim::block_do(Editor& ed, char what, u32 arg) {
    u64 line0, line1;
    u32 col0, col1;
    if (!block(ed, &line0, &line1, &col0, &col1)) return;
    leave_visual(ed);
    if (what != 'y' && refuse()) return;
    if (what == 'D' || what == 'C') col1 = kEndCol;
    const bool to_end = col1 == kEndCol;
    std::vector<std::pair<u64, u64>> rows;
    std::string text;  // the rows, one to a line
    for (u64 l = line0; l <= line1; ++l) {
        rows.push_back(columns_of(ed, l, col0, col1));
        if (l > line0) text += '\n';
        text += ed.buf.text(rows.back().first, rows.back().second - rows.back().first);
    }
    const u64 corner = rows[0].first;
    auto remove = [&] {
        for (size_t i = rows.size(); i-- > 0;)
            if (rows[i].second > rows[i].first) ed.replace(rows[i].first, rows[i].second, "");
    };
    switch (what) {
        case 'y':
            store(reg_, std::move(text), false, true, line_break(ed), true);
            go(ed, corner);
            break;
        case 'd':
        case 'D':
            store(reg_, std::move(text), false, false, line_break(ed), true);
            ed.begin_group();
            remove();
            ed.end_group();
            changing_ = true;
            go(ed, corner);
            break;
        case 'c':
        case 'C':
        case 'I':
            // Typed on the first line; Esc puts the same on the others (leave_insert()).
            ed.begin_group();
            if (what != 'I') {
                store(reg_, std::move(text), false, false, line_break(ed), true);
                remove();
            }
            ed.move_to(corner, false);
            enter_insert(ed, 1);
            ed.end_group();
            block_insert_ = {true, line0, line1, col0, false, false, what == 'I' ? static_cast<i64>(col0) : -1};
            break;
        case 'A': {
            ed.begin_group();
            const u64 end = ed.line_end(line0);
            const u32 width = ed.col_between(ed.buf.line_start(line0), end);
            if (to_end) {
                ed.move_to(end, false);
            } else if (width < col1) {  // a line that stops short of the block's right edge is filled out to it
                ed.replace(end, end, std::string(col1 - width, ' '));
                ed.move_to(end + (col1 - width), false);
            } else {
                ed.move_to(rows[0].second, false);
            }
            enter_insert(ed, 1);
            ed.end_group();
            block_insert_ = {true, line0, line1, col1, true, to_end, static_cast<i64>(col0)};
            break;
        }
        case '~':
        case 'u':
        case 'U':
        case '?':
        case 'r': {
            ed.begin_group();
            for (size_t i = rows.size(); i-- > 0;) {
                const std::string old = ed.buf.text(rows[i].first, rows[i].second - rows[i].first);
                std::string now;
                if (what == 'r') {
                    // As in Vim, every column of the block: a wide character
                    // gives two, a tab as many as it takes up (and a wide
                    // one put in fills two, a space making up an odd one).
                    const std::string with = utf8_of(arg);
                    const u64 start = ed.buf.line_start(line0 + i);
                    const u32 cols = ed.col_between(start, rows[i].second) - ed.col_between(start, rows[i].first);
                    const u32 w = std::max<u32>(1, columns_in(with, 0, ed.tab_width));
                    for (u32 k = cols / w; k > 0; --k) now += with;
                    now.append(cols % w, ' ');
                } else {
                    now = recase(old, what);
                }
                if (now != old) ed.replace(rows[i].first, rows[i].second, now);
            }
            ed.end_group();
            changing_ = true;
            go(ed, corner);
            break;
        }
        case '<':
        case '>': {
            // The text from the block's left edge on moves right by a level, or left over the white space there.
            const u32 levels = std::max<u32>(1, arg);
            ed.begin_group();
            for (size_t i = rows.size(); i-- > 0;) {
                const u64 at = rows[i].first, end = ed.line_end(line0 + i);
                if (at >= end) continue;  // the line stops short of the block
                if (what == '>') {
                    std::string by;
                    for (u32 k = 0; k < levels; ++k) by += shift;
                    ed.replace(at, at, by);
                } else {
                    Peek p(ed.buf);
                    const u32 width = (shift == "\t" ? ed.tab_width : static_cast<u32>(shift.size())) * levels;
                    u64 b = at;
                    for (u32 cols = 0; b < end && cols < width && (p.at(b) == ' ' || p.at(b) == '\t'); ++b) cols += p.at(b) == '\t' ? ed.tab_width : 1;
                    if (b > at && b < end && p.at(b) >= 0x80) b = ed.prev_char(ed.next_char(b));  // (a space with a mark on it stays, with its mark)
                    if (b > at) ed.replace(at, b, "");
                }
            }
            ed.end_group();
            changing_ = true;
            go(ed, corner);
            break;
        }
        case 'p': {
            if (fetch(reg_)->text.empty()) {
                message_ = "E353: Nothing in register";
                break;
            }
            ed.begin_group();
            remove();
            ed.move_to(corner, false);
            put(ed, true, 1);  // (it reads the register before anything is stored below)
            ed.end_group();
            regs_['"'] = std::make_shared<const Register>(Register{std::move(text), false, true});
            break;
        }
        default: break;
    }
}

void Vim::adopt_selection(Editor& ed) {
    if (mode_ == kInsert || mode_ == kReplace || mode_ == kCommand) return;
    if (ed.has_selection()) {
        const u64 lo = ed.sel_min(), hi = ed.sel_max();
        const bool forward = ed.cursor() == hi;
        mode_ = kVisual;
        vstart_ = forward ? lo : ed.prev_char(hi);
        ed.move_to(forward ? ed.prev_char(hi) : lo, false);
    } else if (visual()) {
        mode_ = kNormal;
    }
    go(ed, ed.cursor());
}

// ---------------------------------------------------------------- motions

// Where a motion key takes the cursor. False if the key is no motion.
bool Vim::motion(Editor& ed, u32 c, bool ctrl, u32 count, bool counted, Motion* out) {
    Motion& m = *out;
    const u64 cur = ed.cursor(), size = ed.buf.size(), line = ed.buf.line_of(cur), n = lines_of(ed);
    Peek p(ed.buf);
    auto to_line = [&](u64 l, bool column) {  // onto another line: the column wanted, or its first character that is not blank
        l = std::min(l, n - 1);
        m.linewise = true;
        m.keep_column = column;
        m.to = column ? std::min(ed.off_at(l, want_col_), line_last(ed, l)) : first_nonblank(ed, l);
    };
    auto word = [&](bool big, int how) {  // 0 w, 1 e, 2 b, 3 ge
        u64 at = cur;
        for (u32 i = 0; i < count; ++i) {
            if (how == 0) {
                const u64 from = at;
                const int k = kind_at(p, at, big);
                if (k != 0)
                    while (at < size && kind_at(p, at, big) == k) at = ed.next_char(at);
                while (at < size && kind_at(p, at, big) == 0) {
                    if (p.at(at) == '\n' && at > from && (at == 0 || p.at(at - 1) == '\n')) break;  // an empty line is a word
                    at = char_after(ed, p, at);
                }
            } else if (how == 1) {
                if (at < size) at = ed.next_char(at);
                while (at < size && kind_at(p, at, big) == 0) at = char_after(ed, p, at);
                const int k = kind_at(p, at, big);
                while (at < size && ed.next_char(at) < size && kind_at(p, ed.next_char(at), big) == k) at = ed.next_char(at);
            } else if (how == 2) {
                if (at > 0) at = ed.prev_char(at);
                while (at > 0 && kind_at(p, at, big) == 0) {
                    if (p.at(at) == '\n' && p.at(at - 1) == '\n') break;
                    at = char_before(ed, p, at);
                }
                const int k = kind_at(p, at, big);
                while (k != 0 && at > 0 && kind_at(p, ed.prev_char(at), big) == k) at = ed.prev_char(at);
            } else {
                const int k = kind_at(p, at, big);
                if (k != 0)
                    while (at > 0 && kind_at(p, at, big) == k) at = ed.prev_char(at);
                while (at > 0 && kind_at(p, at, big) == 0) {
                    if (p.at(at) == '\n' && p.at(at - 1) == '\n') break;
                    at = char_before(ed, p, at);
                }
            }
        }
        m.to = std::min(at, size);
        m.inclusive = how == 1 || how == 3;
    };
    if (ctrl) {
        if (c == 'h') c = kBack;
        else if (c == 'j' || c == 'n') c = 'j';
        else if (c == 'p') c = 'k';
        else if (c == 'm') c = '\r';
        else return false;
    }
    switch (c) {
        case 'h': {
            u64 at = cur;
            const u64 start = ed.buf.line_start(line);
            // (In Visual mode after "$" the cursor stands for the end of the line: the first step back is onto the last character.)
            const u32 steps = vis_eol_ && mode_ == kVisual && !op_ ? count - 1 : count;
            for (u32 i = 0; i < steps && at > start; ++i) at = ed.prev_char(at);
            m.ok = at != cur || steps != count;
            m.to = at;
            break;
        }
        case ' ':
        case kBack: {
            // Space and Backspace are l and h that go on to the next line and
            // back to the one before ('whichwrap' is "b,s" in Neovim), but
            // not with an operator.
            u64 at = cur;
            for (u32 i = 0; i < count; ++i) {
                const u64 l = ed.buf.line_of(at);
                if (c == ' ') {
                    if (at < (op_ ? ed.line_end(l) : line_last(ed, l))) at = ed.next_char(at);
                    else if (!op_ && l + 1 < n) at = ed.buf.line_start(l + 1);
                    else break;
                } else {
                    if (i == 0 && vis_eol_ && mode_ == kVisual && !op_) continue;  // (as for "h")
                    if (at > ed.buf.line_start(l)) at = ed.prev_char(at);
                    else if (!op_ && l > 0) at = line_last(ed, l - 1);
                    else break;
                }
            }
            m.ok = at != cur || (c == kBack && vis_eol_ && mode_ == kVisual && !op_);
            m.to = at;
            break;
        }
        case 'l': {
            // (With an operator the move may end just past the last character: "dl" there deletes it.)
            const u64 limit = op_ ? ed.line_end(line) : line_last(ed, line);
            u64 at = cur;
            for (u32 i = 0; i < count && at < limit; ++i) at = ed.next_char(at);
            m.ok = at != cur;
            m.to = at;
            break;
        }
        case 'j':
        case 'k':
        case kG | 'j':
        case kG | 'k': {
            const bool down = (c & 0xFF) == 'j';
            const LineSkip* s = ed.skip;
            if (s && (c & kG)) {  // gj, gk: by rows (a wrapped line's parts each one), along the row
                const u32 col = ed.col_of(cur);
                const u64 row = s->skip_row_at(line, col), rows = s->skip_rows();
                if (down ? row + 1 >= rows : row == 0) m.ok = false;
                const u64 to = down ? std::min(rows - 1, row + count) : (row >= count ? row - count : 0);
                const u32 start = s->skip_col(to), end = s->skip_end(to);
                u32 at = start + (col - std::min(col, s->skip_col(row)));
                if (end != ~0u && at >= end) at = end > start ? end - 1 : start;
                const u64 l = std::min<u64>(s->skip_line(to), n - 1);
                m.to = std::min(ed.off_at(l, at), line_last(ed, l));
                break;
            }
            if (s) {  // (by lines on show: a fold's are passed over, a wrapped line's later rows too)
                u64 l = line;
                for (u32 i = 0; i < count; ++i) {
                    const u64 r = down ? s->skip_row_at(l, ~0u) : s->skip_row(l);
                    if (down ? r + 1 >= s->skip_rows() : r == 0) {
                        if (i == 0) m.ok = false;
                        break;
                    }
                    l = s->skip_line(down ? r + 1 : r - 1);
                }
                to_line(l, true);
                break;
            }
            if (down ? line + 1 >= n : line == 0) m.ok = false;
            to_line(down ? line + count : (line >= count ? line - count : 0), true);
            break;
        }
        case '+':
        case '\r':
            if (line + 1 >= n) m.ok = false;
            to_line(line + count, false);
            break;
        case '-':
            if (line == 0) m.ok = false;
            to_line(line >= count ? line - count : 0, false);
            break;
        // (_ $ and g_ with a count go down count - 1 lines, and on the last line fail.)
        case '_':
            if (count > 1 && line + 1 >= n) m.ok = false;
            to_line(line + count - 1, false);
            break;
        case '0': m.to = ed.buf.line_start(line); break;
        case '^': m.to = first_nonblank(ed, line); break;
        case '$': {
            if (count > 1 && line + 1 >= n) m.ok = false;
            const u64 l = std::min(line + count - 1, n - 1);
            m.to = line_last(ed, l);
            m.inclusive = ed.line_end(l) > ed.buf.line_start(l);  // (an empty line has nothing to include)
            m.line_end = true;
            want_col_ = kEndCol;
            m.keep_column = true;
            break;
        }
        case kG | '_': {
            if (count > 1 && line + 1 >= n) m.ok = false;
            const u64 l = std::min(line + count - 1, n - 1);
            u64 at = line_last(ed, l);
            const u64 start = ed.buf.line_start(l);
            while (at > start && (p.at(at) == ' ' || p.at(at) == '\t')) at = ed.prev_char(at);
            m.to = at;
            m.inclusive = ed.line_end(l) > start;  // (as "$" above)
            m.line_end = true;
            break;
        }
        case '|': m.to = std::min(ed.off_at(line, count - 1), line_last(ed, line)); break;
        case 'w': word(false, 0); break;
        case 'W': word(true, 0); break;
        case 'e': word(false, 1); break;
        case 'E': word(true, 1); break;
        case 'b': word(false, 2); break;
        case 'B': word(true, 2); break;
        case kG | 'e': word(false, 3); break;
        case kG | 'E': word(true, 3); break;
        // (These keep the cursor's column, as Neovim does: its 'startofline' is off.)
        case 'G': to_line(counted ? count - 1 : n - 1, true), m.jump = true; break;
        case kG | 'g': to_line(counted ? count - 1 : 0, true), m.jump = true; break;
        case 'H': to_line(view_top + count - 1, true), m.jump = true; break;
        case 'L': to_line(view_top + (view_rows > count ? view_rows - count : 0), true), m.jump = true; break;
        case 'M': {  // (halfway down the lines shown, which may be fewer than the rows)
            const u64 shown = std::min<u64>(view_rows, n - std::min(view_top, n - 1));
            to_line(view_top + (shown ? shown - 1 : 0) / 2, true), m.jump = true;
            break;
        }
        case kG | '0': m.to = ed.buf.line_start(line); break;
        case kG | '^': m.to = first_nonblank(ed, line); break;
        case kG | '$': m.to = line_last(ed, line), m.inclusive = ed.line_end(line) > ed.buf.line_start(line); break;
        case ';':
        case ',': {
            if (!find_key_) return m.ok = false, true;
            // , goes the other way round
            const bool flip = c == ',';
            const bool forward = (find_key_ == 'f' || find_key_ == 't') != flip, till = find_key_ == 't' || find_key_ == 'T';
            const u64 start = ed.buf.line_start(line), end = ed.line_end(line);
            const std::string want = utf8_of(find_char_);
            // The line is looked through a piece at a time, from the cursor outward: on a very long line a key must not cost the whole of it.
            constexpr u64 kPiece = 4096;
            // (Only where a character starts: the second emoji of a family or
            // a mark on a letter is no character of its own to stop on. A
            // letter with marks on it is found by the letter, as in Vim.)
            auto scan_forward = [&](u64 from) {  // where the character first is at or after `from`
                for (u64 a = from; a < end; a += kPiece) {
                    const u64 b = std::min(end, a + kPiece + want.size() - 1);
                    const std::string piece = ed.buf.text(a, b - a);
                    for (size_t hit = piece.find(want); hit != std::string::npos; hit = piece.find(want, hit + 1))
                        if (a + hit < std::min(end, a + kPiece) && at_char(ed, p, a + hit)) return a + hit;
                    if (b == end) break;
                }
                return kNone;
            };
            auto scan_back = [&](u64 upto) {  // where it last is at or before `upto`
                for (u64 b = std::min(end, upto + want.size()); b > start;) {
                    const u64 a = b - start > kPiece + want.size() - 1 ? b - (kPiece + want.size() - 1) : start;
                    const std::string piece = ed.buf.text(a, b - a);
                    for (size_t hit = piece.rfind(want); hit != std::string::npos; hit = hit > 0 ? piece.rfind(want, hit - 1) : std::string::npos)
                        if (a + hit <= upto && at_char(ed, p, a + hit)) return a + hit;
                    if (a == start) break;
                    b = a + want.size() - 1;
                }
                return kNone;
            };
            u64 at = cur;
            for (u32 i = 0; i < count; ++i) {
                // (A repeated "t" already stands before one: look past it.)
                u64 from = at;
                if (till && repeat_find_ && i == 0) from = forward ? std::min(end, ed.next_char(at)) : (at > start ? ed.prev_char(at) : start);
                u64 hit = kNone;
                if (forward) hit = scan_forward(std::min(end, from + 1));
                else if (from > start) hit = scan_back(from - 1);
                if (hit == kNone) return m.ok = false, true;
                at = hit;
            }
            u64 to = at;
            if (till) to = forward ? ed.prev_char(to) : ed.next_char(to);
            m.to = to;
            m.inclusive = forward;
            break;
        }
        case '%': {
            if (counted) {  // with a count: that far through the text, in lines ("50%" the middle), the column kept
                if (count > 100) return m.ok = false, true;
                to_line(std::max<u64>(1, (static_cast<u64>(count) * n + 99) / 100) - 1, true);
                m.jump = true;
                break;
            }
            if (u64 mate = 0; word_mate && word_mate(cur, &mate)) {  // (a word that pairs: begin and end, module and endmodule)
                m.to = mate;
                m.jump = true;
                break;
            }
            const u64 end = ed.line_end(line);
            u64 at = cur;
            static const char pairs[] = "()[]{}";
            const char* which = nullptr;
            for (; at < end; ++at)
                if (p.at(at) && (which = std::strchr(pairs, p.at(at)))) break;
            if (!which || !*which) return m.ok = false, true;
            const bool open = (which - pairs) % 2 == 0;
            const char self = *which, mate = open ? which[1] : which[-1];
            int depth = 0;
            constexpr u64 kFar = 4 << 20;  // give up looking after this many bytes
            m.ok = false;
            for (u64 i = at, steps = 0; steps < kFar && (open ? i < size : true); ++steps) {
                const char ch = static_cast<char>(p.at(i));
                if (ch == self) ++depth;
                else if (ch == mate && --depth == 0) {
                    m.to = i;
                    m.ok = true;
                    break;
                }
                if (!open && i == 0) break;
                open ? ++i : --i;
            }
            m.inclusive = true;
            m.jump = true;
            break;
        }
        case '}':
        case '{': {
            const bool down = c == '}';
            // Line starts, not line numbers: the empty lines are found with
            // memchr rather than a line at a time.
            u64 s = ed.buf.line_start(line);
            bool to_end = false;  // no empty line further down: to the end of the last line
            for (u32 i = 0; i < count && !to_end; ++i) {
                // Off the blank lines the cursor may be on, then on to the next one.
                if (down) {
                    while (s < size && blank_at(ed.buf, s)) {
                        const u64 next = s + (p.at(s) == '\r' ? 2 : 1);
                        if (next >= size) break;  // (the nothing after a final newline is not a line)
                        s = next;
                    }
                    const u64 b = next_blank(ed.buf, s, size);
                    if (b == kNone) to_end = true;
                    else s = b;
                } else {
                    while (s > 0 && blank_at(ed.buf, s)) {
                        u64 j = s - 1;
                        while (j > 0 && p.at(j - 1) != '\n') --j;
                        s = j;
                    }
                    const u64 b = s > 0 ? prev_blank(ed.buf, s) : kNone;
                    s = b == kNone ? 0 : b;
                    if (b == kNone && i + 1 < count) m.ok = false;
                }
                if (to_end && i + 1 < count) m.ok = false;  // (an end of the text with paragraphs still to go: Vim does nothing)
            }
            if (to_end) {
                const u64 l = n - 1;
                const bool empty = ed.line_end(l) == ed.buf.line_start(l);
                m.to = empty ? ed.buf.line_start(l) : line_last(ed, l);
                m.inclusive = !empty;
            } else {
                m.to = s;
            }
            m.jump = true;
            break;
        }
        case '(':
        case ')': {
            // To where a sentence starts: the next one, or this one (and then the one before).
            Walk w{ed, p, cur};
            m.ok = find_sentence(w, c == ')', count);
            m.to = w.at;  // (at the end of the last line: with an operator, up to it; without, the cursor stops on its last character)
            m.jump = true;
            break;
        }
        case kLB | '(':
        case kLB | '{':
        case kRB | ')':
        case kRB | '}': {
            // Out to the bracket the cursor is inside of.
            const bool back = (c & kLB) != 0;
            const char want = static_cast<char>(c & 0xFF);
            const char mate = want == '(' ? ')' : want == '{' ? '}' : want == ')' ? '(' : '{';
            constexpr u64 kFar = 4 << 20;
            u64 at = cur;
            for (u32 i = 0; i < count; ++i) {
                int depth = 0;
                u64 hit = kNone;
                for (u64 j = at, steps = 0; steps < kFar; ++steps) {
                    if (back ? j == 0 : j + 1 >= size) break;
                    back ? --j : ++j;
                    const char ch = static_cast<char>(p.at(j));
                    if (ch == mate) {
                        ++depth;
                    } else if (ch == want && depth-- == 0) {
                        hit = j;
                        break;
                    }
                }
                if (hit == kNone) break;
                at = hit;
            }
            m.to = at;
            m.ok = at != cur;
            break;
        }
        case kLB | 'C':
        case kRB | 'C': {
            // To the count-th next caret ("[C": before), round past the end;
            // with none, the last carets' places (an exclusive motion).
            std::vector<u64> at;
            for (const Editor::Caret& k : ed.carets()) at.push_back(k.cursor);
            if (at.empty()) at = saved_carets_;
            if (placed_ != kNone) at.push_back(placed_);
            std::ranges::sort(at);
            std::erase(at, cur);
            const bool back = (c & kLB) != 0;
            u64 to = cur;
            for (u32 i = 0; i < count && !at.empty() && ed.on_primary(); ++i) {
                auto it = back ? std::ranges::lower_bound(at, to) : std::ranges::upper_bound(at, to);
                to = back ? (it == at.begin() ? at.back() : *std::prev(it)) : (it == at.end() ? at.front() : *it);
            }
            m.to = std::min(to, ed.buf.size());
            m.ok = to != cur || !ed.on_primary();
            break;
        }
        case kLB | 'm':
        case kRB | 'm':
        case kLB | 'M':
        case kRB | 'M': {
            // To where a function starts ("]m" on, "[m" back) or ends ("]M",
            // "[M"), as the syntax tree has them.
            std::vector<Scope> all;
            if (scopes) scopes(&all);
            const bool back = (c & kLB) != 0, ends = (c & 0xFF) == 'M';
            std::vector<u64> at;
            for (const Scope& s : all)
                if ((s.kind == 6 || s.kind == 9 || s.kind == 12) && s.end > s.start) at.push_back(ends ? s.end - 1 : s.start);
            std::ranges::sort(at);
            u64 to = cur;
            for (u32 i = 0; i < count; ++i) {
                auto it = back ? std::ranges::lower_bound(at, to) : std::ranges::upper_bound(at, to);
                if (back ? it == at.begin() : it == at.end()) break;
                to = back ? *std::prev(it) : *it;
            }
            m.to = to;
            m.ok = to != cur;
            m.inclusive = ends;
            break;
        }
        case kZ | 'j':
        case kZ | 'k':
        case kLB | 'z':
        case kRB | 'z': {
            // zj to the first line of the next fold, zk to the last line of
            // the one before; [z ]z to the first or last line of the fold
            // the cursor is in, from there to that of the one around it.
            std::vector<std::pair<u64, u64>> all;
            if (folds) folds(&all);
            u64 to = line;
            for (u32 i = 0; i < count; ++i) {
                u64 next = kNone;
                for (const auto& [head, last] : all) {
                    const bool in = head <= to && last >= to;
                    if (c == (kZ | 'j') ? head > to : c == (kRB | 'z') && in && last > to) {
                        next = std::min(next, c == (kZ | 'j') ? head : last);
                    } else if (c == (kZ | 'k') ? last < to : c == (kLB | 'z') && in && head < to) {
                        const u64 at = c == (kZ | 'k') ? last : head;
                        next = next == kNone ? at : std::max(next, at);
                    }
                }
                if (next == kNone) break;
                to = next;
            }
            m.to = ed.buf.line_start(to);
            m.ok = to != line;
            m.jump = true;
            break;
        }
        case kLB | '[':
        case kRB | ']':
        case kLB | ']':
        case kRB | '[': {
            // To a "{" at the start of a line ("[[" back, "]]" on), or a "}" there ("[]" and "][").
            const bool back = (c & kLB) != 0;
            const char want = (c & 0xFF) == (back ? '[' : ']') ? '{' : '}';
            // (Vi's way, which Vim keeps: "]]" after an operator stops at a "}" there too, and takes its line in.)
            const bool both = op_ && !back && want == '{';
            // A newline with the bracket after it, looked for as text.
            Pattern nl_want, nl_close;
            nl_want.text = {'\n', want};
            nl_close.text = {'\n', '}'};
            const u64 here = ed.buf.line_start(line);
            u64 s = here;
            for (u32 i = 0; i < count; ++i) {
                u64 hit = s == 0 && back ? kNone : find(ed.buf, nl_want, s - 1, !back, false);
                if (both) hit = std::min(hit, find(ed.buf, nl_close, s - 1, true, false));
                if (hit == kNone || (!back && hit + 1 >= ed.buf.line_start(n))) {
                    s = back ? 0 : ed.buf.line_start(n - 1);  // (to the first or last line; with more to go, nowhere)
                    if (i + 1 < count) m.ok = false;
                    break;
                }
                s = hit + 1;
            }
            // The line with the "}" is taken in: to the start of the next
            // (if it was the last line, to the start of that, as Vim's
            // cursor ends up there).
            bool past = false;
            if (both && p.at(s) == '}') {
                if (ed.buf.line_of(s) + 1 < n) s = ed.buf.line_start(ed.buf.line_of(s) + 1);
                else past = true;
                if (past && s == here) m.ok = false;  // (from that line itself: nowhere, which Neovim gets wrong and stops at, E292)
            }
            const u64 sl = ed.buf.line_of(s);
            m.to = s;
            if (!op_) m.to = first_nonblank(ed, sl);
            else if (!back && want == '{' && !past && sl + 1 == n && ed.line_end(sl) > s) m.to = line_last(ed, sl), m.inclusive = true;  // (the last line: all of it, as Vim has it)
            m.jump = true;
            break;
        }
        case 'n':
        case 'N':
        case '*':
        case '#':
        case kG | '*':
        case kG | '#': {
            const u32 key = c & 0xFF;
            if (key == '*' || key == '#') {
                // The word under the cursor (or the next one on the line), as
                // a whole word; with no word from there on, the signs there
                // (or next), to the next blank, as they stand (as Vim does).
                u64 at = cur;
                const u64 end = ed.line_end(line);
                while (at < end && kind_at(p, at, false) < 2) ++at;
                const bool keyword = at < end;
                if (!keyword)
                    for (at = cur; at < end && kind_at(p, at, false) == 0;) ++at;
                if (at >= end) {
                    message_ = "E348: No string under cursor";
                    return m.ok = false, true;
                }
                const int kind = kind_at(p, at, false);
                u64 lo = at, hi = at;
                while (lo > ed.buf.line_start(line) && kind_at(p, lo - 1, false) == kind) --lo;
                while (hi < end && (keyword ? kind_at(p, hi, false) >= 2 : kind_at(p, hi, false) != 0)) ++hi;
                // (A mark on the sign or space before the word is that character's, not the word's.)
                if (!at_char(ed, p, lo)) lo = ed.next_char(ed.prev_char(lo));
                if (lo >= hi) return m.ok = false, true;
                pattern_ = Pattern{ed.buf.text(lo, hi - lo), ignore_case, keyword && c == key, nullptr, {}};  // (g* and g#: also as part of a longer word)
                search_off_ = {};
                search_forward_ = key == '*';
                ed.move_to(lo, false);
            }
            const bool forward = (key == 'n' || key == '*') ? search_forward_ : (key == '#' ? false : !search_forward_);
            const u64 before = ed.cursor();
            m.ok = search(ed, key == '#' ? false : forward, count);
            m.to = ed.cursor();
            m.jump = true;
            ed.move_to(key == '*' || key == '#' ? cur : before, false);
            break;
        }
        default: return false;
    }
    return true;
}

// The > that ends the tag whose attributes start at text[i]: not one in a
// quoted value, nor in JSX's {...} (`braces`: it has some). npos: there is none.
static size_t tag_end(std::string_view text, size_t i, bool* braces) {
    constexpr size_t kLongest = 16 << 10;  // (a "<" that turns out to be no tag is not followed far)
    const size_t from = i, end = std::min(text.size(), i + kLongest);
    // Past the string that starts at `at`; one not closed on its line (an apostrophe) is none.
    auto past_string = [&](size_t at) {
        for (size_t k = at + 1; k < end && (text[at] == '`' || text[k] != '\n'); ++k) {
            if (text[k] == '\\') ++k;
            else if (text[k] == text[at]) return k;
        }
        return at;
    };
    int depth = 0;
    char before = 0;  // (the last character that is not a blank)
    for (; i < end; ++i) {
        const char c = text[i];
        if (depth == 0 && c == '>') return i;
        if (c == '{') ++depth, *braces = true;
        else if (c == '}' && depth > 0) --depth;
        else if (depth > 0 && c == '/' && text.substr(i, 2) == "/*") i = std::min(text.find("*/", i + 2), end - 1);
        else if (depth > 0 ? c == '"' || c == '\'' || c == '`' : before == '=' && (c == '"' || c == '\'')) {
            if (depth > 0) {
                i = past_string(i);
            } else if (const size_t to = text.find(c, i + 1); to != std::string_view::npos) {  // (a value has no escapes, and may be of several lines)
                i = to;
            }
        }
        if (!std::isspace(static_cast<u8>(c))) before = c;
    }
    *braces = false;
    return text.find('>', from);
}

// The lines indented at least as far as the cursor's, blank ones among them
// but not at the ends ("ii"; a blank line counts as far in as the nearer in
// of the lines round it); the line above them too ("ai"), and the one below
// ("aI"). Each count over one goes out to the block around.
bool Vim::indent_object(Editor& ed, bool around, bool below, u32 count, u64* lo, u64* hi, bool* linewise) {
    const u64 lines = ed.buf.line_count(), line = ed.buf.line_of(ed.cursor());
    u64 first_line = 0, end_line = lines;
    if (u64 a = 0, b = 0; code_around && code_around(ed.cursor(), &a, &b))  // (a cell's code: its own lines)
        first_line = ed.buf.line_of(a), end_line = b >= ed.buf.size() ? lines : ed.buf.line_of(b);
    if (line < first_line || line >= end_line) return false;
    const auto column = [&](u64 l) -> i64 {  // (-1: blank)
        const u64 at = first_nonblank(ed, l);
        return at >= ed.line_end(l) ? -1 : static_cast<i64>(ed.col_between(ed.buf.line_start(l), at));
    };
    // The nearest line that is not blank and less far in than `than`, from
    // `from` on in a direction (kNone: there is none), and the last not blank before it.
    const auto edge = [&](u64 from, bool up, i64 than, u64* last) {
        for (u64 l = from; up ? l-- > first_line : ++l < end_line;) {
            const i64 col = column(l);
            if (col < 0) continue;
            if (col < than) return l;
            *last = l;
        }
        return kNone;
    };
    constexpr i64 kAny = i64{1} << 40;
    i64 col = column(line);
    u64 top = line, bottom = line;
    if (col < 0) {
        u64 unused = 0;
        const u64 a = edge(line, true, kAny, &unused), b = edge(line, false, kAny, &unused);
        if (a == kNone && b == kNone) return false;
        col = std::min(a == kNone ? kAny : column(a), b == kNone ? kAny : column(b));
        top = a == kNone ? b : a, bottom = b == kNone ? a : b;
    }
    u64 above = edge(top, true, col, &top), under = edge(bottom, false, col, &bottom);
    for (u32 i = 1; i < std::max<u32>(1, count); ++i) {
        if (above == kNone && under == kNone) return false;
        col = std::max(above == kNone ? -1 : column(above), under == kNone ? -1 : column(under));
        above = edge(top, true, col, &top), under = edge(bottom, false, col, &bottom);
    }
    if (around) {
        if (above == kNone) return false;  // (nothing it is under)
        top = above;
        if (below && under != kNone) bottom = under;
    }
    *linewise = true;
    *lo = ed.buf.line_start(top);
    *hi = bottom + 1 < lines ? ed.buf.line_start(bottom + 1) : ed.buf.size();
    return true;
}

// The text an object key names around the cursor ("iw", "a(", "ip").
bool Vim::text_object(Editor& ed, u32 c, bool around, u32 count, u64* lo, u64* hi, bool* linewise) {
    count = std::max<u32>(1, count);
    const u64 cur = ed.cursor(), size = ed.buf.size(), line = ed.buf.line_of(cur);
    const u64 ls = ed.buf.line_start(line), le = ed.line_end(line);
    Peek p(ed.buf);
    *linewise = false;
    switch (c) {
        case 'w':
        case 'W': {
            // Vim's current_word(): the word (or the blanks) the cursor is
            // in, for "aw" with the blanks after it (or, if there are none,
            // those before it), and with a count that many more, going on
            // past the ends of lines; with fewer left, nothing.
            const bool big = c == 'W';
            Walk w{ed, p, cur};
            u64 start = cur;
            bool begun = false;  // the first is found
            auto fail = [&] {
                // (The cursor goes where it got to, as in Vim; in Visual
                // mode the selection with it, from where it started.)
                if (visual()) return walked(ed, w, begun ? start : cur, true, false, lo, hi, linewise);
                go(ed, w.at);
                return false;
            };
            back_in_line(w, big);
            start = w.at;
            bool inclusive = true, blanks_before = false;
            if ((w.cls(big) == 0) == around) {
                if (!end_word(w, big, true)) return fail();
            } else {
                fwd_word(w, big);
                if (w.bol()) w.decl();
                else w.left();
                blanks_before = around;
            }
            begun = true;
            for (u32 i = 1; i < count; ++i) {
                inclusive = true;
                if (w.incl() == -1) return fail();
                if (around != (w.cls(big) == 0)) {
                    if (!fwd_word(w, big) && i + 1 < count) return fail();
                    if (!w.left()) inclusive = false;  // (on the next line: up to it)
                } else if (!end_word(w, big, true)) {
                    return fail();
                }
            }
            if (blanks_before && (w.cls(big) != 0 || (w.bol() && !inclusive))) {
                // No blanks after it: the ones before it (not an indent).
                Walk b{ed, p, start};
                if (b.left()) {
                    back_in_line(b, big);
                    if (b.cls(big) == 0 && !b.bol()) start = b.at;
                }
            }
            return walked(ed, w, start, inclusive, !visual(), lo, hi, linewise);
        }
        case 's': {
            // Vim's current_sent(): the sentence the cursor is in (or the
            // blanks before the next), for "as" with the blanks after it
            // (or before it); with a count, that many more, sentences and
            // blanks taken in turn.
            Walk w{ed, p, cur};
            u64 start = cur;
            find_sentence(w, true, 1);
            Walk b{ed, p, cur};
            while (b.white()) b.incl();
            const bool on_blanks = b.at == w.at;  // the cursor was on the blanks before the next sentence
            if (on_blanks) {
                Walk s{ed, p, start};
                first_blank(s);
                start = s.at;
            } else {
                find_sentence(w, false, 1);
                start = w.at;
            }
            const u32 halves = around ? count * 2 : count - (on_blanks ? 1 : 0);
            if (halves > 0) sentences_on(w, halves, true);
            else w.decl();
            if (around) {
                if (on_blanks) {
                    first_blank(w);
                    if (w.white()) w.decl();
                } else if (!w.white()) {
                    Walk s{ed, p, start};
                    first_blank(s);
                    start = s.at;
                }
            }
            if (visual() && start != w.at) return walked(ed, w, start, true, false, lo, hi, linewise);  // (Visual mode: up to the cursor, with it)
            if (visual()) {
                // Stuck where it began ("is" on a blank before a sentence):
                // as Vim does, on (or back) from where Visual mode began instead.
                Walk to{ed, p, start};
                u32 times = around ? count * 2 : count;
                if (start < cur) {
                    bool at_start = true;
                    while (b.at < to.at) {
                        if (!b.white()) {
                            at_start = false;
                            break;
                        }
                        if (b.incl() == -1) break;
                    }
                    if (!at_start) {
                        find_sentence(to, false, 1);
                        if (to.at == start) at_start = true;
                        else find_sentence(to, true, 1);
                    }
                    while (times--) {
                        if (at_start) first_blank(to);
                        if (!at_start || (!around && !to.white())) find_sentence(to, false, 1);
                        at_start = !at_start;
                    }
                } else {
                    b.incl();
                    bool at_start = true;
                    if (b.at != to.at) {
                        at_start = false;
                        while (b.at < to.at) {
                            if (!b.white()) {
                                at_start = true;
                                break;
                            }
                            if (b.incl() == -1) break;
                        }
                        if (at_start) find_sentence(to, false, 1);
                        else to.at = start;
                    }
                    sentences_on(to, times, at_start);
                }
                return walked(ed, to, cur, true, false, lo, hi, linewise);
            }
            const bool inclusive = w.incl() == -1;  // (the line break after it, if there is one)
            return walked(ed, w, start, inclusive, true, lo, hi, linewise);
        }
        case 't': {
            // The tags around the cursor, "<a ...>" to "</a>". Looked for in
            // the text near by: tags are paired off as they close, and the
            // innermost pair the cursor is in is the one (the count-th, going out).
            constexpr u64 kSpan = 256 << 10;
            const u64 from = cur > kSpan ? cur - kSpan : 0;
            const std::string text = ed.buf.text(from, std::min(size, cur + kSpan) - from);
            const size_t at = static_cast<size_t>(cur - from);
            struct Tag {
                size_t a, b;
                std::string_view name;
            };
            std::vector<Tag> open;
            u32 left = count;
            for (size_t i = 0; i < text.size(); ++i) {
                if (text[i] != '<') continue;
                const bool closing = i + 1 < text.size() && text[i + 1] == '/';
                const size_t n0 = i + (closing ? 2 : 1);
                size_t n1 = n0;
                while (n1 < text.size() && (std::isalnum(static_cast<u8>(text[n1])) || std::strchr("-_:.", text[n1]))) ++n1;
                if (n1 == n0 || !text[n1 - 1]) continue;  // a "<" that starts no tag
                if (!closing && n1 < text.size() && !std::strchr(" \t\r\n/><", text[n1])) continue;  // ("i<n;" is none either)
                bool braces = false;
                const size_t gt = closing ? text.find('>', n1) : tag_end(text, n1, &braces);
                if (gt == std::string::npos) break;
                const std::string_view name(text.data() + n0, n1 - n0);
                if (closing) {
                    // It closes the nearest one open of that name. (Those opened after that one had no end.)
                    for (size_t k = open.size(); k-- > 0;) {
                        if (open[k].name != name) continue;
                        if (open[k].a <= at && at <= gt && --left == 0) {
                            *lo = from + (around ? open[k].a : open[k].b);
                            *hi = from + (around ? gt + 1 : i);
                            return true;
                        }
                        open.resize(k);
                        break;
                    }
                } else if (text[gt - 1] != '/') {  // ("<br/>" stands alone)
                    open.push_back({i, gt + 1, name});
                }
                if (!braces) i = gt;  // (else on inside them: tags in an attribute's {...} pair off too)
            }
            return false;
        }
        case '(': case ')': case 'b':
        case '[': case ']':
        case '{': case '}': case 'B':
        case '<': case '>': {
            const char open = c == '(' || c == ')' || c == 'b' ? '(' : c == '[' || c == ']' ? '[' : c == '<' || c == '>' ? '<' : '{';
            const char close = open == '(' ? ')' : open == '[' ? ']' : open == '<' ? '>' : '}';
            constexpr u64 kFar = 4 << 20;
            // Back to the bracket that opens around the cursor (with a count: around that, and so on), forward to the one that closes it.
            u64 a = kNone;
            int depth = 0;
            u64 from = cur;
            for (u32 round = 0; round < count; ++round) {
                a = kNone;
                depth = 0;
                for (u64 i = from, steps = 0; steps < kFar; ++steps) {
                    const char ch = static_cast<char>(p.at(i));
                    if (ch == close && (i != cur || round > 0)) ++depth;
                    else if (ch == open && depth-- == 0) {
                        a = i;
                        break;
                    }
                    if (i == 0) break;
                    --i;
                }
                if (a == kNone || (round + 1 < count && a == 0)) {
                    a = kNone;
                    break;
                }
                from = a - 1;
            }
            u64 b = kNone;
            depth = 0;
            for (u64 i = a + 1, steps = 0; a != kNone && i < size && steps < kFar; ++i, ++steps) {
                const char ch = static_cast<char>(p.at(i));
                if (ch == open) ++depth;
                else if (ch == close && depth-- == 0) {
                    b = i;
                    break;
                }
            }
            // B in a language whose words pair (SystemVerilog's begin and
            // end): those words' block where it is nearer in than the braces.
            if (u64 o = 0, oe = 0, cl = 0, ce = 0; c == 'B' && word_block && word_block(cur, count, &o, &oe, &cl, &ce) && (b == kNone || o > a)) {
                *lo = around ? o : oe;
                *hi = around ? ce : cl;
                if (!around) {
                    // (what is inside on lines of its own: those lines, whole; the open word's label, `begin : name`, left with it)
                    const u64 ol = ed.buf.line_of(oe), cl_line = ed.buf.line_of(cl);
                    std::string rest = ed.buf.text(oe, ed.line_end(ol) - oe);
                    std::erase_if(rest, [](char x) { return x == ' ' || x == '\t'; });
                    const bool label = rest.starts_with(':') && rest.size() > 1 && std::ranges::all_of(rest.substr(1), [](char x) { return std::isalnum(static_cast<unsigned char>(x)) || x == '_'; });
                    if ((rest.empty() || label) && first_nonblank(ed, cl_line) == cl && ol + 1 < cl_line) {
                        *lo = ed.buf.line_start(ol + 1);
                        *hi = ed.buf.line_start(cl_line);
                        *linewise = true;
                    }
                }
                return true;
            }
            if (a == kNone || b == kNone) return false;
            if (around) {
                *lo = a;
                *hi = b + 1;
            } else {
                *lo = a + 1;
                *hi = b;
                // A block on lines of its own: what is inside is those lines, whole.
                if (p.at(a + 1) == '\n' && first_nonblank(ed, ed.buf.line_of(b)) == b && ed.buf.line_start(ed.buf.line_of(b)) > a + 2) {
                    *lo = a + 2;
                    *hi = ed.buf.line_start(ed.buf.line_of(b));
                    *linewise = true;
                }
            }
            return true;
        }
        case '"':
        case '\'':
        case '`': {
            // Quotes pair off from the start of the line: the pair around the
            // cursor, or the next pair after it.
            const std::string text = ed.buf.text(ls, le - ls);
            const size_t at = static_cast<size_t>(cur - ls);
            size_t a = std::string::npos, b = std::string::npos;
            for (size_t i = 0; i < text.size(); ++i) {
                if (text[i] == '\\') {
                    ++i;
                    continue;
                }
                if (text[i] != static_cast<char>(c)) continue;
                if (a == std::string::npos) {
                    a = i;
                } else {
                    b = i;
                    if (b >= at) break;
                    a = b = std::string::npos;
                }
            }
            if (a == std::string::npos || b == std::string::npos) return false;
            if (around) {
                size_t e = b + 1;
                while (e < text.size() && (text[e] == ' ' || text[e] == '\t')) ++e;
                e = std::max(b + 1, keep_marked(text, e));
                if (e == b + 1)
                    while (a > 0 && (text[a - 1] == ' ' || text[a - 1] == '\t')) --a;
                *lo = ls + a;
                *hi = ls + e;
            } else {
                *lo = ls + a + 1;
                *hi = ls + b;
            }
            return true;
        }
        case 'f':
        case 'c': {
            // A function (af, if) or a class (ac, ic) as the syntax tree has
            // it: the count-th around the cursor, or with the cursor in
            // none, the next one after it.
            if (!scopes) return false;
            std::vector<Scope> all;
            scopes(&all);
            auto fits = [&](u8 k) { return c == 'f' ? k == 6 || k == 9 || k == 12 : k == 5 || k == 10 || k == 11 || k == 23; };
            std::vector<const Scope*> in;
            for (const Scope& s : all)
                if (fits(s.kind) && s.start <= cur && cur < s.end) in.push_back(&s);
            std::ranges::stable_sort(in, [](const Scope* x, const Scope* y) { return x->end - x->start < y->end - y->start; });  // (the innermost first)
            if (in.size() >= count) return scope_object(ed, *in[count - 1], around, lo, hi, linewise);
            if (!in.empty() || count > 1) return false;
            for (const Scope& s : all)
                if (fits(s.kind) && s.start > cur) return scope_object(ed, s, around, lo, hi, linewise);
            return false;
        }
        case 'i':
        case 'I': return indent_object(ed, around, c == 'I', count, lo, hi, linewise);
        case 'a': return argument_object(ed, around, count, lo, hi);
        case 'n': {
            // The syntax tree's node: an, the smallest around the cursor
            // (in Visual mode, around what is selected and larger than it);
            // in, in Visual mode, the largest inside what is selected.
            if (!nodes_around) return false;
            u64 a = cur, b = std::min(cur + 1, size);
            if (visual()) visual_range(ed, &a, &b);
            std::vector<std::pair<u64, u64>> nodes;
            const bool grow = around || !visual();
            if (!nodes_around(a, grow ? b : std::min(a + 1, b), &nodes) || nodes.empty()) return false;
            const std::pair<u64, u64>* pick = nullptr;
            if (grow) {
                u32 left = count;
                for (const auto& nd : nodes)
                    if (nd.first <= a && nd.second >= b && (nd.second - nd.first > b - a || !visual()) && --left == 0) {
                        pick = &nd;
                        break;
                    }
            } else if (!node_history_.empty() && node_history_.back().first >= a && node_history_.back().second <= b && node_history_.back() != std::pair{a, b}) {
                pick = &node_history_.back();  // (back to what "an" grew from)
            } else {
                for (const auto& nd : nodes)
                    if (nd.first >= a && nd.second <= b && nd.second - nd.first < b - a) pick = &nd;
            }
            if (!pick || pick->second <= pick->first) return false;
            const std::pair<u64, u64> to = *pick;
            if (visual() && grow) node_history_.push_back({a, b});
            else if (visual() && !node_history_.empty() && node_history_.back() == to) node_history_.pop_back();
            if (node_history_.size() > 64) node_history_.erase(node_history_.begin());
            *lo = to.first;
            *hi = to.second;
            return true;
        }
        case 'p': {
            const u64 n = lines_of(ed);
            auto blank = [&](u64 l) { return first_nonblank(ed, l) == ed.line_end(l); };  // (only blanks, or nothing: Vim's linewhite())
            // Vim's current_par(): the paragraph (or the empty lines) the
            // cursor is in, for "ap" with the empty lines after it (or, if
            // there are none, those before it); with a count, that many
            // more, a paragraph and its empty lines at a time for "ap"; with
            // fewer left, nothing.
            const bool on_blank = blank(line);
            u64 a = line;
            while (a > 0 && blank(a - 1) == on_blank) --a;
            i64 b = static_cast<i64>(a);
            while (static_cast<u64>(b) < n && blank(static_cast<u64>(b))) ++b;
            --b;
            auto empty_after = [&](i64 l) { return static_cast<u64>(l + 1) < n && blank(static_cast<u64>(l + 1)); };
            for (u32 i = count - (!around && on_blank ? 1 : 0); i-- > 0;) {
                if (static_cast<u64>(b + 1) == n) return false;
                const bool to_blanks = !around && empty_after(b);  // ("2ip" on the last line of one: the empty lines are the second)
                if (around || !to_blanks) {
                    ++b;
                    while (static_cast<u64>(b + 1) < n && !blank(static_cast<u64>(b + 1))) ++b;
                }
                if (i == 0 && on_blank && around) break;
                if (around || to_blanks)
                    while (empty_after(b)) ++b;
            }
            const u64 last = static_cast<u64>(b);
            if (!on_blank && around && !blank(last))
                while (a > 0 && blank(a - 1)) --a;
            *lo = ed.buf.line_start(a);
            *hi = last + 1 < ed.buf.line_count() ? ed.buf.line_start(last + 1) : size;
            *linewise = true;
            return true;
        }
        default: return false;
    }
}

// A definition as a text object. Around: all of it, its lines whole if
// it has them to itself. Inside: its body, between its braces (the lines
// between, where they are on lines of their own), or for a language
// without them (Python, Lua) the lines under its header, its closing line
// ("end") left out.
namespace {

// The next token of code; a quote that nothing closes (an apostrophe in
// JSX's text, a string being typed) is a sign, and what is after it is read.
CodeToken next_token(CodeLexer& lex, std::string_view text) {
    CodeToken t = lex.next();
    if (t.kind != CodeToken::kString) return t;
    const char last = text[t.e - 1];
    if (t.e - t.s > 1 && (last == '"' || last == '\'' || last == '`')) return t;
    t.kind = CodeToken::kSign;
    t.e = t.s + 1;
    lex.skip_to(t.e);
    return t;
}

}  // namespace

bool Vim::scope_object(Editor& ed, const Scope& s, bool around, u64* lo, u64* hi, bool* linewise) {
    const u64 size = ed.buf.size(), a = std::min(s.start, size), b = std::min(s.end, size);
    if (b <= a) return false;
    Peek p(ed.buf);
    const u64 la = ed.buf.line_of(a), lb = ed.buf.line_of(b - 1), lines = ed.buf.line_count();
    auto next_line = [&](u64 l) { return l + 1 < lines ? ed.buf.line_start(l + 1) : size; };
    if (around) {
        u64 after = b;
        while (after < ed.line_end(lb) && (p.at(after) == ' ' || p.at(after) == '\t')) ++after;
        // (In a cell of a note, a quote's marks before it are no code of the line's.)
        u64 before = first_nonblank(ed, la), cell_lo = 0, cell_hi = 0;
        if (before < a && p.at(before) == '>' && code_around && code_around(a, &cell_lo, &cell_hi))
            while (before < a && (p.at(before) == '>' || p.at(before) == ' ' || p.at(before) == '\t')) ++before;
        if (before == a && after == ed.line_end(lb)) {
            *lo = ed.buf.line_start(la);
            *hi = next_line(lb);
            *linewise = true;
        } else {
            *lo = a;
            *hi = b;
        }
        return true;
    }
    // Where its header ends: at a "{" outside its brackets, a ":" ending a
    // line (Python), or the end of a line outside them that no "{" follows.
    // (Read as its language's strings, characters and comments go: Rust's 'a
    // opens nothing, and a brace in a string is none.)
    const std::string text = ed.buf.text(a, std::min(b + 1, size) - a);
    CodeLexer lex(text, *code, std::max(s.name_at, a) - a);
    int depth = 0;
    u64 open = kNone, head = kNone;
    constexpr u64 kFar = 1 << 16;
    for (CodeToken t = next_token(lex, text); t.kind != CodeToken::kEnd && a + t.s < b && t.s < kFar; t = next_token(lex, text)) {
        const u64 i = a + t.s;
        const u8 ch = t.kind == CodeToken::kSign ? p.at(i) : 0;
        if (ch == '(' || ch == '[') {
            ++depth;
        } else if (ch == ')' || ch == ']') {
            if (depth > 0) --depth;
        } else if (depth == 0 && ch == '{') {
            open = i;
            break;
        } else if (depth == 0 && ch == ':' && p.at(i + 1) != ':' && (i == 0 || p.at(i - 1) != ':')) {
            u64 j = i + 1;
            while (j < b && (p.at(j) == ' ' || p.at(j) == '\t' || p.at(j) == '\r')) ++j;
            if (j >= b || p.at(j) == '\n' || p.at(j) == '#') {
                head = i;
                break;
            }
        } else if (depth == 0 && t.kind == CodeToken::kNewline) {
            u64 j = a + t.e;
            while (j < b && (p.at(j) == ' ' || p.at(j) == '\t' || p.at(j) == '\r' || p.at(j) == '\n')) ++j;
            if (j >= b || p.at(j) != '{') {
                head = i;
                break;
            }
        }
    }
    if (open != kNone) {
        u64 close = kNone;
        depth = 0;
        lex.skip_to(open + 1 - a);
        for (CodeToken t = next_token(lex, text); t.kind != CodeToken::kEnd; t = next_token(lex, text)) {
            if (t.kind != CodeToken::kSign) continue;
            if (text[t.s] == '{') ++depth;
            else if (text[t.s] == '}' && depth-- == 0) {
                close = a + t.s;
                break;
            }
        }
        if (close == kNone) {  // (a brace in what is no string by those rules, a pattern: the last one of what the syntax tree has)
            const size_t last = text.find_last_not_of(" \t\r\n;,)");
            if (last == std::string::npos || text[last] != '}' || a + last <= open) return false;
            close = a + last;
        }
        const u64 lo_line = ed.buf.line_of(open), hi_line = ed.buf.line_of(close);
        if (hi_line > lo_line + 1 && first_nonblank(ed, hi_line) == close && first_nonblank(ed, lo_line + 1) <= ed.line_end(lo_line + 1)) {
            u64 rest = open + 1;
            while (rest < ed.line_end(lo_line) && (p.at(rest) == ' ' || p.at(rest) == '\t')) ++rest;
            if (rest == ed.line_end(lo_line)) {
                *lo = ed.buf.line_start(lo_line + 1);
                *hi = ed.buf.line_start(hi_line);
                *linewise = true;
                return true;
            }
        }
        u64 x = open + 1, y = close;
        while (x < y && std::isspace(p.at(x))) ++x;
        while (y > x && std::isspace(p.at(y - 1))) --y;
        if (y <= x) return false;
        *lo = x;
        *hi = y;
        return true;
    }
    if (head == kNone) return false;
    const u64 hl = ed.buf.line_of(head);
    u64 last = lb;
    auto cols = [&](u64 l) { return ed.col_between(ed.buf.line_start(l), first_nonblank(ed, l)); };
    if (last > hl + 1 && cols(last) <= cols(hl)) --last;  // (its "end", as far in as its header)
    if (last <= hl) return false;
    *lo = ed.buf.line_start(hl + 1);
    *hi = next_line(last);
    *linewise = true;
    return true;
}

// An argument, between the commas of the round or square brackets around
// the cursor (with a count, the brackets around those): inside, it alone;
// around, with the comma after it and the blanks up to the next, or for
// the last, the comma before it.
bool Vim::argument_object(Editor& ed, bool around, u32 count, u64* lo, u64* hi) {
    const u64 cur = ed.cursor(), size = ed.buf.size();
    Peek p(ed.buf);
    constexpr u64 kFar = 1 << 20;
    auto opener = [](u8 ch) { return ch == '(' || ch == '[' || ch == '{'; };
    auto closer = [](u8 ch) { return ch == ')' || ch == ']' || ch == '}'; };
    u64 a = kNone;
    u64 from = cur;
    for (u32 round = 0; round < count; ++round) {
        int depth = 0;
        a = kNone;
        u64 i = from;
        if (round == 0 && closer(p.at(i))) {
            if (i == 0) return false;
            --i;
        } else if (round > 0) {
            if (from == 0) return false;
            i = from - 1;
        }
        for (u64 steps = 0; steps < kFar; ++steps) {
            const u8 ch = p.at(i);
            if (closer(ch)) {
                ++depth;
            } else if (opener(ch) && depth-- == 0) {
                if (ch != '{') a = i;
                break;  // (a block's brace: not in an argument list)
            }
            if (i == 0) break;
            --i;
        }
        if (a == kNone) return false;
        from = a;
    }
    // Its commas, outside brackets and strings inside it.
    std::vector<u64> seps{a};
    u64 b = kNone;
    const std::string text = ed.buf.text(a, std::min(size - a, kFar));
    CodeLexer lex(text, *code, 1);
    int depth = 0;
    for (CodeToken t = next_token(lex, text); t.kind != CodeToken::kEnd && b == kNone; t = next_token(lex, text)) {
        if (t.kind != CodeToken::kSign) continue;
        const u8 ch = static_cast<u8>(text[t.s]);
        if (opener(ch)) ++depth;
        else if (closer(ch) && depth-- == 0) b = a + t.s;
        else if (ch == ',' && depth == 0) seps.push_back(a + t.s);
    }
    if (b == kNone) return false;
    seps.push_back(b);
    size_t k = 0;
    while (k + 2 < seps.size() && seps[k + 1] <= cur) ++k;
    auto trim = [&](u64 x, u64 y, u64* t0, u64* t1) {
        while (x < y && std::isspace(p.at(x))) ++x;
        while (y > x && std::isspace(p.at(y - 1))) --y;
        *t0 = x;
        *t1 = y;
    };
    u64 t0, t1;
    trim(seps[k] + 1, seps[k + 1], &t0, &t1);
    if (t1 <= t0) return false;
    *lo = t0;
    *hi = t1;
    if (!around) return true;
    if (k + 2 < seps.size()) {  // (a comma after it: that, and the blanks up to the next)
        u64 n0, n1;
        trim(seps[k + 1] + 1, seps[k + 2], &n0, &n1);
        *hi = n1 > n0 ? n0 : seps[k + 1] + 1;
    } else if (k > 0) {  // (the last: the comma before it, from the end of the one before)
        u64 n0, n1;
        trim(seps[k - 1] + 1, seps[k], &n0, &n1);
        *lo = n1 > n0 ? n1 : seps[k];
    }
    return true;
}

// ---- surround and exchange

namespace {

// The pair a character stands for around text: an opening bracket with a
// blank inside each side, a closing one (or b, B, r, a) without, a quote
// or a sign as itself on both sides. False: no pair (a letter, say).
bool surround_pair(u32 ch, std::string* open, std::string* close) {
    switch (ch) {
        case '(': *open = "( ", *close = " )"; return true;
        case '[': *open = "[ ", *close = " ]"; return true;
        case '{': *open = "{ ", *close = " }"; return true;
        case ')': case 'b': *open = "(", *close = ")"; return true;
        case ']': case 'r': *open = "[", *close = "]"; return true;
        case '}': case 'B': *open = "{", *close = "}"; return true;
        case '>': case 'a': *open = "<", *close = ">"; return true;
        default: break;
    }
    if (ch < 0x80 && std::ispunct(static_cast<int>(ch))) {
        *open = *close = std::string(1, static_cast<char>(ch));
        return true;
    }
    return false;
}

}  // namespace

// ---- edits by structure (structedit.hpp)

void Vim::around(const Editor& ed, u64 cur, Around* a) const {
    constexpr u64 kWhole = 8u << 20, kReach = 2u << 20;
    const u64 size = ed.buf.size();
    u64 hi = size;
    if (code_around && code_around(cur, &a->base, &hi)) {
        // (a cell of a note: its own lines)
    } else if (size > kWhole) {
        a->base = ed.buf.line_start(ed.buf.line_of(cur > kReach ? cur - kReach : 0));
        hi = ed.line_end(ed.buf.line_of(std::min(cur + kReach, size)));
    }
    a->text = ed.buf.text(a->base, hi - a->base);
    a->in.text = a->text;
    a->in.cur = cur - a->base;
    a->in.style = code;
    a->in.shift = shift;
    a->in.nl = line_break(ed);
    if (statements)
        a->in.statements = [this, base = a->base, end = hi](u64 at, std::vector<CodeStatements>* out) {
            if (!statements(at + base, out)) return false;
            for (CodeStatements& b : *out) {  // (of a huge file, those in what was read)
                std::erase_if(b.items, [&](const CodeStatements::Item& i) { return i.s < base || i.e > end; });
                for (CodeStatements::Item& i : b.items) i.s -= base, i.e -= base;
            }
            return true;
        };
}

bool Vim::carry_out(Editor& ed, const StructPlan& p, u64 base) {
    if (!p.ok) {
        message_ = p.why;
        failed_ = true;
        return false;
    }
    ed.begin_group();
    ed.replace(base + p.lo, base + p.hi, p.with);
    ed.end_group();
    changing_ = true;
    go(ed, base + p.cursor);
    return true;
}

bool Vim::structure(Editor& ed, StructEdit what, u32 count, u64 lo, u64 hi, std::string_view header) {
    message_.clear();
    if (refuse()) return false;
    bool any = false;
    ed.begin_group();
    for (u32 i = 0; i < std::max<u32>(1, count); ++i) {
        Around a;
        around(ed, std::min(ed.cursor(), ed.buf.size()), &a);
        StructPlan p;
        switch (what) {
            case StructEdit::kNext: p = swap_items(a.in, true); break;
            case StructEdit::kPrevious: p = swap_items(a.in, false); break;
            case StructEdit::kSplit: p = split_or_join(a.in); break;
            case StructEdit::kBlock: p = block_add(a.in, lo - a.base, hi - a.base, header); break;
            case StructEdit::kUnblock: p = block_remove(a.in, count); break;
            case StructEdit::kFormat:
                if (hi <= lo) {
                    if (p = string_to_format(a.in); p.ok) break;
                    bool lines = false;
                    if (format_keys(ed) != "ysiwF" || !text_object(ed, 'w', false, 1, &lo, &hi, &lines)) break;
                }
                p = format_add(a.in, lo - a.base, hi - a.base);
                break;
        }
        if (any && !p.ok) break;  // (as far as it goes)
        if (!carry_out(ed, p, a.base)) break;
        any = true;
        if (what != StructEdit::kNext && what != StructEdit::kPrevious) break;
    }
    ed.end_group();
    return any;
}

std::string Vim::format_keys(const Editor& ed) const {
    Around a;
    around(ed, std::min(ed.cursor(), ed.buf.size()), &a);
    CodeLexer lex(a.text, *code);
    for (CodeToken k = lex.next(); k.kind != CodeToken::kEnd && k.s <= a.in.cur; k = lex.next())
        if (k.kind == CodeToken::kString && a.in.cur < k.e) return std::string("cs") + (a.text[k.e - 1] == '\'' ? '\'' : '"') + "F";
    return "ysiwF";
}

// The pair goes around the text an operator went over (surround_.lo to
// .hi): on lines of their own for whole lines (and with yS a level in).
void Vim::surround_add(Editor& ed, u32 ch) {
    std::string open, close;
    if (ch == 'e' || ch == 'F') {  // (a block, a string that takes values: the language's)
        if (refuse()) return;
        Around a;
        around(ed, std::min(surround_.lo, ed.buf.size()), &a);
        const u64 lo = a.in.cur, hi = std::max(lo, std::min<u64>(surround_.hi - a.base, a.text.size()));
        carry_out(ed, ch == 'e' ? block_add(a.in, lo, hi, surround_.name) : format_add(a.in, lo, hi), a.base);
        return;
    }
    if (ch == 't' || ch == 'f') {
        if (surround_.name.empty()) return;
        if (ch == 't') {
            const size_t sp = surround_.name.find(' ');
            open = "<" + surround_.name + ">";
            close = "</" + surround_.name.substr(0, sp) + ">";
        } else {
            open = surround_.name + "(";
            close = ")";
        }
    } else if (!surround_pair(ch, &open, &close)) {
        return;
    }
    if (refuse()) return;
    const u64 lo = std::min(surround_.lo, ed.buf.size()), hi = std::min(surround_.hi, ed.buf.size());
    ed.begin_group();
    if (surround_.own_lines) {
        // On lines of their own, as far in as the first line; with yS the
        // text a level in from them.
        while (!open.empty() && open.back() == ' ') open.pop_back();
        while (!close.empty() && close.front() == ' ') close.erase(0, 1);
        const u64 l0 = ed.buf.line_of(lo), l1 = ed.buf.line_of(hi > lo ? hi - 1 : lo);
        const std::string ind = indent_of(ed, l0), nl = line_break(ed);
        Peek pk(ed.buf);
        u64 tail = ed.line_end(l1);
        while (tail > hi && (pk.at(tail - 1) == ' ' || pk.at(tail - 1) == '\t')) --tail;
        const bool whole = lo <= first_nonblank(ed, l0) && hi >= tail;
        if (whole) {
            ed.replace(ed.line_end(l1), ed.line_end(l1), nl + ind + close);
            if (surround_.indent)
                for (u64 l = l1 + 1; l-- > l0;)
                    if (ed.line_end(l) > ed.buf.line_start(l)) ed.replace(ed.buf.line_start(l), ed.buf.line_start(l), shift);
            ed.replace(ed.buf.line_start(l0), ed.buf.line_start(l0), ind + open + nl);
        } else {
            std::string text = ed.buf.text(lo, hi - lo);
            if (surround_.indent) {
                std::string in = ind + shift;
                for (size_t at = text.find('\n'); at != std::string::npos; at = text.find('\n', at + 1 + in.size())) text.insert(at + 1, in);
                text = open + nl + in + text + nl + ind + close;
            } else {
                text = open + text + close;
            }
            ed.replace(lo, hi, text);
        }
    } else {
        ed.replace(hi, hi, close);
        ed.replace(lo, lo, open);
    }
    ed.end_group();
    changing_ = true;
    go(ed, surround_.own_lines ? first_nonblank(ed, ed.buf.line_of(lo)) : lo);
}

// What is around the cursor for ds and cs: the bytes of its opening part
// and of its closing part. A bracket typed as it opens takes the blanks
// inside along; a tag (t) is its two tags; f is a function call, its name
// and brackets.
bool Vim::surround_find(Editor& ed, u32 ch, u32 count, u64* olo, u64* ohi, u64* clo, u64* chi) {
    if (ch == 'F') {
        Around a;
        around(ed, ed.cursor(), &a);
        if (!format_find(a.in, olo, ohi, clo, chi)) return false;
        for (u64* x : {olo, ohi, clo, chi}) *x += a.base;
        return true;
    }
    u32 obj = ch;
    switch (ch) {
        case 'r': obj = '['; break;
        case 'a': obj = '<'; break;
        case 'f': obj = '('; break;
        default: break;
    }
    const bool quote = ch == '"' || ch == '\'' || ch == '`';
    if (!quote && !std::strchr("()[]{}<>bBtf", static_cast<int>(obj))) return false;
    u64 lo, hi, ilo, ihi;
    bool lw = false;
    Peek p(ed.buf);
    if (quote || ch == 't') {
        if (!text_object(ed, obj, false, count, &ilo, &ihi, &lw)) return false;
        if (ch == 't') {
            if (!text_object(ed, obj, true, count, &lo, &hi, &lw)) return false;
            // (Inside a tag on lines of its own is those lines: back to just after the opening tag, up to the closing one.)
            if (lw) {
                ilo = lo;
                while (ilo < hi && p.at(ilo) != '>') ++ilo;
                ++ilo;
                ihi = hi;
                while (ihi > ilo && p.at(ihi - 1) != '<') --ihi;
                --ihi;
            }
        } else {
            if (ilo == 0 || p.at(ilo - 1) != ch || p.at(ihi) != ch) return false;
            lo = ilo - 1;
            hi = ihi + 1;
        }
        *olo = lo, *ohi = ilo, *clo = ihi, *chi = hi;
        return true;
    }
    if (!text_object(ed, obj, true, count, &lo, &hi, &lw) || hi < lo + 2) return false;
    *olo = lo, *ohi = lo + 1, *clo = hi - 1, *chi = hi;
    if (ch == '(' || ch == '[' || ch == '{') {  // (the blanks inside go too)
        while (*ohi < *clo && (p.at(*ohi) == ' ' || p.at(*ohi) == '\t')) ++*ohi;
        while (*clo > *ohi && (p.at(*clo - 1) == ' ' || p.at(*clo - 1) == '\t')) --*clo;
    }
    if (ch == 'f') {  // (the function's name before the bracket)
        u64 a = lo;
        while (a > 0 && (kind_at(p, a - 1, false) >= 2 || p.at(a - 1) == '.' || p.at(a - 1) == ':')) --a;
        if (a == lo) return false;
        *olo = a;
    }
    return true;
}

// cs: what is around (surround_.from, the count in .lo) changed to `ch`
// (to_new: with 't' or 'f', the name typed).
void Vim::surround_change(Editor& ed, u32 ch, bool to_new) {
    (void)to_new;
    std::string open, close;
    const char from = surround_.from;
    auto quote = [](u32 c) { return c == '"' || c == '\'' || c == '`'; };
    if (ch == 'F' && !quote(static_cast<u8>(from)) && from != 'e') open = code->format_open, close = code->format_close;
    if ((ch == 'e' && from == 'e') || (ch == 'F' && open.empty()) || (from == 'F' && quote(ch))) {
        if (refuse()) return;
        Around a;
        around(ed, ed.cursor(), &a);
        const u32 count = static_cast<u32>(std::max<u64>(1, surround_.lo));
        carry_out(ed, ch == 'e' ? block_change(a.in, count, surround_.name, {}, {}) : ch == 'F' ? string_to_format(a.in) : format_to_string(a.in, static_cast<char>(ch)), a.base);
        return;
    }
    if (ch == 't' || ch == 'f') {
        if (surround_.name.empty()) return;
        if (ch == 't') {
            open = "<" + surround_.name + ">";
            close = "</" + surround_.name.substr(0, surround_.name.find(' ')) + ">";
        } else {
            open = surround_.name + "(";
            close = ")";
        }
    } else if (ch != 'e' && ch != 'F' && !surround_pair(ch, &open, &close)) {
        return;
    }
    if (refuse()) return;
    if (from == 'e') {
        Around a;
        around(ed, ed.cursor(), &a);
        carry_out(ed, block_change(a.in, static_cast<u32>(std::max<u64>(1, surround_.lo)), {}, open, close), a.base);
        return;
    }
    u64 olo, ohi, clo, chi;
    if (!surround_find(ed, static_cast<u8>(surround_.from), static_cast<u32>(std::max<u64>(1, surround_.lo)), &olo, &ohi, &clo, &chi)) {
        failed_ = true;
        return;
    }
    if (ch == 'e') {
        Around a;
        around(ed, ed.cursor(), &a);
        carry_out(ed, pair_to_block(a.in, olo - a.base, ohi - a.base, clo - a.base, chi - a.base), a.base);
        return;
    }
    ed.begin_group();
    ed.replace(clo, chi, close);
    ed.replace(olo, ohi, open);
    ed.end_group();
    changing_ = true;
    go(ed, olo);
}

// cx the second time: the text marked first and this one change places.
// One inside the other: the larger becomes the smaller. Crossing: neither.
void Vim::exchange(Editor& ed, u64 lo, u64 hi) {
    exchange_.set = false;
    const u64 size = ed.buf.size();
    u64 a0 = std::min(exchange_.lo, size), a1 = std::min(exchange_.hi, size);
    lo = std::min(lo, size), hi = std::min(hi, size);
    const std::string ta = ed.buf.text(a0, a1 - a0), tb = ed.buf.text(lo, hi - lo);
    ed.begin_group();
    if (a0 <= lo && hi <= a1 && (a0 != lo || a1 != hi)) {  // (this one inside the first)
        ed.replace(a0, a1, tb);
        go(ed, a0);
    } else if (lo <= a0 && a1 <= hi && (a0 != lo || a1 != hi)) {
        ed.replace(lo, hi, ta);
        go(ed, lo);
    } else if (a0 < hi && lo < a1) {
        ed.end_group();
        message_ = "Exchange aborted: overlapping text";
        failed_ = true;
        return;
    } else if (a0 < lo) {
        ed.replace(lo, hi, ta);
        ed.replace(a0, a1, tb);
        go(ed, lo + tb.size() - ta.size());
    } else {
        ed.replace(a0, a1, tb);
        ed.replace(lo, hi, ta);
        go(ed, lo);
    }
    ed.end_group();
    changing_ = true;
}

// ---- multiple cursors

// zq{motion}: from the cursor (or the start of what was selected) the
// motion again and again, a cursor at each place it stops, until it stops
// going on, comes round to one it found, or leaves the range.
void Vim::place_by_motion(Editor& ed, u32 c, bool ctrl, u32 count, bool counted) {
    const u64 cur = ed.cursor(), size = ed.buf.size();
    const bool limited = place_lo_ != kNone;
    const u64 lo = limited ? place_lo_ : 0, hi = limited ? place_hi_ : size;
    const bool search = !ctrl && (c == 'n' || c == 'N' || c == '*' || c == '#');
    const bool finds = !ctrl && (c == 'f' || c == 't' || c == 'F' || c == 'T' || c == ';' || c == ',');
    std::vector<u64> at;
    u64 pos = limited ? lo : cur;
    // (The start of the range, or of the text, is a place too, unless the motion looks for a character.)
    if ((limited || cur == 0) && !finds && !search) at.push_back(pos);
    const u32 want = want_col_;
    for (u32 guard = 0; guard < 100000; ++guard) {
        ed.move_to(pos, false);
        Motion m;
        if (!motion(ed, c, ctrl, count, counted, &m) || !m.ok) break;
        const u64 to = m.to;
        if (to == pos || (!search && to < pos) || to >= std::max(hi, lo + 1) || to < lo) break;
        if (std::ranges::find(at, to) != at.end()) break;
        at.push_back(to);
        pos = to;
    }
    want_col_ = want;
    ed.move_to(cur, false);
    place_lo_ = place_hi_ = kNone;
    if (!at.empty()) say(std::to_string(at.size()) + (at.size() == 1 ? " cursor" : " cursors"));
    caret_op(ed, {CaretOp::kAdd, 0, 0, std::move(at)});
}

void Vim::apply_carets(Editor& ed, const std::vector<CaretOp>& ops) {
    for (const CaretOp& op : ops) {
        switch (op.kind) {
            case CaretOp::kToggle: {
                const u64 at = std::min(op.at, ed.buf.size());
                if (op.n != 1 && ed.remove_caret_at(at)) {
                } else if (op.n != 1 && placed_ == at) {
                    placed_ = kNone;
                } else if (op.n != 2) {
                    if (at == ed.cursor()) placed_ = at;
                    else ed.add_caret({at, at, ~0u});
                }
                follow = false;
                break;
            }
            case CaretOp::kAdd: {
                std::vector<Editor::Caret> cs;
                for (const u64 at : op.list)
                    if (at != ed.cursor() && at <= ed.buf.size()) cs.push_back({at, at, ~0u});
                ed.add_carets(cs);
                break;
            }
            case CaretOp::kClear: end_carets(ed); break;
            case CaretOp::kRestore: {
                if (ed.multi() || saved_carets_.empty()) break;
                std::vector<Editor::Caret> cs;
                for (size_t i = 1; i < saved_carets_.size(); ++i) cs.push_back({std::min(saved_carets_[i], ed.buf.size()), std::min(saved_carets_[i], ed.buf.size()), ~0u});
                go(ed, std::min(saved_carets_[0], ed.buf.size()));
                ed.add_carets(cs);
                break;
            }
            case CaretOp::kCounter: {
                // (From the last to the first, so that each number goes in where its caret is.)
                const std::vector<Editor::Caret> all = ed.all_carets();
                ed.begin_group();
                for (size_t i = all.size(); i-- > 0;) {
                    const u64 at = std::min(all[i].cursor, all[i].anchor);
                    ed.replace(at, at, std::to_string(op.n + static_cast<i64>(i)));
                }
                ed.end_group();
                break;
            }
            case CaretOp::kFollow: follow = op.n == 1 ? true : op.n == 2 ? false : !follow; break;
        }
    }
    // A cursor placed where the primary was: one of its own once the primary has moved.
    if (placed_ != kNone && placed_ != ed.cursor()) {
        ed.add_caret({std::min(placed_, ed.buf.size()), std::min(placed_, ed.buf.size()), ~0u});
        placed_ = kNone;
    }
}

void Vim::end_carets(Editor& ed) {
    if (ed.multi() || placed_ != kNone) {
        saved_carets_.assign(1, ed.cursor());
        for (const Editor::Caret& c : ed.carets()) saved_carets_.push_back(c.cursor);
        if (placed_ != kNone) saved_carets_.push_back(placed_);
    }
    ed.clear_carets();
    placed_ = kNone;
    follow = true;
}

// ---- jump labels

// Each place in the lines on screen that the text typed after gs is (in
// either case, unless it has a capital), nearest the cursor first, and a
// letter for each of them: none that comes after the text at any of them,
// so that typing on goes on looking.
void Vim::jump_find(const Editor& ed) {
    labels_.clear();
    if (jump_typed_.empty()) return;
    const u64 lines = ed.buf.line_count(), cur = ed.cursor();
    const u64 l0 = std::min(view_top, lines - 1), l1 = std::min<u64>(view_top + std::max<u32>(view_rows, 1), lines);
    const bool exact = std::ranges::any_of(jump_typed_, [](char x) { return x >= 'A' && x <= 'Z'; });
    auto fold = [&](char x) { return exact ? x : static_cast<char>(std::tolower(static_cast<unsigned char>(x))); };
    std::string want = jump_typed_;
    for (char& x : want) x = fold(x);
    const u64 from = ed.buf.line_start(l0), to = l1 < lines ? ed.buf.line_start(l1) : ed.buf.size();
    std::string text = ed.buf.text(from, std::min<u64>(to - from, 1 << 20));
    for (char& x : text) x = fold(x);
    std::string after;  // (the letters that follow a match: no label)
    for (size_t at = text.find(want); at != std::string::npos; at = text.find(want, at + 1)) {
        if (from + at == cur) continue;  // (where the cursor is already)
        labels_.push_back({from + at, 0});
        if (at + want.size() < text.size()) after += text[at + want.size()];
    }
    std::ranges::stable_sort(labels_, [&](const JumpLabel& x, const JumpLabel& y) {
        const u64 dx = x.at > cur ? x.at - cur : cur - x.at, dy = y.at > cur ? y.at - cur : cur - y.at;
        return dx < dy;
    });
    static constexpr const char* kLetters = "asdfghjklqwertyuiopzxcvbnm";
    size_t next = 0;
    for (JumpLabel& l : labels_) {
        while (kLetters[next] && after.find(kLetters[next]) != std::string::npos) ++next;
        if (!kLetters[next]) break;
        l.label = kLetters[next++];
    }
}

// ---------------------------------------------------------------- operators

// Does an operator to the bytes [lo, hi). Linewise: they are whole lines.
void Vim::operate(Editor& ed, char op, u64 lo, u64 hi, bool linewise) {
    const u64 from = std::exchange(op_from_, kNone);
    if (hi < lo) std::swap(lo, hi);
    const u64 size = ed.buf.size();
    hi = std::min(hi, size);
    if (op == kOpPlace) return;  // (zq with a text object: not a motion to go on with)
    if (op == kOpFold) {  // (asked of the application, which keeps the folds; a file that cannot be changed folds too)
        const u64 first = ed.buf.line_of(lo), last = hi > lo ? ed.buf.line_of(hi - 1) : first;
        requests_.push_back({VimRequest::kFold, {}, 5, false, false, {}, first, last, true});
        return;
    }
    if (op != 'y' && refuse()) return;
    if (op == kOpSurround || op == kOpSurroundLines) {
        surround_.waiting = true;
        surround_.change = false;
        surround_.own_lines = op == kOpSurroundLines || (linewise && !surround_.line_content);
        surround_.indent = op == kOpSurroundLines;
        surround_.lo = lo;
        surround_.hi = hi;
        if (linewise) {  // (whole lines: without the last one's line break, and for yss, without the blanks at either end)
            const u64 l0 = ed.buf.line_of(lo), l1 = hi > lo ? ed.buf.line_of(hi - 1) : l0;
            surround_.lo = surround_.line_content || op == kOpSurroundLines ? first_nonblank(ed, l0) : ed.buf.line_start(l0);
            surround_.hi = ed.line_end(l1);
            if (surround_.line_content || op == kOpSurroundLines) {
                Peek pk(ed.buf);
                while (surround_.hi > surround_.lo && (pk.at(surround_.hi - 1) == ' ' || pk.at(surround_.hi - 1) == '\t')) --surround_.hi;
            }
        }
        surround_.line_content = false;
        return;
    }
    if (op == kOpExchange) {
        if (linewise) {
            const u64 l1 = hi > lo ? ed.buf.line_of(hi - 1) : ed.buf.line_of(lo);
            hi = ed.line_end(l1);
        }
        if (!exchange_.set) {
            exchange_ = {true, lo, hi};
            go(ed, from != kNone ? std::min(from, ed.buf.size()) : lo);
            return;
        }
        exchange(ed, lo, hi);
        return;
    }
    if (op == '!') {
        // The lines it went over, through a command typed next: the command
        // line opened with them as its range (".,.+2!"), as Vim does.
        const u64 here = ed.buf.line_of(ed.cursor()), first = ed.buf.line_of(lo), last = hi > lo ? ed.buf.line_of(hi - 1) : first;
        auto rel = [&](u64 l) { return l == here ? std::string(".") : l > here ? ".+" + std::to_string(l - here) : ".-" + std::to_string(here - l); };
        open_command(ed, ':', (first == last ? rel(first) : rel(first) + "," + rel(last)) + "!", false);
        return;
    }
    if (op == '<' || op == '>' || op == '=' || op == kOpComment || op == kOpFormat) {
        const u64 first = ed.buf.line_of(lo), last = hi > lo ? ed.buf.line_of(hi - 1) : first;
        if (op == '=') reindent(ed, first, last);
        else if (op == kOpFormat) requests_.push_back({VimRequest::kFormat, {}, 0, false, false, {}, first, last, true});
        else if (op == kOpComment) toggle_comment(ed, first, last);
        else operate_lines(ed, op, first, last, true);
        return;
    }
    std::string text = ed.buf.text(lo, hi - lo);
    const bool open_end = linewise && (text.empty() || text.back() != '\n');  // the file's last line, with no newline of its own
    if (open_end) text += line_break(ed);
    const u64 cur = ed.cursor();
    switch (op) {
        case 'y':
            store(reg_, std::move(text), linewise, true, line_break(ed));
            // The cursor goes to where the text starts; over whole lines it keeps its column.
            if (!linewise) go(ed, lo);
            else if (ed.buf.line_of(cur) != ed.buf.line_of(lo)) go(ed, std::min(ed.off_at(ed.buf.line_of(lo), want_col_), line_last(ed, ed.buf.line_of(lo))), true);
            break;
        case 'd': {
            store(reg_, std::move(text), linewise, false, line_break(ed));
            // (Whole lines at the end of the file take the line break before them along.)
            if (open_end && lo > 0) lo = ed.line_end(ed.buf.line_of(lo) - 1);
            if (hi > lo) ed.replace(lo, hi, "");
            changing_ = true;
            if (linewise) {
                // On the line that takes their place, in the column the cursor was in ('startofline' is off).
                const u64 l = std::min(ed.buf.line_of(std::min(lo + (open_end && lo > 0 ? 1 : 0), ed.buf.size())), lines_of(ed) - 1);
                go(ed, std::min(ed.off_at(l, want_col_), line_last(ed, l)), true);
            } else {
                go(ed, lo);
            }
            break;
        }
        case 'c': {
            store(reg_, std::move(text), linewise, false, line_break(ed));
            ed.begin_group();
            if (linewise) {
                // The lines go, one empty line stays, with the indentation the first had.
                const std::string indent = indent_of(ed, ed.buf.line_of(lo));
                const u64 end = open_end ? hi : ed.line_end(ed.buf.line_of(hi - 1));  // (the last line's break stays, "\r" and all)
                ed.replace(lo, end, indent);
                ed.move_to(lo + indent.size(), false);
            } else {
                if (hi > lo) ed.replace(lo, hi, "");
                ed.move_to(lo, false);
            }
            enter_insert(ed, 1);
            auto_indent_ = linewise;
            ed.end_group();  // (the one opened here: Insert mode has its own, around all of it)
            break;
        }
        case '~':
        case 'u':
        case 'U':
        case '?': {
            if (open_end) text.resize(text.size() - std::strlen(line_break(ed)));  // (the line break put on the last line, "\r\n" in a CRLF text)
            const std::string changed = recase(text, op);
            if (changed != text) ed.replace(lo, lo + text.size(), changed);
            changing_ = true;
            // (On whole lines the cursor goes to the start of what the motion
            // went over, the column with it: "g~~" stays where it is.)
            go(ed, linewise && from >= lo && from < ed.buf.size() ? from : lo);
            break;
        }
        default: break;
    }
}

// > and <: one more level of indentation before each line, or one fewer.
void Vim::operate_lines(Editor& ed, char op, u64 line0, u64 line1, bool keep_column) {
    if (refuse()) return;
    line1 = std::min(line1, lines_of(ed) - 1);
    ed.begin_group();
    const u32 width = shift == "\t" ? ed.tab_width : static_cast<u32>(shift.size());
    if (line1 - line0 + 1 > kManyLines && (op == '>' || op == '<')) {
        rewrite_lines(ed, line0, line1, [&](std::string_view line, std::string& out) {
            if (line.empty()) return;  // an empty line stays empty
            size_t k = 0;
            if (op == '>') out += shift;
            else if (line[0] == '\t') k = 1;  // one tab, or as many spaces as a level is wide
            else
                while (k < line.size() && k < width && line[k] == ' ') ++k;
            k = keep_marked(line, k);
            out += line.substr(k);
        });
    }
    for (u64 l = line1 - line0 + 1 > kManyLines ? line0 : line1 + 1; l-- > line0;) {
        const u64 start = ed.buf.line_start(l), end = ed.line_end(l);
        if (end == start) continue;  // an empty line stays empty
        if (op == '>') {
            ed.replace(start, start, shift);
        } else {
            // One tab, or as many spaces as a level is wide.
            Peek p(ed.buf);
            u64 at = start;
            if (p.at(at) == '\t') ++at;
            else
                while (at < end && at - start < width && p.at(at) == ' ') ++at;
            if (at > start && at < end && p.at(at) >= 0x80) at = ed.prev_char(ed.next_char(at));  // (a space with a mark on it stays, with its mark)
            if (at > start) ed.replace(start, at, "");
        }
    }
    ed.end_group();
    changing_ = true;
    // (As an operator the cursor stays in its column on the first line; ":>" puts it on the text.)
    if (keep_column) go(ed, std::min(ed.off_at(line0, want_col_), line_last(ed, line0)), true);
    else go(ed, first_nonblank(ed, line0));
}

// =: each line as far in as the language's rules put it, worked out from
// the code line above (as Enter after it would), a closer ("}", "end") a
// level out. Empty lines lose their blanks. After a line that ends its
// level (Python's return) one already further out than a level stays
// there. Without rules the language server formats the lines, as gq does.
void Vim::reindent(Editor& ed, u64 line0, u64 line1) {
    line1 = std::min(line1, lines_of(ed) - 1);
    if (!indent_rules) {
        requests_.push_back({VimRequest::kFormat, {}, 0, false, false, {}, line0, line1, true});
        return;
    }
    const IndentRules& r = *indent_rules;
    auto cols_of = [&](std::string_view s) {
        u32 cols = 0;
        for (const char c : s) cols = c == '\t' ? (cols / ed.tab_width + 1) * ed.tab_width : cols + 1;
        return cols;
    };
    ed.begin_group();
    for (u64 l = line0; l <= line1; ++l) {
        const u64 start = ed.buf.line_start(l), text = first_nonblank(ed, l), end = ed.line_end(l);
        const std::string now = ed.buf.text(start, text - start);
        std::string want;
        if (text < end) {
            u64 above = l;
            while (above > 0 && first_nonblank(ed, above - 1) == ed.line_end(above - 1)) --above;
            if (above > 0) {
                --above;
                const std::string base = indent_of(ed, above);
                want = indent_after(r, ed, above, ed.line_end(above), base, shift, comment_left);
                if (one_of(r.enders, first_word(code_of(ed, above, ed.line_end(above), comment_left))) && cols_of(now) < cols_of(want)) want = now;  // (out further after a return already: trusted, as Vim's Python rules do)
            }
        }
        if (want != now) ed.replace(start, text, want);
        if (text < end) {
            std::string closer;
            if (closer_indent(r, ed, l, shift, comment_left, &closer)) {
                const u64 s2 = ed.buf.line_start(l);
                ed.replace(s2, first_nonblank(ed, l), closer);
            }
        }
    }
    ed.end_group();
    changing_ = true;
    go(ed, first_nonblank(ed, line0));
    const u64 n = line1 - line0 + 1;
    if (n > 2) message_ = std::to_string(n) + " lines indented ";
}

// Is the line a comment from its first character that is not blank? (Told
// by the markers without the spaces that go with them, so "//x" counts.)
bool Vim::commented(const Editor& ed, u64 line) const {
    const u64 start = ed.buf.line_start(line);
    const std::string text = ed.buf.text(start, ed.line_end(line) - start);
    const std::string_view body = trimmed(text), left = trimmed(comment_left), right = trimmed(comment_right);
    return !body.empty() && body.size() >= left.size() + right.size() && body.starts_with(left) && body.ends_with(right);
}

// gc: makes comments of lines line0..line1, or takes the markers off again
// if every one of them (blank lines aside) is a comment already. The way
// Neovim's own "gc" does it: the markers go in at the smallest indentation
// among the lines, so that they line up, and a blank line gets them without
// the spaces.
void Vim::toggle_comment(Editor& ed, u64 line0, u64 line1) {
    if (comment_left.empty()) {
        message_ = "Option 'commentstring' is empty.";
        return;
    }
    if (refuse()) return;
    line1 = std::min(line1, lines_of(ed) - 1);
    const u64 here = ed.buf.line_of(ed.cursor());
    const std::string_view left = comment_left, right = comment_right, left_bare = trimmed(left), right_bare = trimmed(right);
    auto line_text = [&](u64 l) {
        const u64 start = ed.buf.line_start(l);
        return ed.buf.text(start, ed.line_end(l) - start);
    };
    bool all = true;
    size_t indent = std::string::npos;  // of the least indented line that is not blank
    for (u64 l = line0; l <= line1; ++l) {
        const std::string text = line_text(l);
        const size_t in = text.find_first_not_of(" \t");
        if (in == std::string::npos) continue;
        indent = std::min(indent, in);
        if (all) all = commented(ed, l);
    }
    if (indent == std::string::npos) indent = 0;
    ed.begin_group();
    for (u64 l = line1 + 1; l-- > line0;) {
        const std::string text = line_text(l);
        const size_t in = text.find_first_not_of(" \t");
        std::string now;
        if (!all) {
            if (in == std::string::npos) now = text.substr(0, std::min(indent, text.size())) + std::string(left_bare) + std::string(right_bare);
            else now = text.substr(0, indent) + std::string(left) + text.substr(indent) + std::string(right);
        } else {
            if (in == std::string::npos) continue;
            // The markers as they are put in; failing that, without their spaces.
            std::string_view body = std::string_view(text).substr(in);
            size_t tail = body.size();
            while (tail > 0 && (body[tail - 1] == ' ' || body[tail - 1] == '\t')) --tail;
            const std::string_view trail = body.substr(tail);
            body = body.substr(0, tail);
            std::string_view inner;
            if (body.size() >= left.size() + right.size() && body.starts_with(left) && body.ends_with(right)) inner = body.substr(left.size(), body.size() - left.size() - right.size());
            else if (body.size() >= left_bare.size() + right_bare.size() && body.starts_with(left_bare) && body.ends_with(right_bare)) inner = body.substr(left_bare.size(), body.size() - left_bare.size() - right_bare.size());
            else continue;
            if (trimmed(inner).empty()) now.clear();  // nothing but the markers: an empty line is left
            else now = text.substr(0, in) + std::string(inner) + std::string(trail);
        }
        if (now != text) ed.replace(ed.buf.line_start(l), ed.line_end(l), now);
    }
    ed.end_group();
    changing_ = true;
    // The cursor stays in its column, on the first of the lines (where an operator leaves it).
    (void)here;
    const u64 l = std::min(line0, lines_of(ed) - 1);
    go(ed, std::min(ed.off_at(l, want_col_), line_last(ed, l)), true);
}

void Vim::put(Editor& ed, bool before, u32 count, bool then_after, bool reindent) {
    const auto held = fetch(reg_);
    if (held->text.empty()) {
        message_ = "E353: Nothing in register";
        return;
    }
    if (refuse()) return;
    const u64 point = ed.save_point(), at = ed.cursor();
    put_in(ed, *held, before, count, then_after, reindent, false);
    put_told(ed, point, held, [=, this](Editor& e, const Register& r, bool fit) {
        e.move_to(at, false);
        put_in(e, r, before, count, then_after, reindent, fit);
    });
}

// on_put told; what it makes later is no change of the command under way
// then ("." goes on doing what it did).
void Vim::put_told(Editor& ed, u64 point, const std::shared_ptr<const Register>& what, PutAgain again) {
    if (!on_put) return;
    on_put(ed, point, what, [this, again = std::move(again)](Editor& e, const Register& r, bool fit) {
        const bool changing = changing_;
        again(e, r, fit);
        changing_ = changing;
    });
}

// The bytes [lo, hi), which Visual mode had selected (whole lines, or not),
// with a register's text in their place.
void Vim::put_over(Editor& ed, u64 lo, u64 hi, bool linewise, const Register& r, bool fit) {
    const std::string nl = line_break(ed);  // ("\r\n" in a CRLF text)
    std::string moved;
    if (fit && !r.blockwise) {
        const u64 line = ed.buf.line_of(lo), ls = ed.buf.line_start(line);
        const std::string here = ed.buf.text(ls, ed.line_end(line) - ls);
        const size_t indent = std::min(here.find_first_not_of(" \t"), here.size());
        moved = linewise || r.linewise ? blit::paste_reindent(r.text, std::string_view(here).substr(0, indent), ed.tab_width)
                                       : blit::paste_reindent_at(r.text, here, static_cast<size_t>(lo - ls), ed.tab_width);
    }
    const std::string& text = fit && !r.blockwise ? moved : r.text;
    ed.replace(lo, hi, linewise && !r.linewise ? text + nl : !linewise && r.linewise ? nl + text : text);
    changing_ = true;
    go(ed, lo);
}

void Vim::put_in(Editor& ed, const Register& r, bool before, u32 count, bool then_after, bool reindent, bool fit) {
    count = std::max<u32>(1, count);
    std::string many;  // (the register's text as it is, unless it goes in more than once)
    if (count > 1) {
        many.reserve(r.text.size() * count);
        for (u32 i = 0; i < count; ++i) many += r.text;
    }
    std::string_view text = count > 1 ? std::string_view(many) : std::string_view(r.text);
    const u64 cur = ed.cursor(), size = ed.buf.size(), line = ed.buf.line_of(cur);
    // Prompts copied with the lines (>>> and ... in Python, a shell's $)
    // taken off; and whole lines moved in or out to the cursor's line's
    // indentation (]p, or always with the setting).
    std::string adjusted;
    if (!r.blockwise && paste_prompts) {
        adjusted = text;
        if (paste_strip_prompts(&adjusted, paste_python)) text = adjusted;
        else adjusted.clear();
    }
    if (r.linewise && (reindent || paste_reindent || fit)) {
        const u64 ls = ed.buf.line_start(line);
        u64 e = ls;
        const u64 le = ed.line_end(line);
        {
            Peek pk(ed.buf);
            while (e < le && (pk.at(e) == ' ' || pk.at(e) == '\t')) ++e;
        }
        adjusted = blit::paste_reindent(text, ed.buf.text(ls, e - ls), ed.tab_width);
        text = adjusted;
    }
    ed.begin_group();
    if (r.blockwise) {
        // A rectangle: each of its rows goes into a line of its own, from
        // the cursor's line down, at the cursor's column. Lines too short
        // for that are filled out with spaces, and past the last line new
        // ones are made.
        std::vector<std::string_view> rows;
        for (size_t i = 0;;) {
            const size_t e = r.text.find('\n', i);
            rows.push_back(std::string_view(r.text).substr(i, e == std::string::npos ? e : e - i));
            if (e == std::string::npos) break;
            i = e + 1;
        }
        const u64 start0 = ed.buf.line_start(line);
        const u32 col = ed.col_between(start0, before || ed.line_end(line) == start0 ? cur : ed.next_char(cur));
        // (The rows are made as wide as the widest on the screen: a wide character counts two, a mark nothing.)
        u32 width = 0;
        for (const std::string_view row : rows) width = std::max(width, columns_in(row, col, ed.tab_width));
        u64 first = cur;
        for (size_t i = 0; i < rows.size(); ++i) {
            const u64 l = line + i;
            if (l >= lines_of(ed)) ed.replace(ed.buf.size(), ed.buf.size(), line_break(ed));
            const u64 start = ed.buf.line_start(l), end = ed.line_end(l);
            const u32 have = ed.col_between(start, end);
            const u64 at = have < col ? end : ed.off_at(l, col);
            const size_t pad = have < col ? col - have : 0;
            std::string piece(pad, ' ');
            for (u32 k = 0; k < count; ++k) {
                piece += rows[i];
                if (k + 1 < count || at < end) piece.append(width - columns_in(rows[i], col, ed.tab_width), ' ');  // (nothing after it: no need to fill it out)
            }
            ed.replace(at, at, piece);
            if (i == 0) first = at + pad;
        }
        go(ed, first);
    } else if (r.linewise) {
        const u64 rows = static_cast<u64>(std::count(text.begin(), text.end(), '\n'));
        u64 at = before ? ed.buf.line_start(line) : (line + 1 < ed.buf.line_count() ? ed.buf.line_start(line + 1) : size);
        if (!before && at == size) {
            char last = size > 0 ? '\n' : 0;  // (nothing in the buffer: its one empty line comes first, as if it had no newline)
            if (size > 0) ed.buf.read(size - 1, &last, 1);
            if (last != '\n') {  // after a last line that has no newline: one before the text instead of after it
                const size_t cut = text.ends_with("\r\n") ? 2 : 1;
                std::string moved;
                moved.reserve(text.size() + 1);
                moved += line_break(ed);
                moved += text.substr(0, text.size() - cut);
                ed.replace(size, size, moved);
                at = size + std::strlen(line_break(ed));
                text = {};
            }
        }
        if (!text.empty()) ed.replace(at, at, text);
        const u64 top = ed.buf.line_of(std::min(at, ed.buf.size()));
        if (then_after) go(ed, ed.buf.line_start(std::min(top + rows, lines_of(ed) - 1)));  // gp: on the line after what went in
        else go(ed, first_nonblank(ed, top));
    } else {
        const u64 end = ed.line_end(line);
        const u64 at = before || end == ed.buf.line_start(line) ? cur : std::min(ed.next_char(cur), end);
        if (fit) {
            const u64 ls = ed.buf.line_start(line);
            adjusted = paste_reindent_at(text, ed.buf.text(ls, end - ls), static_cast<size_t>(at - ls), ed.tab_width);
            text = adjusted;
        }
        ed.replace(at, at, text);
        // On the last character of what went in (at its start, if it spans lines); gp: just after it.
        if (then_after) go(ed, at + text.size());
        else go(ed, text.find('\n') != std::string::npos ? at : ed.prev_char(at + text.size()));
    }
    ed.end_group();
    changing_ = true;
}

// ---------------------------------------------------------------- Insert mode

void Vim::enter_insert(Editor& ed, u32 count, Mode mode) {
    mode_ = mode;
    insert_count_ = std::max<u32>(1, count);
    insert_from_ = ed.cursor();
    insert_plain_ = true;
    insert_prefix_.clear();
    auto_indent_ = false;
    replaced_.clear();
    insert_keys_.clear();
    changing_ = true;
    // Everything typed until Esc is one step to undo. (After <C-o> in
    // Insert mode that step is open already, and this is still part of it.)
    if (!insert_once_) ed.begin_group();
    insert_once_ = 0;
}

// An indent that o, O, cc, S or Enter put in, with nothing typed after it,
// goes again (as Vim's 'autoindent' has it) when Insert mode ends, Enter is
// pressed, <C-o> or an arrow takes the cursor off the line: no line is left
// holding only blanks. `at` is where the cursor was on that line; true if
// there were blanks to take out.
bool Vim::drop_indent(Editor& ed, u64 at) {
    if (!auto_indent_) return false;
    auto_indent_ = false;
    const u64 line = ed.buf.line_of(at), start = ed.buf.line_start(line);
    if (at != ed.line_end(line)) return false;
    Peek p(ed.buf);
    u64 from = at;
    while (from > start && (p.at(from - 1) == ' ' || p.at(from - 1) == '\t')) --from;
    if (from == at) return false;
    const u64 cur = ed.cursor();
    ed.replace(from, at, "");
    ed.move_to(cur >= at ? cur - (at - from) : cur, false);
    return true;
}

// ---- indentation by the language's rules, with Vim and without it

std::string indent_after(const IndentRules& r, const Editor& ed, u64 line, u64 end, std::string indent, std::string_view unit, std::string_view marker) {
    const std::string code = code_of(ed, line, end, marker);
    if (opens(r, code)) return indent.append(unit);
    if (one_of(r.enders, first_word(code))) return outdent(ed, std::move(indent), unit);
    // (C's: the one statement under "if (x)" ended, back as far as the head,
    // the outermost of heads one in the other.)
    if (r.c_like && (code.ends_with(';') || code.ends_with('}'))) {
        for (u64 at = line; at > 0;) {
            u64 above = at - 1;
            while (above > 0 && first_nonblank(ed, above) == ed.line_end(above)) --above;
            const u64 above_text = first_nonblank(ed, above);
            if (above_text == ed.line_end(above) || !c_bare_head(code_of(ed, above, ed.line_end(above), marker))) break;
            const std::string head = ed.buf.text(ed.buf.line_start(above), above_text - ed.buf.line_start(above));
            if (head.size() >= indent.size()) break;
            indent = head;
            at = above;
        }
    }
    return indent;
}

bool closer_typed(const IndentRules& r, const Editor& ed, u64 sign, u32 ch) {
    if (ch >= 0x80 || word_byte(static_cast<char>(ch))) return false;
    // (With no closing words, as in the C-like languages, only a closing bracket itself can be one: nothing read.)
    if (r.c_like && (ch == ':' || ch == '{')) {  // (C's label, its ":" typed; a "{" alone under a head with no brace)
        const u64 line = ed.buf.line_of(sign), text = first_nonblank(ed, line);
        if (ch == '{') return text == sign;
        if (sign <= text || sign - text > 64) return false;
        std::string t = ed.buf.text(text, sign - text);
        return c_label(t + ':');
    }
    if (!*r.closers) return r.brackets && (ch == ')' || ch == ']' || ch == '}') && first_nonblank(ed, ed.buf.line_of(sign)) == sign;
    // (Looked for in the few bytes before it, read at once: most signs are typed far from a line's start.)
    char w[64];
    const size_t n = static_cast<size_t>(std::min<u64>(sign, sizeof w));
    ed.buf.read(sign - n, w, n);
    size_t word = n, lead = n;
    while (word > 0 && n - word <= 16 && word_byte(w[word - 1])) --word;
    if (n - word > 16) return false;
    for (lead = word; lead > 0 && (w[lead - 1] == ' ' || w[lead - 1] == '\t');) --lead;
    const bool starts = lead > 0 ? w[lead - 1] == '\n' : sign == n || first_nonblank(ed, ed.buf.line_of(sign)) == sign - (n - word);
    if (!starts) return false;
    if (word < n) return closes(r, std::string_view(w + word, n - word));
    const char c = static_cast<char>(ch);
    return closes(r, std::string_view(&c, 1));
}

// A line that starts with a closer ("}", "end", Python's "else") goes a
// level further out than the code line above it, unless that one opened
// the level it closes ("if x then" and "end": as far in as each other).
// (The line above's own end of its level, Python's return, is the same
// level, not one more.) It only ever goes further out.
bool closer_indent(const IndentRules& r, const Editor& ed, u64 line, std::string_view unit, std::string_view marker, std::string* want) {
    if (line == 0) return false;
    const u64 start = ed.buf.line_start(line), text = first_nonblank(ed, line);
    const std::string code = code_of(ed, line, ed.line_end(line), marker);
    const bool brace = r.c_like && code.starts_with('{');  // (C's "{" alone under "if (x)": as far in as the head)
    if (!brace && !closes(r, code)) return false;
    u64 above = line - 1;
    while (above > 0 && first_nonblank(ed, above) == ed.line_end(above)) --above;
    const u64 above_start = ed.buf.line_start(above), above_text = first_nonblank(ed, above);
    if (above_text == ed.line_end(above)) return false;  // (no code above it)
    *want = ed.buf.text(above_start, above_text - above_start);
    if (brace) {
        if (!c_bare_head(code_of(ed, above, ed.line_end(above), marker))) return false;
    } else if (!opens(r, code_of(ed, above, ed.line_end(above), marker))) {
        *want = outdent(ed, std::move(*want), unit);
    }
    u32 cols = 0;
    for (const char c : *want) cols = c == '\t' ? (cols / ed.tab_width + 1) * ed.tab_width : cols + 1;
    return cols < ed.col_between(start, text);
}

bool indent_closer(const IndentRules& r, Editor& ed, u64 line, std::string_view unit, std::string_view marker, u64* follow) {
    std::string want;
    if (!closer_indent(r, ed, line, unit, marker, &want)) return false;
    const u64 start = ed.buf.line_start(line), text = first_nonblank(ed, line), cur = ed.cursor();
    auto moved = [&](u64 at) { return at >= text ? at - (text - start) + want.size() : std::min<u64>(at, start + want.size()); };
    ed.replace(start, text, want);
    ed.move_to(moved(cur), false);
    if (follow && *follow > start) *follow = moved(*follow);
    return true;
}

void Vim::indent_closer(Editor& ed, u64 line) {
    if (indent_rules) blit::indent_closer(*indent_rules, ed, line, shift, comment_left, &insert_from_);
}

void Vim::leave_insert(Editor& ed) {
    // A closer typed just now alone at the end of its line ("end", then
    // Esc): a level out, as Enter or a sign after it would have it.
    if (indent_rules && mode_ == kInsert) {
        const u64 cur = ed.cursor(), line = ed.buf.line_of(cur), text = first_nonblank(ed, line);
        if (cur == ed.line_end(line) && cur > text && cur - text <= 16 && insert_from_ <= text && closes(*indent_rules, ed.buf.text(text, cur - text))) indent_closer(ed, line);
    }
    // "3ix": the text, twice more; "3o": two more lines of it. Typed again
    // key by key, as Vim does, when it was all typing: each Enter puts in
    // its own indent and takes back the one before it, if that is alone on
    // its line ("3i<CR><Esc>" leaves the new lines empty, not indented).
    const bool by_keys = insert_count_ > 1 && mode_ == kInsert && insert_plain_;
    std::string typed;
    if (by_keys) {
        u64 end = ed.cursor();
        if (auto_indent_ && end == ed.line_end(ed.buf.line_of(end)))  // (what was typed, without an indent that Esc would take out)
            for (Peek p(ed.buf); end > insert_from_ && (p.at(end - 1) == ' ' || p.at(end - 1) == '\t');) --end;
        typed = end >= insert_from_ ? ed.buf.text(insert_from_, end - insert_from_) : std::string();
        retyping_ = true;
        for (u32 i = 1; i < insert_count_; ++i) {
            if (!insert_prefix_.empty()) insert_key(ed, VimKey{VimKey::kEnter, 0, false});  // ("3o": the next line, as Enter makes it)
            for (const VimKey& key : insert_keys_)
                if ((insert_key(ed, key) & kTyped) && !is_enter(key)) auto_indent_ = false;
            if (await_ == kInsertLiteral) {  // (a <C-v> number that Esc ended, the first time: ended here too)
                await_ = kNothing;
                if (literal_digits_ && literal_ <= 0x10FFFF) ed.insert(literal_ == 0 ? std::string(1, '\0') : utf8_of(literal_));
            }
        }
        retyping_ = false;
        last_inserted_ = typed;  // (after: a <C-a> or <C-r>. typed again puts in the insert before this one)
    }
    // ("3o<Esc>": the further lines are empty too. The column the cursor
    // keeps for j and k is still the one the indent went to.)
    const u32 indent_col = auto_indent_ ? ed.col_of(ed.cursor()) : 0;
    const bool dropped = drop_indent(ed, ed.cursor());
    if (!by_keys) {
        if (dropped && !insert_prefix_.empty()) insert_prefix_ = line_break(ed);
        typed = insert_plain_ && ed.cursor() >= insert_from_ ? ed.buf.text(insert_from_, ed.cursor() - insert_from_) : std::string();
        if (insert_plain_) last_inserted_ = typed;
        if (insert_count_ > 1 && !(insert_prefix_ + typed).empty()) {
            const std::string text = insert_prefix_ + typed;
            for (u32 i = 1; i < insert_count_; ++i) ed.insert(text);
        }
    }
    u64 block_home = kNone;
    if (block_insert_.on) {
        // Visual Block's I, A and c: what was typed on the first line goes
        // on the others too, at the same column.
        const BlockInsert b = block_insert_;
        block_insert_.on = false;
        if (!typed.empty() && b.home >= 0) block_home = std::min(ed.off_at(b.line0, static_cast<u32>(b.home)), ed.line_end(b.line0));
        if (!typed.empty() && typed.find('\n') == std::string::npos) {
            const u64 back_to = insert_from_;
            for (u64 l = b.line1; l > b.line0; --l) {
                const u64 start = ed.buf.line_start(l), end = ed.line_end(l);
                const u32 width = ed.col_between(start, end);
                if (b.to_end) {
                    ed.replace(end, end, typed);
                } else if (width >= b.col) {
                    const u64 at = ed.off_at(l, b.col);
                    ed.replace(at, at, typed);
                } else if (b.append) {  // a line that stops short of the block is filled out to it
                    ed.replace(end, end, std::string(b.col - width, ' ') + typed);
                }
            }
            ed.move_to(back_to + typed.size(), false);
        }
    }
    // (Left on the empty line after the text's last line break, which
    // Normal mode does not count as a line: it is made one, as Vim's "o"
    // at the end of a file makes one, and the cursor stays on it.)
    if (const u64 end = ed.buf.size(); ed.cursor() == end && end > 0 && !ed.multi()) {
        char last = 0;
        if (ed.buf.read(end - 1, &last, 1) == 1 && last == '\n') {
            ed.insert(line_break(ed));
            ed.move_to(end, false);
        }
    }
    last_insert_at_ = ed.cursor();
    ed.end_group();
    mode_ = kNormal;
    await_ = kNothing;
    const u64 cur = ed.cursor();
    if (cur > ed.buf.line_start(ed.buf.line_of(cur))) ed.move_to(ed.prev_char(cur), false);  // Esc steps back onto the last character typed
    go(ed, block_home == kNone ? ed.cursor() : block_home);
    if (dropped) want_col_ = indent_col;
}

// <C-v> in Insert mode, as Vim's get_literal() has it: the next key as it
// is (Esc and Ctrl with a letter too, as control characters), or a
// character by its number: up to three decimal digits, "o" and three
// octal ones, "x" and two hex ones (to 255 at most), "u" and four hex
// ones or "U" and eight. A key that is no digit ends the number early and
// is then a key as usual.
u32 Vim::literal_key(Editor& ed, const VimKey& k) {
    auto keep = [&] {  // (as insert_key() keeps the keys a count types again)
        if (insert_count_ > 1 && !retyping_) insert_keys_.push_back(k);
    };
    auto put = [&](u32 cp) {
        await_ = kNothing;
        typed_ = cp == 0 ? std::string(1, '\0') : cp <= 0x10FFFF ? utf8_of(cp) : std::string();
        if (typed_.empty()) return static_cast<u32>(kHandled);
        ed.insert(typed_);
        return static_cast<u32>(kHandled) | static_cast<u32>(kTyped);
    };
    const u32 c = k.kind == VimKey::kChar && !k.ctrl ? k.ch : 0;
    if (c == 'x' || c == 'X') {
        literal_hex_ = true;
    } else if (c == 'o' || c == 'O') {
        literal_octal_ = true;
    } else if (c == 'u' || c == 'U') {
        literal_unicode_ = static_cast<char>(c);
    } else {
        int d = -1;
        if (literal_hex_ || literal_unicode_) d = c < 128 && std::isxdigit(static_cast<int>(c)) ? (c <= '9' ? static_cast<int>(c - '0') : (static_cast<int>(c) | 0x20) - 'a' + 10) : -1;
        else if (literal_octal_) d = c >= '0' && c <= '7' ? static_cast<int>(c - '0') : -1;
        else d = c >= '0' && c <= '9' ? static_cast<int>(c - '0') : -1;
        if (d < 0) {
            if (literal_digits_ == 0) {  // no number: this key, as it is
                keep();
                if (k.kind == VimKey::kTab) return put('\t');
                if (k.kind == VimKey::kEnter) return put('\n');
                if (k.kind == VimKey::kEsc) return put(0x1B);
                if (k.kind != VimKey::kChar) return put(~0u);
                return put(k.ctrl && k.ch >= '@' && k.ch < 0x80 ? (k.ch & 0x1F) : k.ch);
            }
            const u32 r = put(literal_);
            const std::string number = typed_;
            const u32 then = insert_key(ed, k);
            if (then & kTyped) typed_ = number + typed_;
            else typed_ = number;
            return r | then;
        }
        literal_ = literal_ * (literal_hex_ || literal_unicode_ ? 16 : literal_octal_ ? 8 : 10) + static_cast<u32>(d);
        ++literal_digits_;
    }
    keep();
    if (literal_ > 255 && !literal_unicode_) literal_ = 255;
    const u8 most = literal_hex_ ? 2 : literal_unicode_ == 'u' ? 4 : literal_unicode_ == 'U' ? 8 : 3;
    if (literal_digits_ >= most) return put(literal_);
    return kHandled;
}

u32 Vim::insert_key(Editor& ed, const VimKey& k) {
    if (await_ == kInsertLiteral && !read_only) return literal_key(ed, k);
    if (k.kind == VimKey::kEsc || (k.ctrl && (k.ch == '[' || k.ch == 'c'))) {
        leave_insert(ed);
        return kHandled;
    }
    if (read_only) return kHandled;
    if (insert_count_ > 1 && !retyping_) insert_keys_.push_back(k);  // (only with a count: they are to be typed again)
    if (await_ == kExprRegister) {
        // <C-r>= then an expression and Enter: its value put in, worked out
        // as the calculator does (+ - * / % ** << >> & | ^ ~, any base);
        // Esc, nothing.
        if (k.kind == VimKey::kEsc) {
            await_ = kNothing;
            message_.clear();
            return kHandled;
        }
        if (k.kind == VimKey::kBackspace) {
            if (expr_.empty()) await_ = kNothing;
            else expr_.pop_back();
            message_ = await_ == kNothing ? std::string() : "=" + expr_;
            return kHandled;
        }
        if (k.kind == VimKey::kEnter) {
            await_ = kNothing;
            CalcValue v;
            std::string why;
            if (!calc_eval(expr_, &v, &why)) {
                message_ = "E15: Invalid expression: \"" + expr_ + "\"" + (why.empty() ? std::string() : " (" + why + ")");
                return kHandled;
            }
            message_.clear();
            const std::vector<std::string> rows = calc_rows(v);
            typed_ = rows.empty() ? std::string() : rows[0];
            if (!typed_.empty()) ed.insert(typed_);
            return typed_.empty() ? static_cast<u32>(kHandled) : static_cast<u32>(kHandled) | static_cast<u32>(kTyped);
        }
        if (k.kind == VimKey::kChar && !k.ctrl) {
            expr_ += utf8_of(k.ch);
            message_ = "=" + expr_;
        }
        return kHandled;
    }
    if (await_ == kInsertRegister) {  // <C-r> and a register's name: its text, as if typed
        await_ = kNothing;
        if (k.kind == VimKey::kChar && k.ch == '=' && !k.ctrl) {
            await_ = kExprRegister;
            expr_.clear();
            message_ = "=";
            return kHandled;
        }
        if (k.kind != VimKey::kChar) return kHandled;
        typed_ = k.ch < 128 ? fetch(static_cast<char>(k.ch))->text : std::string();
        if (!typed_.empty()) ed.insert(typed_);
        return typed_.empty() ? static_cast<u32>(kHandled) : static_cast<u32>(kHandled) | static_cast<u32>(kTyped);
    }
    auto moved = [&] {  // the cursor went somewhere by other means than typing
        insert_plain_ = false;
        insert_from_ = ed.cursor();
    };
    if (k.ctrl) {
        // (Neovim's <C-u> and <C-w> start a new undo step first, so that "u" brings back what they took.)
        if ((k.ch == 'w' || k.ch == 'u') && ed.cursor() > 0) {
            ed.end_group();
            ed.begin_group();
        }
        switch (k.ch) {
            case 'w':
            case 'u': {
                // <C-w>: the blanks before the cursor and the word (or the
                // run of signs) before them; <C-u>: all of the line before
                // it but the indent. At the start of a line, the line break.
                // Neither goes back past the start of the line, nor past
                // where typing began, unless it began here.
                const u64 cur = ed.cursor(), line = ed.buf.line_of(cur), start = ed.buf.line_start(line);
                if (cur == start) {
                    ed.backspace();
                } else {
                    u64 floor = start;
                    if (k.ch == 'u' && first_nonblank(ed, line) < cur) floor = first_nonblank(ed, line);
                    if (insert_from_ > floor && insert_from_ < cur) floor = insert_from_;
                    u64 at = floor;
                    if (k.ch == 'w') {
                        Peek p(ed.buf);
                        at = cur;
                        while (at > floor && kind_at(p, char_before(ed, p, at), false) == 0) at = char_before(ed, p, at);
                        const int kind = at > floor ? kind_at(p, char_before(ed, p, at), false) : 0;
                        while (at > floor && kind_at(p, char_before(ed, p, at), false) == kind) at = char_before(ed, p, at);
                    }
                    if (at < cur) ed.replace(at, cur, "");
                }
                insert_from_ = std::min(insert_from_, ed.cursor());
                break;
            }
            case 'h':
                ed.backspace();
                if (ed.cursor() < insert_from_) insert_from_ = ed.cursor();
                break;
            case 'r': await_ = kInsertRegister; break;
            case 'o': {
                drop_indent(ed, ed.cursor());
                insert_once_ = 2, once_mode_ = mode_, mode_ = kNormal;
                replaced_.clear();  // (Backspace puts back only what is typed over from here on)
                insert_plain_ = false;
                once_line_ = ed.buf.line_of(ed.cursor());
                once_eol_ = ed.cursor() == ed.line_end(once_line_) && ed.cursor() > ed.buf.line_start(once_line_);
                break;
            }
            case 'v':
            case 'q':
                await_ = kInsertLiteral;
                literal_ = 0, literal_digits_ = 0, literal_hex_ = literal_octal_ = false, literal_unicode_ = 0;
                break;
            case 'a':
                if (!last_inserted_.empty()) {
                    typed_ = last_inserted_;
                    ed.insert(typed_);
                    return kHandled | kTyped;
                }
                break;
            case 't':
            case 'd': {
                // One level of indentation more, or one fewer, on this line.
                const u64 line = ed.buf.line_of(ed.cursor()), start = ed.buf.line_start(line), end = ed.line_end(line);
                const u64 cur = ed.cursor();
                if (k.ch == 't') {
                    ed.replace(start, start, shift);
                    ed.move_to(cur + shift.size(), false);
                } else {
                    Peek p(ed.buf);
                    u64 at = start;
                    const u32 width = shift == "\t" ? ed.tab_width : static_cast<u32>(shift.size());
                    if (p.at(at) == '\t') ++at;
                    else
                        while (at < end && at - start < width && p.at(at) == ' ') ++at;
                    if (at > start && at < end && p.at(at) >= 0x80) at = ed.prev_char(ed.next_char(at));  // (a space with a mark on it stays)
                    if (at > start) {
                        ed.replace(start, at, "");
                        ed.move_to(cur > at ? cur - (at - start) : start, false);  // (the cursor may be in what went, or before it)
                    }
                }
                insert_plain_ = false;
                break;
            }
            case 'e':
            case 'y': {
                // The character under the cursor's place in the line below (or above), as if typed.
                const u64 line = ed.buf.line_of(ed.cursor());
                if (k.ch == 'y' ? line == 0 : line + 1 >= lines_of(ed)) break;
                const u64 other = k.ch == 'y' ? line - 1 : line + 1;
                const u32 col = ed.col_between(ed.buf.line_start(line), ed.cursor());
                if (ed.col_between(ed.buf.line_start(other), ed.line_end(other)) <= col) break;
                const u64 at = ed.off_at(other, col);
                typed_ = ed.buf.text(at, ed.next_char(at) - at);
                ed.insert(typed_);
                return kHandled | kTyped;
            }
            case 'j':
            case 'm': return insert_key(ed, VimKey{VimKey::kEnter, 0, false});
            case 'n':
            case 'p': return 0;  // a completion list's keys, if one is open
            default: break;
        }
        return kHandled;
    }
    switch (k.kind) {
        case VimKey::kChar: {
            typed_ = utf8_of(k.ch);
            const u64 cur = ed.cursor();
            if (mode_ == kReplace && cur < ed.line_end(ed.buf.line_of(cur))) {  // over the character there
                replaced_.push_back(ed.buf.text(cur, ed.next_char(cur) - cur));
                ed.replace(cur, ed.next_char(cur), typed_);
            } else {
                if (mode_ == kReplace) replaced_.emplace_back();
                ed.insert(typed_);
                // A closer just typed at the start of the line ("}", or a
                // word such as "end" or "else" with the sign or blank after
                // it): the line goes a level out.
                if (indent_rules && mode_ == kInsert) {
                    const u64 sign = ed.cursor() - typed_.size();
                    if (closer_typed(*indent_rules, ed, sign, k.ch)) indent_closer(ed, ed.buf.line_of(sign));
                }
            }
            return kHandled | kTyped;
        }
        case VimKey::kEnter: {
            if (const u64 cur = ed.cursor(), size = ed.buf.size(); prose_enter && mode_ == kInsert) {
                if (u64 from = 0; prose_enter(ed, &from)) {
                    // (Where more changed than the text put in at the cursor, numbers after it say, that is not all of what was typed.)
                    if (from < cur || ed.cursor() < cur || ed.buf.size() - size != ed.cursor() - cur) insert_plain_ = false;
                    insert_from_ = std::min(insert_from_, std::min(from, ed.cursor()));
                    auto_indent_ = false;
                    typed_ = line_break(ed);
                    return kHandled | kTyped;
                }
            }
            // The new line starts as far in as this one does (autoindent),
            // at the text after the cursor: blanks before that go. With the
            // language's rules, a level further after a line that opens one
            // (and this line a level out first if it starts with a closer).
            if (indent_rules && mode_ == kInsert) indent_closer(ed, ed.buf.line_of(ed.cursor()));
            const u64 cur = ed.cursor(), line = ed.buf.line_of(cur), end = ed.line_end(line);
            const u64 start = ed.buf.line_start(line), text = std::min(first_nonblank(ed, line), cur);
            std::string indent = ed.buf.text(start, text - start);
            if (indent_rules && mode_ == kInsert && text < cur) indent = indent_after(*indent_rules, ed, line, cur, std::move(indent), shift, comment_left);
            Peek p(ed.buf);
            u64 skip = cur;
            while (skip < end && (p.at(skip) == ' ' || p.at(skip) == '\t')) ++skip;
            if (skip > cur && skip < end && p.at(skip) >= 0x80) skip = std::max(cur, ed.prev_char(ed.next_char(skip)));  // (a mark on the last blank keeps it)
            // A line that holds only the indent put in for it is left empty.
            const u64 from = mode_ == kInsert && auto_indent_ && text == cur ? start : cur;
            typed_ = line_break(ed);
            // (Replace mode: the line break and each character of the indent go over nothing, so Backspace takes them back out one at a time, the line break putting back the blanks it took.)
            if (mode_ == kReplace) {
                replaced_.push_back(ed.buf.text(cur, skip - cur));
                replaced_.resize(replaced_.size() + indent.size());
            }
            ed.replace(from, skip, typed_ + indent);
            insert_from_ = std::min(insert_from_, from);
            auto_indent_ = mode_ == kInsert;
            return kHandled | kTyped;
        }
        case VimKey::kTab: {
            // The file's indentation (what > puts in): a tab, or spaces to
            // the next level, as with 'expandtab' and 'softtabstop'.
            const u64 cur = ed.cursor();
            const u32 width = static_cast<u32>(shift.size());
            typed_ = shift == "\t" || shift.empty() ? std::string("\t") : std::string(width - ed.col_between(ed.buf.line_start(ed.buf.line_of(cur)), cur) % width, ' ');
            if (mode_ == kReplace) replaced_.resize(replaced_.size() + typed_.size());
            ed.insert(typed_);
            return kHandled | kTyped;
        }
        case VimKey::kBackspace:
            if (mode_ == kReplace) {
                // Back over what was typed, putting back what it went over.
                if (!replaced_.empty() && ed.cursor() > insert_from_) {
                    const u64 at = ed.prev_char(ed.cursor());
                    ed.replace(at, ed.cursor(), replaced_.back());
                    ed.move_to(at, false);
                    replaced_.pop_back();
                } else if (ed.cursor() > ed.buf.line_start(ed.buf.line_of(ed.cursor()))) {
                    ed.left(false);
                    insert_from_ = std::min(insert_from_, ed.cursor());
                }
                break;
            }
            if (shift.size() > 1 && shift.find_first_not_of(' ') == std::string::npos) ed.backspace_indent(static_cast<u32>(shift.size()));  // (in an indent of spaces: a level, as softtabstop)
            else ed.backspace();
            if (ed.cursor() < insert_from_) insert_from_ = ed.cursor();
            break;
        case VimKey::kDelete:
            ed.del();
            insert_plain_ = false;
            auto_indent_ = false;
            break;
        // (The arrows stay on the line, as Vim's 'whichwrap' has them.)
        case VimKey::kLeft:
            if (ed.cursor() == ed.buf.line_start(ed.buf.line_of(ed.cursor()))) return kHandled;
            ed.left(false), moved();
            break;
        case VimKey::kRight:
            if (ed.cursor() >= ed.line_end(ed.buf.line_of(ed.cursor()))) return kHandled;
            ed.right(false), moved();
            break;
        case VimKey::kHome: ed.home(false), moved(); break;
        case VimKey::kEnd: ed.end(false), moved(); break;
        case VimKey::kUp:
        case VimKey::kDown:
        case VimKey::kPageUp:
        case VimKey::kPageDown: {
            const u64 was = ed.cursor();
            const i64 page = std::max<u32>(1, view_rows - 1);
            ed.vertical(k.kind == VimKey::kUp ? -1 : k.kind == VimKey::kDown ? 1 : k.kind == VimKey::kPageUp ? -page : page, false);
            if (ed.buf.line_of(ed.cursor()) != ed.buf.line_of(was)) drop_indent(ed, was);  // (off the line that held only its indent)
            auto_indent_ = false;
            moved();
            break;
        }
        default: break;
    }
    if (k.kind == VimKey::kLeft || k.kind == VimKey::kRight || k.kind == VimKey::kHome || k.kind == VimKey::kEnd) auto_indent_ = false;
    return kHandled;
}

// ---------------------------------------------------------------- Normal and Visual modes

namespace {

// The first number in the text that ends after `from` (Ctrl-A's rule: the
// number under or after the cursor; in Visual mode the text is only what is
// selected on the line), made `by` more: decimal (with a "-" before it), or
// after "0x" hexadecimal and after "0b" binary ('nrformats' is "bin,hex").
// Zeros in front stay. *a and *b get the bytes it was, *out what they
// become. False: there is none.
bool bump_number(const std::string& text, size_t from, long long by, size_t* pa, size_t* pb, std::string* out) {
    auto digit_of = [](char ch, int base) {
        const int v = ch >= '0' && ch <= '9' ? ch - '0' : ch >= 'a' && ch <= 'f' ? ch - 'a' + 10 : ch >= 'A' && ch <= 'F' ? ch - 'A' + 10 : 99;
        return v < base ? v : -1;
    };
    size_t a = 0, b = 0, digits = 0;  // the number is text[a, b), its digits from `digits`
    int base = 0;
    for (size_t i = 0; i < text.size() && !base;) {
        if (!std::isdigit(static_cast<u8>(text[i]))) {
            ++i;
            continue;
        }
        size_t start = i, to = i;
        int found = 10;
        if (text[i] == '0' && i + 2 < text.size() && (text[i + 1] == 'x' || text[i + 1] == 'X') && digit_of(text[i + 2], 16) >= 0) found = 16, start = i + 2;
        else if (text[i] == '0' && i + 2 < text.size() && (text[i + 1] == 'b' || text[i + 1] == 'B') && digit_of(text[i + 2], 2) >= 0) found = 2, start = i + 2;
        for (to = start; to < text.size() && digit_of(text[to], found) >= 0; ++to) {}
        if (to > from) a = i, b = to, digits = start, base = found;  // the first one that ends after the cursor
        i = to;
    }
    if (!base) return false;
    const std::string old = text.substr(digits, b - digits);
    if (base == 10) {
        const bool minus = a > 0 && text[a - 1] == '-';
        if (minus) --a;
        const long long value = (minus ? -1 : 1) * std::strtoll(old.c_str(), nullptr, 10) + by;
        std::string number = std::to_string(value < 0 ? -(value + 1) + 1ull : static_cast<unsigned long long>(value));
        if (old.size() > 1 && old[0] == '0' && number.size() < old.size()) number.insert(0, old.size() - number.size(), '0');
        *out = (value < 0 ? "-" : "") + number;
    } else {
        unsigned long long value = std::strtoull(old.c_str(), nullptr, base) + static_cast<unsigned long long>(by);
        bool upper = false;
        for (const char ch : old) upper = upper || (ch >= 'A' && ch <= 'F');
        std::string number;
        do {
            const unsigned d = static_cast<unsigned>(value % static_cast<unsigned>(base));
            number.insert(number.begin(), static_cast<char>(d < 10 ? '0' + d : (upper ? 'A' : 'a') + d - 10));
            value /= static_cast<unsigned>(base);
        } while (value);
        if (number.size() < old.size()) number.insert(0, old.size() - number.size(), '0');
        *out = text.substr(a, digits - a) + number;
    }
    *pa = a, *pb = b;
    return true;
}

}  // namespace

void Vim::leave_visual(Editor& ed) {
    if (visual()) {
        last_vstart_ = vstart_;
        last_vend_ = ed.cursor();
        last_vmode_ = mode_;
    }
    mode_ = kNormal;
    go(ed, ed.cursor());
}

u32 Vim::normal_key(Editor& ed, const VimKey& k) {
    message_.clear();
    const u32 want_before = want_col_;  // (the column wanted before this key's motion: "$" changes it)
    u32 c = k.ch;
    bool ctrl = k.ctrl;
    switch (k.kind) {
        case VimKey::kChar: break;
        case VimKey::kEsc: c = 27; break;
        case VimKey::kEnter: c = '\r'; break;
        case VimKey::kBackspace: c = kBack; break;
        case VimKey::kLeft: c = 'h'; break;
        case VimKey::kRight: c = 'l'; break;
        case VimKey::kUp: c = 'k'; break;
        case VimKey::kDown: c = 'j'; break;
        case VimKey::kHome: c = '0'; break;
        case VimKey::kEnd: c = '$'; break;
        case VimKey::kPageUp: c = 'b', ctrl = true; break;
        case VimKey::kPageDown: c = 'f', ctrl = true; break;
        case VimKey::kDelete: c = 'x'; break;
        case VimKey::kTab: c = 'i', ctrl = true; break;  // (they are the same key to Vim)
        default: return kHandled;
    }
    if (c == 27 || (ctrl && (c == '[' || c == 'c'))) {
        clear_pending();
        if (visual()) leave_visual(ed);
        return kHandled;
    }
    if (c >= 32 && !ctrl && c < 127) shown_ += static_cast<char>(c);
    else if (ctrl) shown_ += "^" + std::string(1, static_cast<char>(std::toupper(static_cast<int>(c))));

    const u64 cur = ed.cursor(), line = ed.buf.line_of(cur), n = lines_of(ed);
    auto done = [&] {
        clear_pending();
        return static_cast<u32>(kHandled);
    };
    auto fail = [&] {  // the command did not work: a macro running it stops here
        failed_ = true;
        return done();
    };
    auto lines_from = [&](u64 l0, u64 count, u64* lo, u64* hi) {  // `count` whole lines from l0
        const u64 l1 = std::min(l0 + count - 1, n - 1);
        *lo = ed.buf.line_start(l0);
        *hi = l1 + 1 < ed.buf.line_count() ? ed.buf.line_start(l1 + 1) : ed.buf.size();
    };
    auto total = [&] { return (op_count_ ? op_count_ : 1) * (counted_ ? count_ : 1); };
    auto insert_at = [&](u64 off, u32 times) {
        if (refuse()) return done();
        ed.move_to(off, false);
        clear_pending();
        enter_insert(ed, times);
        return static_cast<u32>(kHandled);
    };
    // After an operator: that was the command, or (after "c") on into Insert mode.
    auto settle = [&] {
        if (mode_ == kNormal) clear_pending();
        else shown_.clear(), op_ = 0, count_ = op_count_ = 0, counted_ = false, reg_ = 0;
        if (std::exchange(surround_.waiting, false)) await_ = kSurroundAdd;  // (ys and its text: the character to put around it, next)
        return static_cast<u32>(kHandled);
    };
    // Carries out a motion: under an operator, on the text it passes over.
    auto apply = [&](const Motion& m) {
        if (!m.ok) return fail();
        if (!op_) {
            if (m.jump && m.to != cur) remember_jump(ed, cur);
            go(ed, m.to, m.keep_column);
            vis_eol_ = mode_ == kVisual && m.keep_column && want_col_ == kEndCol;
            return done();
        }
        if (force_ == 'b' && op_ && std::strchr("dcy~uU?<>", op_)) {
            // d<C-v>}: the rectangle between the cursor and where the motion
            // goes, as if selected in Visual Block mode (the '< and '> marks
            // stay those of the last selection made).
            const u64 vs = last_vstart_, ve = last_vend_;
            const Mode vm = last_vmode_;
            const char op = op_;
            mode_ = kVisualBlock;
            vstart_ = cur;
            ed.move_to(std::min(m.to, ed.buf.size()), false);
            block_do(ed, op, 1);
            last_vstart_ = vs, last_vend_ = ve, last_vmode_ = vm;
            return settle();
        }
        u64 lo = std::min(cur, m.to), hi = std::max(cur, m.to);
        bool linewise = m.linewise, adjusted = false, inclusive = m.inclusive;
        // dv} and dV}: the motion made characterwise (from linewise, exclusive;
        // else inclusive and exclusive swapped) or linewise, and taken as it is.
        const char force = force_;
        if (force == 'v') {
            if (linewise) linewise = inclusive = false;
            else inclusive = !inclusive;
        } else if (force == 'V') {
            linewise = true;
        }
        if (linewise) lines_from(ed.buf.line_of(lo), ed.buf.line_of(hi) - ed.buf.line_of(lo) + 1, &lo, &hi);
        else if (inclusive) hi = std::min(ed.next_char(hi), ed.buf.size());
        else if (force) {
        } else if (!m.line_end && exclusive_trim(ed, &lo, &hi)) {
            linewise = adjusted = true;
            lines_from(ed.buf.line_of(lo), ed.buf.line_of(hi) - ed.buf.line_of(lo) + 1, &lo, &hi);
        }
        if (!linewise && !force && op_ == 'd' && deletes_lines(ed, lo, hi, n)) {
            linewise = true;
            lines_from(ed.buf.line_of(lo), ed.buf.line_of(hi) - ed.buf.line_of(lo) + 1, &lo, &hi);
            want_col_ = want_before;  // (the cursor goes to the column it wanted before, as after "dj")
        }
        const char op = op_;
        op_from_ = std::min(cur, m.to);
        operate(ed, op, lo, hi, linewise);
        if (adjusted && op == 'd') go(ed, first_nonblank(ed, ed.buf.line_of(ed.cursor())));  // (made whole lines by that rule, Vim's delete leaves the cursor at the first non-blank, not in the column)
        return settle();
    };
    // The same for an operator in Visual mode: on what is selected (`lines`: on the lines it is in, whole).
    auto on_selection = [&](char op, bool lines = false) {
        if (op == '!') {  // (the lines selected, through a command typed next)
            leave_visual(ed);
            if (refuse()) return done();
            open_command(ed, ':', "'<,'>!", false);
            return settle();
        }
        if (mode_ == kVisualBlock && !lines && op != kOpComment && op != kOpFormat && op != '=') {
            block_do(ed, op, total());
            return settle();
        }
        u64 lo, hi;
        visual_range(ed, &lo, &hi);
        const u64 l0 = ed.buf.line_of(lo), l1 = ed.buf.line_of(hi > lo ? hi - 1 : lo);
        if (lines) lines_from(l0, l1 - l0 + 1, &lo, &hi);
        const bool linewise = lines || mode_ == kVisualLine;
        const u32 levels = total();
        const u64 from = std::min(cur, ed.buf.line_start(ed.buf.line_of(vstart_)));
        leave_visual(ed);
        ed.move_to(lo, false);
        if (op == '<' || op == '>') {  // with a count: by so many levels
            ed.begin_group();
            for (u32 i = 0; i < levels; ++i) operate_lines(ed, op, l0, l1, true);
            ed.end_group();
        } else {
            if (linewise) op_from_ = from;
            operate(ed, op, lo, hi, linewise);
        }
        return settle();
    };
    // A macro on each of the lines selected, from the start of the line
    // (Neovim's @ and Q in Visual Line mode). A command a macro leaves
    // unfinished is given up, as by Esc.
    auto play_on_lines = [&](char name) {
        u64 lo, hi;
        visual_range(ed, &lo, &hi);
        const u64 l0 = ed.buf.line_of(lo), l1 = ed.buf.line_of(hi > lo ? hi - 1 : lo);
        leave_visual(ed);
        clear_pending();
        failed_ = false;
        if (macros_.find(name) == macros_.end()) return static_cast<u32>(kHandled);
        if (macro_depth_ > 20) {  // (one that plays itself: it ends here, and so do those it is part of)
            failed_ = true;
            return static_cast<u32>(kHandled);
        }
        ed.begin_group();
        for (u64 l = l0; l <= l1 && l < lines_of(ed); ++l) {
            go(ed, ed.buf.line_start(l));
            ++macro_depth_;  // (its keys are no part of a macro being recorded, nor of ".")
            const std::vector<VimKey> keys_of = macros_[name];
            for (const VimKey& key : keys_of) {
                feed(ed, key);
                if (failed_) break;
            }
            --macro_depth_;
            if (mode_ == kInsert || mode_ == kReplace) leave_insert(ed);
            else if (visual()) leave_visual(ed);
            mode_ = kNormal;
            clear_pending();
            if (failed_) break;  // (the lines after it are left alone, as the rest of a macro is)
        }
        ed.end_group();
        macro_last_ = name;
        return static_cast<u32>(kHandled);
    };
    // The command line, for a command or for a search. (A search can be an
    // operator's motion, and in Visual mode it moves the selection's end.)
    auto open_line = [&](char kind, Mode back) {
        cmd_op_ = kind == ':' ? 0 : op_;
        cmd_reg_ = reg_;
        cmd_count_ = std::max<u32>(1, counted_ ? count_ : 1) * std::max<u32>(1, op_count_);
        clear_pending();
        mode_ = kCommand;
        cmd_return_ = back;
        cmd_kind_ = kind;
        cmd_.clear();
        cmd_at_ = std::string::npos;
        cmd_selected_ = false;
        cmd_origin_ = cur;
        saved_pattern_ = pattern_;
        saved_highlight_ = highlight_on_;
        previewed_ = false;
        preview_ = {};
        inc_rev_ = ~0ull;
        history_at_ = history_.size();
        return static_cast<u32>(kHandled);
    };
    auto play = [&](char name, u32 times) {  // a recorded macro, so many times
        clear_pending();
        failed_ = false;
        const auto it = macros_.find(name);
        if (it == macros_.end() || macro_depth_ > 20) return static_cast<u32>(kHandled);
        macro_last_ = name;
        const std::vector<VimKey> keys_of = it->second;
        ++macro_depth_;
        ed.begin_group();
        // A command in it that failed ends it, and so every further time (and an outer macro it is part of).
        for (u32 i = 0; i < times && !failed_; ++i) {
            for (const VimKey& key : keys_of) {
                feed(ed, key);
                if (failed_) break;
            }
        }
        ed.end_group();
        --macro_depth_;
        return static_cast<u32>(kHandled);
    };

    // Something a key before this one was waiting for.
    bool found_now = false;
    if (await_ != kNothing) {
        const Await a = await_;
        await_ = kNothing;
        switch (a) {
            case kJumpChars: {
                // A label's letter: there. Enter: the nearest. Anything else
                // is more of the text looked for, the labels made again.
                if (ctrl) return done();
                const JumpLabel* to = nullptr;
                if (c == '\r' && !labels_.empty()) to = &labels_.front();
                for (const JumpLabel& l : labels_)
                    if (l.label && static_cast<u32>(l.label) == c && !jump_typed_.empty()) to = &l;
                if (!to) {
                    if (c == kBack) {
                        if (jump_typed_.empty()) return done();
                        jump_typed_.resize(last_char_start(jump_typed_));
                    } else if (c >= 32 && c != '\r') {
                        jump_typed_ += utf8_of(c);
                    } else {
                        return done();
                    }
                    jump_find(ed);
                    if (!jump_typed_.empty() && labels_.empty()) {
                        message_ = "No match on screen";
                        return fail();
                    }
                    if (jump_typed_.size() >= 2 && labels_.size() == 1) to = &labels_.front();
                }
                if (!to) {
                    await_ = kJumpChars;
                    message_ = "jump: " + jump_typed_;
                    return kHandled;
                }
                Motion m;
                m.to = to->at;
                m.jump = true;
                labels_.clear();
                return apply(m);
            }
            case kSurroundAdd:
            case kSurroundChangeTo:
                if (ctrl || c == kBack) return done();
                surround_.name.clear();
                if (c == 't' || c == '<' || c == 'f' || (c == 'e' && code->headed && (a == kSurroundAdd || surround_.from == 'e'))) {
                    // (a tag's name, a function's, or a block's header, typed next: Enter ends it)
                    surround_.kind = c == 'f' || c == 'e' ? static_cast<char>(c) : 't';
                    surround_.change = a == kSurroundChangeTo;
                    await_ = kSurroundName;
                    message_ = c == 'f' ? "function: " : c == 'e' ? "block: " : "<";
                    return kHandled;
                }
                if (a == kSurroundAdd) surround_add(ed, c);
                else surround_change(ed, c, true);
                return done();
            case kSurroundName:
                if (c == '\r' || (c == '>' && surround_.kind == 't')) {
                    const bool change = surround_.change;
                    if (change) surround_change(ed, surround_.kind, true);
                    else surround_add(ed, surround_.kind);
                    return done();
                }
                if (c == kBack) {
                    if (surround_.name.empty()) return done();
                    surround_.name.resize(last_char_start(surround_.name));
                } else if (!ctrl && c >= 32) {
                    surround_.name += utf8_of(c);
                }
                await_ = kSurroundName;
                message_ = (surround_.kind == 'f' ? "function: " : surround_.kind == 'e' ? "block: " : "<") + surround_.name;
                return kHandled;
            case kSurroundDelete: {
                if (ctrl) return done();
                if (refuse()) return done();
                if (c == 'e') {  // (a block's words, or its header)
                    Around in;
                    around(ed, cur, &in);
                    carry_out(ed, block_remove(in.in, total()), in.base);
                    return done();
                }
                u64 olo, ohi, clo, chi;
                if (!surround_find(ed, c, total(), &olo, &ohi, &clo, &chi)) return fail();
                ed.begin_group();
                ed.replace(clo, chi, "");
                ed.replace(olo, ohi, "");
                ed.end_group();
                changing_ = true;
                go(ed, olo);
                return done();
            }
            case kSurroundChange:
                if (ctrl) return done();
                surround_.from = static_cast<char>(c);
                surround_.lo = total();
                await_ = kSurroundChangeTo;
                return kHandled;
            case kFindChar:
                find_key_ = await_key_;
                find_char_ = c;
                c = ';';
                ctrl = false;
                found_now = true;
                break;
            case kReplaceChar: {
                if (c == kBack) return done();
                if (refuse()) return done();
                const std::string with = c == '\r' ? std::string(line_break(ed)) : utf8_of(c);
                if (mode_ == kVisualBlock) {
                    block_do(ed, 'r', c);
                    return done();
                }
                if (visual()) {  // every character selected (a letter and its marks, a flag: one), the line breaks kept
                    u64 lo, hi;
                    visual_range(ed, &lo, &hi);
                    const std::string text = ed.buf.text(lo, hi - lo);
                    std::string out;
                    for (size_t i = 0; i < text.size();) {
                        const size_t next = char_end_in(text, i);
                        if (text[i] == '\n' || (text[i] == '\r' && next == i + 2)) out.append(text, i, next - i);
                        else out += with;
                        i = next;
                    }
                    leave_visual(ed);
                    ed.replace(lo, hi, out);
                    go(ed, lo);
                } else {
                    const u32 times = total();
                    u64 end = cur;
                    const u64 limit = ed.line_end(line);
                    u32 have = 0;
                    for (; have < times && end < limit; ++have) end = ed.next_char(end);
                    if (have < times) return fail();  // not that many characters on the line
                    std::string out;
                    if (c == '\r') out = with;  // (one line break takes the place of all of them)
                    else
                        for (u32 i = 0; i < times; ++i) out += with;
                    ed.replace(cur, end, out);
                    go(ed, c == '\r' ? cur + out.size() : ed.prev_char(cur + out.size()));
                }
                changing_ = true;
                return done();
            }
            case kRegisterName:
                if (c >= 128) return done();  // (a register is named by an ASCII character)
                reg_ = static_cast<char>(c);
                return kHandled;
            case kMarkSet:
                if (c >= 128) return done();  // (a mark is named by an ASCII character)
                if (c == '\'' || c == '`') {
                    prev_jump_ = cur;
                } else {
                    if (c >= 'A' && c <= 'Z') {  // (a capital's: one in all the files, taken from where it was)
                        std::erase_if(marks_, [&](const auto& m) { return (m.first & 0xFF) == c; });
                        for (auto& [path, those] : file_marks_) std::erase_if(those, [&](const FileMark& f) { return f.name == static_cast<char>(c); });
                    }
                    marks_[buffer_id * 256 + (c & 0xFF)] = cur;
                }
                return done();
            case kMarkJump: {
                // A mark set with "m", or one of those Vim keeps: where the last
                // jump started (' and `), the last change (.), where Insert mode
                // was last left (^), the ends of the last selection (< and >).
                u64 at = kNone;
                if (c == '\'' || c == '`') at = prev_jump_;
                else if (c == '.') at = last_change_;
                else if (c == '^') at = last_insert_at_;
                else if (c == '<') at = std::min(last_vstart_, last_vend_);
                else if (c == '>') at = std::max(last_vstart_, last_vend_);
                else if (const auto it = marks_.find(buffer_id * 256 + (c & 0xFF)); c < 128 && it != marks_.end()) at = it->second;
                if (at == kNone && c >= 'A' && c <= 'Z') {  // (a capital's in another file: the editor opens it)
                    u64 b = 0, o = 0, l = 0, col = 0;
                    std::string path;
                    if (op_ || !global_mark(static_cast<char>(c), &b, &o, &path, &l, &col)) {
                        message_ = op_ ? "E20: Mark not set (in this file)" : "E20: Mark not set";
                        return fail();
                    }
                    requests_.push_back({VimRequest::kGlobalMark, std::string(1, static_cast<char>(c)), await_key_ == '\'' ? 1 : 0});
                    return done();
                }
                if (at == kNone || c >= 128) {
                    message_ = "E20: Mark not set";
                    return fail();
                }
                Motion m;
                at = std::min(at, ed.buf.size());
                m.linewise = await_key_ == '\'';
                m.to = m.linewise ? first_nonblank(ed, ed.buf.line_of(at)) : at;
                m.jump = true;
                marked_ = !op_;
                return apply(m);
            }
            case kMacroStart:
                if (c == '=') {  // q=: 'follow' on or off ("1q=" on, "2q=" off)
                    caret_op(ed, {CaretOp::kFollow, 0, counted_ ? static_cast<i64>(count_) : 0, {}});
                    return done();
                }
                if (!ctrl && (c == ':' || c == '/' || c == '?')) {  // q: q/ q?: the command-line window
                    requests_.push_back({VimRequest::kCmdWindow, {}, static_cast<i64>(c)});
                    return done();
                }
                if (c < 128 && std::isalnum(static_cast<int>(c))) {
                    macro_into_ = lower(static_cast<char>(c));
                    macro_append_ = c >= 'A' && c <= 'Z';  // "qA": on the end of what "qa" recorded
                    macro_keys_.clear();
                }
                return done();
            case kMacroPlay: {
                if (c >= 128) return done();
                const char name = c == '@' ? macro_last_ : lower(static_cast<char>(c));
                return mode_ == kVisualLine ? play_on_lines(name) : play(name, total());
            }
            case kObject: {
                u64 lo, hi;
                bool linewise;
                const bool around = await_key_ == 'a';
                if (visual()) {
                    u64 slo, shi;
                    visual_range(ed, &slo, &shi);
                    const bool grown = vstart_ != cur;  // more is selected than the one character Visual mode starts with
                    bool ok;
                    if (grown && (c == 'w' || c == 'W') && cur > vstart_ && mode_ != kVisualBlock) {
                        // More words, as Vim's current_word() adds them: on
                        // from the cursor at the end of what is selected (and
                        // if they run out, as far as they went).
                        const bool big = c == 'W';
                        Peek pk(ed.buf);
                        Walk w{ed, pk, cur};
                        for (u32 i = 0, more = total(); i < more; ++i) {
                            if (w.incl() == -1) break;
                            if (around != (w.cls(big) == 0)) {
                                if (!fwd_word(w, big) && i + 1 < more) break;
                                w.left();
                            } else if (!end_word(w, big, true)) {
                                break;
                            }
                        }
                        if (mode_ == kVisualLine) mode_ = kVisual;
                        go(ed, w.empty() || !w.eol() ? w.at : ed.prev_char(w.at));
                        return done();
                    }
                    if (grown && (c == 'i' || c == 'I')) {  // (again: the block around what is selected)
                        u32 more = total();
                        do ok = text_object(ed, c, around, more++, &lo, &hi, &linewise);
                        while (ok && lo >= slo && hi <= shi);
                        if (ok) lo = std::min(lo, slo), hi = std::max(hi, shi);
                    } else if (c == 'n') {  // (the tree's nodes: an grows what is selected, in shrinks it, by themselves)
                        ok = text_object(ed, c, around, total(), &lo, &hi, &linewise);
                    } else if (grown && (c == 'w' || c == 'W' || c == 'p' || c == 's')) {
                        // More of the same: the next one joins what is selected.
                        if (shi >= ed.buf.size()) return done();
                        ed.move_to(shi, false);
                        ok = text_object(ed, c, around, total(), &lo, &hi, &linewise) && hi > shi;
                        ed.move_to(cur, false);
                        lo = slo;
                    } else {
                        ok = text_object(ed, c, around, total(), &lo, &hi, &linewise);
                        // That is what is selected already: then the one around it.
                        for (u64 back = 1; ok && grown && lo >= slo && hi <= shi && back <= 2; ++back) {
                            ok = slo >= back;
                            if (!ok) break;
                            ed.move_to(slo - back, false);
                            ok = text_object(ed, c, around, total(), &lo, &hi, &linewise);
                            ed.move_to(cur, false);
                        }
                        ok = ok && !(grown && lo >= slo && hi <= shi);
                    }
                    if (!ok) return done();
                    mode_ = linewise ? kVisualLine : kVisual;
                    vstart_ = lo;
                    if ((c == 'p' || c == 'i' || c == 'I') && hi > lo) go(ed, ed.buf.line_start(ed.buf.line_of(hi - 1)));  // (a paragraph: at the start of its last line, as Vim leaves it)
                    else go(ed, hi > lo ? ed.prev_char(hi) : lo);
                    return done();
                }
                if (!text_object(ed, c, around, total(), &lo, &hi, &linewise)) return fail();
                if (hi <= lo && !linewise) {  // (nothing: as in Vim, the cursor goes to it, "c" inserts there, and no register changes)
                    if (op_ == 'c') return insert_at(lo, 1);
                    go(ed, lo);
                    return done();
                }
                const bool adjusted = linewise && !force_ && (c == 'w' || c == 'W' || c == 's');  // (whole lines only by exclusive_trim()'s rule)
                if (force_ == 'V' && !linewise) {  // (dVi(: the lines the object is on)
                    linewise = true;
                    lines_from(ed.buf.line_of(lo), ed.buf.line_of(hi > lo ? hi - 1 : lo) - ed.buf.line_of(lo) + 1, &lo, &hi);
                } else if (force_ == 'v' && linewise) {  // (dvip: the lines' text, as characters)
                    linewise = false;
                }
                if (!linewise && !force_ && op_ == 'd' && deletes_lines(ed, lo, hi, n)) {
                    linewise = true;
                    lines_from(ed.buf.line_of(lo), ed.buf.line_of(hi) - ed.buf.line_of(lo) + 1, &lo, &hi);
                }
                const char op = op_;
                operate(ed, op, lo, hi, linewise);
                if (adjusted && op == 'd') go(ed, first_nonblank(ed, ed.buf.line_of(ed.cursor())));  // (as for a motion)
                return settle();
            }
            case kPrefixG: c |= kG; break;
            case kPrefixGr:  // Neovim's keys for the language server: references, rename, code actions, implementation, type definition
                if (ctrl) return done();
                if (c == 'r') requests_.push_back({VimRequest::kReferences, {}});
                else if (c == 'n') requests_.push_back({VimRequest::kRename, {}});
                else if (c == 'a') requests_.push_back({VimRequest::kActions, {}});
                else if (c == 'i' || c == 't') {
                    remember_jump(ed, cur);
                    requests_.push_back({VimRequest::kPlaces, {}, c == 'i' ? 0 : 1});
                }
                return done();
            case kPrefixBracket: c |= await_key_ == '[' ? kLB : kRB; break;
            case kPrefixZ: {
                if (await_key_ == 'z' && (c == 'j' || c == 'k')) {  // (motions: to the next fold, or the one before)
                    c |= kZ;
                    break;
                }
                if (op_) return done();
                if (await_key_ == 'Z') {
                    if (c == 'Z') requests_.push_back({VimRequest::kSave, {}, 0, false, true});
                    else if (c == 'Q') requests_.push_back({VimRequest::kClose, {}, 0, true, false});
                    return done();
                }
                if (c == 'f') {  // zf{motion}: a fold of the lines it goes over, closed (in Visual mode, of what is selected)
                    if (visual()) {
                        u64 lo, hi;
                        visual_range(ed, &lo, &hi);
                        leave_visual(ed);
                        operate(ed, kOpFold, lo, hi, true);
                        return done();
                    }
                    op_ = kOpFold;
                    return kHandled;
                }
                if (c == 'F') {  // zF: a fold of [count] lines from the cursor's
                    u64 lo, hi;
                    lines_from(line, static_cast<u32>(std::min<u64>(total(), n - line)), &lo, &hi);
                    operate(ed, kOpFold, lo, hi, true);
                    return done();
                }
                if (c == 'd' || c == 'E') {  // zd: the fold at the cursor taken away (its lines shown); zE: every one
                    requests_.push_back({VimRequest::kFold, {}, c == 'd' ? 6 : 7});
                    return done();
                }
                if (c == 'q') {  // zq{motion}: a cursor at each place the motion goes to (in Visual mode, within what is selected)
                    place_lo_ = place_hi_ = kNone;
                    if (visual()) {
                        visual_range(ed, &place_lo_, &place_hi_);
                        leave_visual(ed);
                        go(ed, cur);
                    }
                    op_ = kOpPlace;
                    return kHandled;
                }
                const i64 here = static_cast<i64>(line), rows = static_cast<i64>(view_rows);
                if (c == 'z' || c == '.') requests_.push_back({VimRequest::kScroll, {}, std::max<i64>(0, here - rows / 2)});
                else if (c == 't' || c == '\r') requests_.push_back({VimRequest::kScroll, {}, here});
                else if (c == 'b' || c == '-') requests_.push_back({VimRequest::kScroll, {}, std::max<i64>(0, here - rows + 1)});
                else if (c == 'c' || c == 'C') requests_.push_back({VimRequest::kFold, {}, 0});
                else if (c == 'o' || c == 'O') requests_.push_back({VimRequest::kFold, {}, 1});
                else if (c == 'a' || c == 'A') requests_.push_back({VimRequest::kFold, {}, 2});
                else if (c == 'M') requests_.push_back({VimRequest::kFold, {}, 3});
                else if (c == 'R') requests_.push_back({VimRequest::kFold, {}, 4});
                return done();
            }
            case kPrefixWindow:
                switch (c) {
                    case 'h': requests_.push_back({VimRequest::kFocus, {}, 0}); break;
                    case 'l': requests_.push_back({VimRequest::kFocus, {}, 1}); break;
                    case 'k': requests_.push_back({VimRequest::kFocus, {}, 2}); break;
                    case 'j': requests_.push_back({VimRequest::kFocus, {}, 3}); break;
                    case 'w': requests_.push_back({VimRequest::kFocus, {}, 4}); break;
                    case 'v': requests_.push_back({VimRequest::kSplit, {}, 0}); break;
                    case 's': requests_.push_back({VimRequest::kSplit, {}, 1}); break;
                    case 'n': requests_.push_back({VimRequest::kSplit, {}, 3}); break;  // (:new, an empty one below)
                    // (The split's size, by the editor's commands: Vim's steps are lines, these twentieths.)
                    case '>': requests_.push_back({VimRequest::kCommand, "Make the split wider"}); break;
                    case '<': requests_.push_back({VimRequest::kCommand, "Make the split narrower"}); break;
                    case '+': requests_.push_back({VimRequest::kCommand, "Make the split taller"}); break;
                    case '-': requests_.push_back({VimRequest::kCommand, "Make the split shorter"}); break;
                    case '=': requests_.push_back({VimRequest::kCommand, "Make the splits the same size"}); break;
                    case 'o': requests_.push_back({VimRequest::kCommand, "Close the other splits"}); break;
                    // (blit's own, on letters Vim has no window command on.)
                    case 'u': requests_.push_back({VimRequest::kCommand, "Undo the layout change"}); break;
                    case 'U': requests_.push_back({VimRequest::kCommand, "Redo the layout change"}); break;
                    case 'm': requests_.push_back({VimRequest::kCommand, "Maximize the split (on or off)"}); break;
                    case 'a': requests_.push_back({VimRequest::kCommand, "Lock the split's size (on or off)"}); break;
                    case 'c':
                    case 'q': requests_.push_back({VimRequest::kClose, {}}); break;
                    default:  // (said, not nothing: Ctrl-W x, H J K L and the like are not blit's)
                        if (c >= 0x20 && c < 0x7f) say(std::string("Ctrl-W ") + static_cast<char>(c) + " is not one of blit's (Ctrl-W h j k l w v s n c q o < > + - = u U m a are)");
                        break;
                }
                return done();
            default: break;
        }
    }

    // A count. (A lone 0 is the motion to the start of the line.)
    if (!ctrl && !found_now && c >= '0' && c <= '9' && (c != '0' || counted_)) {
        count_ = std::min<u32>(count_ * 10 + (c - '0'), 99999999);
        counted_ = true;
        return kHandled;
    }
    const u32 times = total();
    const bool counted = counted_ || op_count_;

    // Keys that wait for another.
    if (!ctrl) {
        switch (c) {
            case '"': await_ = kRegisterName; return kHandled;
            case 'f': case 'F': case 't': case 'T':
                await_ = kFindChar;
                await_key_ = static_cast<char>(c);
                return kHandled;
            case 'g': await_ = kPrefixG; return kHandled;
            case '[': case ']':
                await_ = kPrefixBracket;
                await_key_ = static_cast<char>(c);
                return kHandled;
            case 'z': case 'Z':
                if (op_ && c == 'Z') return done();  // (after an operator only zj and zk go on; the key after any z is read, as in Vim)
                await_ = kPrefixZ;
                await_key_ = static_cast<char>(c);
                return kHandled;
            case '\'': case '`':
                await_ = kMarkJump;
                await_key_ = static_cast<char>(c);
                return kHandled;
            case 'i': case 'a':
                if (op_ || visual()) {
                    await_ = kObject;
                    await_key_ = static_cast<char>(c);
                    return kHandled;
                }
                break;
            default: break;
        }
    } else if (c == 'w' && !op_) {
        await_ = kPrefixWindow;
        return kHandled;
    }

    if (c == (kG | 's') && !ctrl) {  // gs: jump labels (an exclusive motion after an operator)
        jump_typed_.clear();
        labels_.clear();
        await_ = kJumpChars;
        message_ = "jump: ";
        return kHandled;
    }
    // Surround and exchange, after "y", "d" and "c": ys, yS, ds, cs, cx.
    if (op_ && !ctrl && !visual()) {
        if (op_ == 'y' && (c == 's' || c == 'S')) {
            op_ = c == 's' ? kOpSurround : kOpSurroundLines;
            return kHandled;
        }
        if ((op_ == 'd' || op_ == 'c') && c == 's') {
            await_ = op_ == 'd' ? kSurroundDelete : kSurroundChange;
            op_ = 0;
            return kHandled;
        }
        if (op_ == 'c' && c == 'x') {
            op_ = kOpExchange;
            return kHandled;
        }
        if (op_ == kOpExchange && c == 'c') {  // cxc: the text marked forgotten
            exchange_.set = false;
            return done();
        }
        if ((op_ == kOpSurround && c == 's') || (op_ == kOpSurroundLines && (c == 'S' || c == 's')) || (op_ == kOpExchange && c == 'x')) {  // yss, ySS, cxx: the line
            if (op_ == kOpSurround) surround_.line_content = true;
            u64 lo, hi;
            lines_from(line, total(), &lo, &hi);
            op_from_ = cur;
            const char doubled = op_;
            operate(ed, doubled, lo, hi, true);
            return settle();
        }
    }
    // v, V and CTRL-V between an operator and its motion force the motion's kind (dv}, dV}, d<C-v>}).
    if (op_ && !visual() && ((!ctrl && (c == 'v' || c == 'V')) || (ctrl && c == 'v'))) {
        force_ = ctrl ? 'b' : static_cast<char>(c);
        return kHandled;
    }
    if (visual() && mode_ != kVisualBlock && !ctrl && (c == 'S' || c == 'X')) {  // Visual S and X: surround or exchange what is selected (in Visual Block mode, Vim's own)
        u64 lo, hi;
        visual_range(ed, &lo, &hi);
        const bool lines = mode_ == kVisualLine;
        leave_visual(ed);
        ed.move_to(lo, false);
        op_from_ = lo;
        operate(ed, c == 'S' ? kOpSurround : kOpExchange, lo, hi, lines);
        return settle();
    }
    // Operators. Twice the same is "these lines"; in Visual mode it is "the selection".
    if (!ctrl) {
        char op = 0;
        switch (c) {
            case 'd': case 'c': case 'y': case '<': case '>': case '!': case '=': op = static_cast<char>(c); break;
            case kG | '~': op = '~'; break;
            case kG | 'u': op = 'u'; break;
            case kG | 'U': op = 'U'; break;
            case kG | '?': op = '?'; break;
            case kG | 'q': op = kOpFormat; break;
            case kG | 'c':
                if (!op_) op = kOpComment;  // (after an operator "gc" is the comment the cursor is in: below)
                break;
            default: break;
        }
        if (op_ && (c == static_cast<u32>(op_) || (op && op == op_) || (op_ == kOpComment && c == 'c') || (op_ == kOpFormat && c == 'q'))) {  // dd, cc, yy, >>, g~~, guu, gUU, g??, gcc, and g~g~
            if (times > 1 && line + 1 >= n) return fail();  // (more lines than one asked for on the last: Vim does nothing)
            u64 lo, hi;
            lines_from(line, times, &lo, &hi);
            op_from_ = std::min(cur, first_nonblank(ed, std::min<u64>(line + times - 1, n - 1)));
            const char doubled = op_;
            operate(ed, doubled, lo, hi, true);
            return settle();
        }
        if (op && visual()) return on_selection(op);
        if (op && !op_) {
            op_ = op;
            op_count_ = counted_ ? count_ : 0;
            count_ = 0;
            counted_ = false;
            return kHandled;
        }
    }

    if (visual() && !ctrl && !found_now && (c == '*' || c == '#')) {
        // What is selected, wherever else it is (Neovim's Visual-mode * and #).
        u64 lo, hi;
        visual_range(ed, &lo, &hi);
        if (hi <= lo) return done();
        pattern_ = Pattern{ed.buf.text(lo, std::min<u64>(hi - lo, 4096)), ignore_case, false, nullptr, {}};
        search_off_ = {};
        search_forward_ = c == '*';
        leave_visual(ed);
        ed.move_to(lo, false);
        if (!search(ed, search_forward_, times)) return fail();
        if (ed.cursor() != cur) remember_jump(ed, cur);
        return done();
    }

    if (op_ == kOpPlace) {
        place_by_motion(ed, c, ctrl, times, counted);
        return done();
    }
    // Motions.
    Motion m;
    repeat_find_ = (c == ';' || c == ',') && !found_now;
    if (op_ == 'c' && (c == 'w' || c == 'W') && kind_of(Peek(ed.buf).at(cur), c == 'W') != 0) {
        // "cw" on a word changes to the end of the word, like "ce" (but on a
        // word's last character the first step stays where it is).
        Peek pk(ed.buf);
        const u64 next = ed.next_char(cur);
        const bool big = c == 'W', last = next >= ed.buf.size() || kind_at(pk, next, big) != kind_at(pk, cur, big);
        if (last && times == 1) {
            m.to = cur;
            m.inclusive = true;
            return apply(m);
        }
        if (!motion(ed, c == 'w' ? 'e' : 'E', false, last ? times - 1 : times, counted, &m)) return done();
        return apply(m);
    }
    if (motion(ed, c, ctrl, times, counted, &m)) {
        if (op_ && (c == 'w' || c == 'W') && m.ok && ed.buf.line_of(m.to) > line) {
            // "dw" with the last word it passes over at the end of a line stops
            // at the end of that line, not in the next one. (On an empty line
            // there is no word to stop after: the motion is the whole line.)
            Peek pk(ed.buf);
            u64 e = m.to;
            while (e > cur && kind_of(pk.at(e - 1), false) == 0) --e;
            bool crossed = false;
            for (u64 i = e; i < m.to && !crossed; ++i) crossed = pk.at(i) == '\n';
            if (crossed && !(e == cur && ed.line_end(line) == ed.buf.line_start(line))) m.to = ed.line_end(ed.buf.line_of(e));
        }
        return apply(m);
    }
    const bool vis = visual();
    if (c == (kG | 'n') || c == (kG | 'N')) {
        // The match of the last search that the cursor is in, or the next
        // one (gN: the one before): selected, or what the operator works on.
        if (pattern_.empty()) {
            message_ = "E35: No previous regular expression";
            return done();
        }
        if (pattern_.bad()) {
            message_ = pattern_.error;
            return fail();
        }
        RegexMatch mm;
        u64 hit;
        const u32 runs = overruns(pattern_);
        if (c == (kG | 'n')) {
            // The first match from the cursor's line on that ends after the
            // cursor (or is an empty one at it); else from the top.
            const u64 ls = ed.buf.line_start(line);
            hit = find(ed.buf, pattern_, ls == 0 ? kNone : ls - 1, true, false, nullptr, ~0ull, &mm);
            while (hit != kNone && mm.end <= cur && !(mm.end == mm.start && mm.start == cur)) hit = find(ed.buf, pattern_, hit, true, false, nullptr, ~0ull, &mm);
            if (hit == kNone) hit = find(ed.buf, pattern_, kNone, true, false, nullptr, ~0ull, &mm);
        } else {
            hit = find(ed.buf, pattern_, cur + 1, false, true, nullptr, ~0ull, &mm);
        }
        if (hit == kNone) {
            message_ = not_found(pattern_, runs);
            return fail();
        }
        highlight_on_ = true;
        // (A match of nothing is taken as the character it stands before.)
        const u64 end = mm.end > hit ? std::min(mm.end, ed.buf.size()) : std::min(ed.next_char(hit), ed.buf.size());
        if (op_) {
            const char op = op_;
            ed.move_to(hit, false);
            operate(ed, op, hit, end, false);
            return settle();
        }
        if (!vis) mode_ = kVisual, vstart_ = hit;
        go(ed, ed.prev_char(end));
        return done();
    }
    if (op_ && c == (kG | 'c')) {
        // The comment the cursor is in, as whole lines: "dgc", and "gcgc" to take the markers off it.
        if (comment_left.empty() || !commented(ed, line)) return done();
        u64 l0 = line, l1 = line;
        while (l0 > 0 && commented(ed, l0 - 1)) --l0;
        while (l1 + 1 < n && commented(ed, l1 + 1)) ++l1;
        u64 lo, hi;
        lines_from(l0, l1 - l0 + 1, &lo, &hi);
        const char op = op_;
        operate(ed, op, lo, hi, true);
        return settle();
    }
    if (op_ && !ctrl && (c == '/' || c == '?')) return open_line(static_cast<char>(c), kNormal);  // "d/word": up to where it is found
    if (op_) return done();  // an operator and then something that is no motion: nothing

    // {Visual}CTRL-A and CTRL-X: the first number in what is selected on each
    // line, up or down by the count; g CTRL-A and g CTRL-X by the count more
    // on each line that has one than on the one before (1, 2, 3 ...).
    if (vis && ctrl && (c == 'a' || c == 'x' || c == (kG | 'a') || c == (kG | 'x'))) {
        if (refuse()) return done();
        u64 lo, hi, bl0 = 0, bl1 = 0;
        u32 bc0 = 0, bc1 = 0;
        visual_range(ed, &lo, &hi);
        const bool blockwise = mode_ == kVisualBlock && block(ed, &bl0, &bl1, &bc0, &bc1);
        const Mode was = mode_;
        const u64 l0 = blockwise ? bl0 : ed.buf.line_of(lo), l1 = blockwise ? bl1 : ed.buf.line_of(hi > lo ? hi - 1 : lo);
        const long long step = ((c & 0xFF) == 'a' ? 1 : -1) * static_cast<long long>(times);
        const bool rising = (c & kG) != 0;
        long long by = step;
        leave_visual(ed);
        for (u64 l = l0; l <= l1 && l < lines_of(ed); ++l) {
            const u64 ls = ed.buf.line_start(l), le = ed.line_end(l);
            size_t from = 0, limit = static_cast<size_t>(le - ls);
            if (blockwise) {
                from = static_cast<size_t>(ed.off_at(l, bc0) - ls);
                limit = static_cast<size_t>(ed.off_at(l, bc1) - ls);
            } else if (was == kVisual) {
                if (l == l0) from = static_cast<size_t>(lo - ls);
                if (l == ed.buf.line_of(hi > lo ? hi - 1 : lo)) limit = static_cast<size_t>(std::min(hi, le) - ls);
            }
            if (from >= limit) continue;
            const std::string text = ed.buf.text(ls + from, limit - from);  // (a number partly selected: only those digits, as in Vim)
            size_t a = 0, b = 0;
            std::string out;
            if (!bump_number(text, 0, by, &a, &b, &out)) continue;
            ed.replace(ls + from + a, ls + from + b, out);
            if (rising) by += step;
        }
        changing_ = true;
        go(ed, blockwise ? std::min(ed.off_at(l0, bc0), line_last(ed, l0)) : std::min(lo, ed.buf.size()));
        return done();
    }
    // Everything else.
    if (ctrl) {
        const i64 rows = static_cast<i64>(view_rows), top = static_cast<i64>(view_top), here = static_cast<i64>(line), last = static_cast<i64>(n) - 1;
        auto page = [&](i64 by) {  // the view and the cursor, both by so many lines
            requests_.push_back({VimRequest::kScroll, {}, std::clamp<i64>(top + by, 0, last)});
            Motion mv;
            mv.to = std::min(ed.off_at(static_cast<u64>(std::clamp<i64>(here + by, 0, last)), want_col_), line_last(ed, static_cast<u64>(std::clamp<i64>(here + by, 0, last))));
            go(ed, mv.to, true);
        };
        switch (c) {
            case 'r':
                if (refuse()) return done();
                // The cursor goes to where the text changed; or, as Vim has
                // it, where it was before the change, if that was on the line
                // the change starts on or the one above it (after "o").
                for (u32 i = 0; i < times && ed.redo(); ++i) {
                    const u64 at = std::min(ed.changed_at(), ed.buf.size()), was = std::min(ed.step_cursor(), ed.buf.size());
                    const u64 l = ed.buf.line_of(at), wl = ed.buf.line_of(was);
                    go(ed, wl == l || wl + 1 == l ? was : at);
                }
                return done();
            case 'd': page(counted ? times : rows / 2); return done();
            case 'u': page(-(counted ? static_cast<i64>(times) : rows / 2)); return done();
            case 'f': page(std::max<i64>(1, rows - 2) * times); return done();
            case 'b': page(-std::max<i64>(1, rows - 2) * static_cast<i64>(times)); return done();
            case 'e':
            case 'y': {
                const i64 to = std::clamp<i64>(top + (c == 'e' ? 1 : -1) * static_cast<i64>(times), 0, last);
                requests_.push_back({VimRequest::kScroll, {}, to});
                // The cursor stays on its line unless that leaves the view.
                const i64 keep = std::clamp<i64>(here, to, to + rows - 1);
                if (keep != here) go(ed, std::min(ed.off_at(static_cast<u64>(std::min(keep, last)), want_col_), line_last(ed, static_cast<u64>(std::min(keep, last)))), true);
                return done();
            }
            case 'o':
            case 'i': {
                // Back and forward through the places long moves started from.
                // (With nowhere to go back to in this document, the application
                // is asked: it knows where a "go to definition" came from.)
                if (on_jump) { requests_.push_back({VimRequest::kBack, {}, c == 'o' ? -static_cast<i64>(times) : static_cast<i64>(times)}); return done(); }
                bool went = false;
                for (u32 i = 0; i < times; ++i) {
                    if (c == 'o') {
                        if (jumps_.empty()) break;
                        if (jump_at_ >= jumps_.size()) {  // setting out: here is where <C-i> comes back to
                            list_jump(ed, ed.cursor());
                            jump_at_ = jumps_.size() - 1;
                        }
                        if (jump_at_ == 0) break;
                        --jump_at_;
                    } else {
                        if (jump_at_ + 1 >= jumps_.size()) break;
                        ++jump_at_;
                    }
                    prev_jump_ = ed.cursor();
                    go(ed, jumps_[jump_at_]);
                    went = true;
                }
                if (!went && c == 'o') requests_.push_back({VimRequest::kBack, {}});
                return done();
            }
            case 'v':
                if (mode_ == kVisualBlock) {
                    leave_visual(ed);
                } else {
                    if (!vis) vstart_ = cur;
                    mode_ = kVisualBlock;
                }
                return done();
            case 'l':
                highlight_on_ = false;
                requests_.push_back({VimRequest::kNoHighlight, {}});
                caret_op(ed, {CaretOp::kClear, 0, 0, {}});  // (and the carets go, Neovim's)
                return done();
            case ']':
                remember_jump(ed, cur);
                requests_.push_back({VimRequest::kDefinition, {}});
                return done();
            case 't': requests_.push_back({VimRequest::kBack, {}}); return done();  // back from where <C-]> went
            case '^':
            case '6': requests_.push_back({VimRequest::kAlternate, {}, counted ? static_cast<i64>(times) : 0}); return done();  // the file shown here before
            case kG | 'a':  // g CTRL-A with carets: a number at each, counting up from 1 (or the count)
                if (ed.multi() || !ed.on_primary()) {
                    caret_op(ed, {CaretOp::kCounter, 0, counted ? static_cast<i64>(times) : 1, {}});
                    changing_ = true;
                    return done();
                }
                [[fallthrough]];
            case 'a':
            case 'x': {
                // The number under or after the cursor, up or down by the count (bump_number).
                if (refuse()) return done();
                const u64 start = ed.buf.line_start(line), end = ed.line_end(line);
                const std::string text = ed.buf.text(start, end - start);
                size_t a = 0, b = 0;
                std::string out;
                const long long by = ((c & 0xFF) == 'a' ? 1 : -1) * static_cast<long long>(times);
                if (!bump_number(text, static_cast<size_t>(cur - start), by, &a, &b, &out)) return done();
                ed.replace(start + a, start + b, out);
                changing_ = true;
                go(ed, start + a + out.size() - 1);
                return done();
            }
            default: return done();
        }
    }
    if (vis) {
        u64 lo, hi;
        visual_range(ed, &lo, &hi);
        const bool blockwise = mode_ == kVisualBlock;
        switch (c) {
            case 'v':
            case 'V': {
                const Mode want = c == 'v' ? kVisual : kVisualLine;
                if (mode_ == want) leave_visual(ed);
                else mode_ = want;
                return done();
            }
            case 'o':
            case 'O': {
                // The cursor to the other end of what is selected. (O in a
                // block: to the other side, on the same line.)
                if (c == 'O' && blockwise) {
                    const u64 la = ed.buf.line_of(std::min(vstart_, ed.buf.size()));
                    const u32 ca = ed.col_between(ed.buf.line_start(la), std::min(vstart_, ed.buf.size())), cb = ed.col_between(ed.buf.line_start(line), cur);
                    vstart_ = std::min(ed.off_at(la, cb), line_last(ed, la));
                    go(ed, std::min(ed.off_at(line, ca), line_last(ed, line)));
                    return done();
                }
                const u64 other = vstart_;
                vstart_ = cur;
                go(ed, other);
                return done();
            }
            // The capitals are for whole lines; in a block, D and C are to the end of each line.
            case 'x': return on_selection('d');
            case 'X': return on_selection('d', !blockwise);
            case 's': return on_selection('c');
            case 'S': case 'R': return on_selection('c', true);
            case 'Y': return on_selection('y', !blockwise);
            case 'D':
            case 'C':
                if (!blockwise) return on_selection(c == 'D' ? 'd' : 'c', true);
                block_do(ed, static_cast<char>(c));
                return settle();
            case 'I':
            case 'A': {
                if (blockwise) {
                    block_do(ed, static_cast<char>(c));
                    return settle();
                }
                // At the start of the first line selected, or the end of the last.
                const u64 l0 = ed.buf.line_of(lo), l1 = ed.buf.line_of(hi > lo ? hi - 1 : lo);
                leave_visual(ed);
                return insert_at(c == 'I' ? ed.buf.line_start(l0) : ed.line_end(l1), times);
            }
            case '~': return on_selection('~');
            case 'u': return on_selection('u');
            case 'U': return on_selection('U');
            case 'r': await_ = kReplaceChar; return kHandled;
            case 'Q': {  // a cursor on each line selected, in the cursor's column; 'follow' on
                const u64 l0 = ed.buf.line_of(lo), l1 = hi > lo ? ed.buf.line_of(hi - 1) : l0;
                const u32 col = ed.col_between(ed.buf.line_start(line), cur);
                std::vector<u64> at;
                for (u64 l = l0; l <= l1; ++l)
                    if (l != line) at.push_back(std::min(ed.off_at(l, col), line_last(ed, l)));
                leave_visual(ed);
                go(ed, cur);
                caret_op(ed, {CaretOp::kAdd, 0, 0, std::move(at)});
                caret_op(ed, {CaretOp::kFollow, 0, 1, {}});
                return done();
            }
            case 'J':
            case kG | 'J': {
                const u64 l0 = ed.buf.line_of(lo), l1 = hi > lo ? ed.buf.line_of(hi - 1) : l0;
                leave_visual(ed);
                ed.move_to(ed.buf.line_start(l0), false);
                count_ = static_cast<u32>(std::max<u64>(2, l1 - l0 + 1));
                counted_ = true;
                if (c != 'J') await_ = kPrefixG;
                VimKey join;
                join.ch = 'J';
                return normal_key(ed, join);
            }
            case 'p':
            case 'P': {
                // What is selected goes; what the register holds takes its place.
                if (blockwise) {
                    block_do(ed, 'p');
                    return done();
                }
                const auto held = fetch(reg_);
                const bool linewise = mode_ == kVisualLine;
                if (held->text.empty()) {  // (as put() says it; what is selected stays in the text)
                    leave_visual(ed);
                    message_ = "E353: Nothing in register";
                    return done();
                }
                if (refuse()) return done();
                leave_visual(ed);
                std::string old = ed.buf.text(lo, hi - lo);
                const u64 point = ed.save_point();
                ed.begin_group();
                put_over(ed, lo, hi, linewise, *held, false);
                ed.end_group();
                if (c == 'p') regs_['"'] = std::make_shared<const Register>(Register{std::move(old), linewise});  // (P keeps the register: it can be put again)
                put_told(ed, point, held, [this, lo = lo, hi = hi, linewise](Editor& e, const Register& r, bool fit) { put_over(e, lo, hi, linewise, r, fit); });
                return done();
            }
            case ':':
                leave_visual(ed);
                open_line(':', kNormal);
                cmd_ = "'<,'>";
                return kHandled;
            default: break;
        }
    }
    switch (c) {
        case 'i': return insert_at(cur, times);
        case 'a': return insert_at(ed.line_end(line) > cur ? ed.next_char(cur) : cur, times);
        case 'I': return insert_at(first_nonblank(ed, line), times);
        case 'A': return insert_at(ed.line_end(line), times);
        case 'o':
        case 'O': {
            // A new line below (or above), as far in as this one, and Insert mode on it.
            if (refuse()) return done();
            std::string indent = indent_of(ed, line);
            if (indent_rules && c == 'o') indent = indent_after(*indent_rules, ed, line, ed.line_end(line), std::move(indent), shift, comment_left);  // (as Enter at its end would)
            const std::string nl = line_break(ed);
            clear_pending();
            ed.begin_group();
            if (c == 'o') {
                const u64 end = ed.line_end(line);
                ed.replace(end, end, nl + indent);
                ed.move_to(end + nl.size() + indent.size(), false);
            } else {
                const u64 start = ed.buf.line_start(line);
                ed.replace(start, start, indent + nl);
                ed.move_to(start + indent.size(), false);
            }
            enter_insert(ed, times);
            insert_prefix_ = nl + indent;  // "3o": two more lines of what is typed
            auto_indent_ = true;
            ed.end_group();
            return kHandled;
        }
        case kG | 'I': return insert_at(ed.buf.line_start(line), times);
        case kG | 'i': return insert_at(last_insert_at_ == kNone ? cur : std::min(last_insert_at_, ed.buf.size()), times);  // where Insert mode was last left (if it has been)
        case 'x': case 'X': case 's': case 'D': case 'C': case 'Y': case 'S': {
            // Short for an operator and a motion.
            static const struct {
                char key, op;
                const char* move;
            } shorts[] = {{'x', 'd', "l"}, {'X', 'd', "h"}, {'s', 'c', "l"}, {'D', 'd', "$"}, {'C', 'c', "$"}, {'Y', 'y', "$"}, {'S', 'c', nullptr}};
            for (const auto& s : shorts) {
                if (static_cast<u32>(s.key) != c) continue;
                if (ed.line_end(line) == ed.buf.line_start(line) && (c == 'x' || c == 'X')) return done();  // nothing to delete on an empty line
                op_ = s.op;
                if (!s.move) {  // S: the whole line
                    if (times > 1 && line + 1 >= n) return fail();
                    u64 lo, hi;
                    lines_from(line, times, &lo, &hi);
                    operate(ed, 'c', lo, hi, true);
                    return settle();
                }
                Motion mv;
                if (!motion(ed, static_cast<u32>(*s.move), false, times, counted, &mv)) return done();
                if (c == 's' && !mv.ok) {  // "s" on an empty line is "i"
                    mv.ok = true;
                    mv.to = cur;
                }
                return apply(mv);
            }
            return done();
        }
        case 'r': await_ = kReplaceChar; return kHandled;
        case 'R':
            if (refuse()) return done();
            clear_pending();
            enter_insert(ed, 1, kReplace);
            return kHandled;
        case 'J':
        case kG | 'J': {
            // The next line onto the end of this one, with one space between.
            if (refuse()) return done();
            const u32 joins = std::max<u32>(1, times > 1 ? times - 1 : 1);
            ed.begin_group();
            u64 at = cur;
            const u64 last = std::min<u64>(line + joins, lines_of(ed) - 1);
            const bool many = last - line > kManyLines;
            if (many) {
                // Many lines: they are joined a megabyte at a time, an edit for each.
                u64 e = ed.line_end(line), end = ed.line_end(last);  // where the joined line ends, and where the last one does
                char before = ' ';  // the last character of the joined line so far
                if (e > ed.buf.line_start(line)) ed.buf.read(e - 1, &before, 1);
                std::string was, out;
                while (e < end) {
                    u64 b = std::min(end, e + kEditMost);
                    was = ed.buf.text(e, b - e);  // a line break, a line, a line break, a line...
                    const size_t first = was[0] == '\r' ? 1 : 0;  // (the first line break's newline)
                    if (b < end) {
                        size_t cut = was.rfind('\n');
                        if (cut == first) {  // one line longer than all that: the whole of it
                            const u64 next = next_line_start(ed.buf, b);
                            b = std::min(end, next < ed.buf.size() || (next > 0 && Peek(ed.buf).at(next - 1) == '\n') ? next - 1 : next);
                            if (b > e && b < end && Peek(ed.buf).at(b - 1) == '\r') --b;
                            was = ed.buf.text(e, b - e);
                        } else {
                            if (cut > 0 && was[cut - 1] == '\r') --cut;
                            was.resize(cut);
                            b = e + cut;
                        }
                    }
                    out.clear();
                    for (size_t from = 0; from < was.size();) {
                        if (was[from] == '\r') ++from;
                        ++from;  // (the newline)
                        const size_t nl = was.find('\n', from);
                        size_t stop = nl == std::string::npos ? was.size() : nl;
                        if (nl != std::string::npos && stop > from && was[stop - 1] == '\r') --stop;
                        std::string_view next(was.data() + from, stop - from);
                        at = e + out.size();
                        if (c == 'J') {
                            size_t lead = 0;
                            while (lead < next.size() && (next[lead] == ' ' || next[lead] == '\t')) ++lead;
                            next.remove_prefix(keep_marked(next, lead));
                            if (before != ' ' && before != '\t' && !next.empty() && next[0] != ')') out += ' ';
                            if (!next.empty()) before = next.back();
                        }
                        out += next;
                        from = stop;
                    }
                    if (!ed.replace(e, b, out)) out = was;  // (refused: as it was)
                    end = end + out.size() - (b - e);
                    e += out.size();
                }
                ed.move_to(at, false);
            }
            for (u32 i = 0; !many && i < joins && ed.buf.line_of(ed.cursor()) + 1 < lines_of(ed); ++i) {
                const u64 l = ed.buf.line_of(ed.cursor()), end = ed.line_end(l);
                const u64 next = c == 'J' ? first_nonblank(ed, l + 1) : ed.buf.line_start(l + 1);
                char before = ' ', after = 0;
                if (end > ed.buf.line_start(l)) ed.buf.read(end - 1, &before, 1);
                ed.buf.read(next, &after, 1);
                const bool space = c == 'J' && before != ' ' && before != '\t' && after != ')' && next < ed.line_end(l + 1);
                ed.replace(end, next, space ? " " : "");
                at = end;
                ed.move_to(at, false);
            }
            ed.end_group();
            changing_ = true;
            go(ed, at);
            return done();
        }
        case '~': {
            if (refuse()) return done();
            u64 end = cur;
            const u64 limit = ed.line_end(line);
            for (u32 i = 0; i < times && end < limit; ++i) end = ed.next_char(end);
            if (end > cur) {
                const u64 size0 = ed.buf.size();
                operate(ed, '~', cur, end, false);
                end = end + ed.buf.size() - size0;  // (a letter whose other case is longer or shorter: "ſ" is two bytes, "S" one)
            }
            go(ed, std::min(end, line_last(ed, line)));
            return done();
        }
        case 'p': put(ed, false, times); return done();
        case 'P': put(ed, true, times); return done();
        case kG | 'p': put(ed, false, times, true); return done();
        case kG | 'P': put(ed, true, times, true); return done();
        case kRB | 'p': put(ed, false, times, false, true); return done();  // ]p: lines put after, at this line's indentation
        case kLB | 'p':  // [p [P ]P: before it
        case kLB | 'P':
        case kRB | 'P': put(ed, true, times, false, true); return done();
        case kLB | 'y':  // [y ]y: what was just put changed for the copy before it, or after
        case kRB | 'y': {
            const i64 by = c == (kLB | 'y') ? -static_cast<i64>(times) : static_cast<i64>(times);
            clear_pending();
            const bool found = put_other && put_other(by);
            failed_ = !found;
            return done();
        }
        case '&':
        case kG | '&':
            // The last :s again: on this line, or (g&) on every line with its flags.
            if (last_sub_.empty()) {
                message_ = "E35: No previous regular expression";
                return done();
            }
            // (Neovim's & is ":&&": the flags are kept.)
            if (c == '&') substitute(ed, line, line, last_sub_, true);
            else substitute(ed, 0, n - 1, last_sub_, true);
            changing_ = true;
            return done();
        case kG | ';':
        case kG | ',': {
            // Back (g;) and forward (g,) through the places changes were made.
            if (changes_.empty()) {
                message_ = "E664: changelist is empty";
                return fail();
            }
            const bool back = c == (kG | ';');
            if (back ? change_at_ == 0 : change_at_ + 1 >= changes_.size()) {
                message_ = back ? "E662: At start of changelist" : "E663: At end of changelist";
                return fail();
            }
            change_at_ = back ? (change_at_ > times ? change_at_ - times : 0) : std::min<size_t>(change_at_ + times, changes_.size() - 1);
            Motion mv;
            mv.to = std::min(changes_[change_at_], ed.buf.size());
            mv.jump = true;
            return apply(mv);
        }
        case kG | 'f': {
            // The file whose name is under the cursor.
            const u64 start = ed.buf.line_start(line), end = ed.line_end(line);
            const std::string text = ed.buf.text(start, end - start);
            auto in_name = [&](size_t i) { return i < text.size() && !std::strchr(" \t\"'<>()[]{},;|=`", text[i]) && text[i]; };
            size_t a = static_cast<size_t>(cur - start), b = a;
            if (!in_name(a)) return done();
            while (a > 0 && in_name(a - 1)) --a;
            while (in_name(b)) ++b;
            requests_.push_back({VimRequest::kOpen, text.substr(a, b - a), 1});
            return done();
        }
        case kG | 'x': {
            // The link under the cursor: the server's, else the address or
            // file name written there (up to a space, a quote or an angle bracket).
            const u64 start = ed.buf.line_start(line), end = ed.line_end(line);
            const std::string text = ed.buf.text(start, end - start);
            auto in_name = [&](size_t i) { return i < text.size() && !std::strchr(" \t\"'<>`", text[i]) && text[i]; };
            size_t a = static_cast<size_t>(cur - start), b = a;
            if (in_name(a)) {
                while (a > 0 && in_name(a - 1)) --a;
                while (in_name(b)) ++b;
            }
            requests_.push_back({VimRequest::kLink, text.substr(a, b - a)});
            return done();
        }
        case 'u':
            if (refuse()) return done();
            for (u32 i = 0; i < times && ed.undo(); ++i) go(ed, ed.cursor());  // (back where it was before the change)
            return done();
        case kG | '-':
        case kG | '+':
            // Back and on through the undo tree's states in the order they
            // were made, whatever branch each is on.
            if (refuse()) return done();
            if (!ed.undo_time(c == (kG | '-') ? -static_cast<i64>(times) : static_cast<i64>(times))) message_ = c == (kG | '-') ? "Already at oldest change" : "Already at newest change";
            go(ed, std::min(ed.cursor(), ed.buf.size()));
            return done();
        case 'U': {
            // The changes made one after another on the last line changed, all
            // undone at once (itself a change: u undoes it, U again redoes them).
            if (refuse()) return done();
            if (uline_at_ == kNone || uline_at_ > ed.buf.size()) return fail();
            const u64 l = ed.buf.line_of(uline_at_), ls = ed.buf.line_start(l), le = ed.line_end(l);
            if (ls != uline_at_) return fail();
            std::string now = ed.buf.text(ls, le - ls);
            ed.replace(ls, le, uline_text_);
            uline_text_ = std::move(now);
            changing_ = true;
            go(ed, ls);
            return done();
        }
        // The argument, item or statement at the cursor changed places with
        // the one after it or before it; a list split or joined.
        case kG | ')':
        case kG | '(':
        case kG | '|':
            if (op_ || visual()) return fail();
            structure(ed, c == (kG | ')') ? StructEdit::kNext : c == (kG | '(') ? StructEdit::kPrevious : StructEdit::kSplit, times);
            return done();
        case '.': {
            if (dot_.empty() || replaying_) return done();
            clear_pending();
            // A numbered register goes on to the next, as in Vim: "1p and
            // then . . puts "2 and "3 (what was deleted before, and before that).
            {
                auto plain = [&](size_t i) { return i < dot_.size() && dot_[i].kind == VimKey::kChar && !dot_[i].ctrl ? dot_[i].ch : 0; };
                size_t i = 0;
                while (plain(i) >= '0' && plain(i) <= '9') ++i;
                if (plain(i) == '"' && plain(i + 1) >= '1' && plain(i + 1) < '9') ++dot_[i + 1].ch;
            }
            std::vector<VimKey> again = dot_;
            u32 repeats = times;
            if (counted) {
                // A count here takes the place of the count the command had (before or after its operator), and is kept for the next ".".
                auto digit = [&](size_t i, char lo) { return i < again.size() && again[i].kind == VimKey::kChar && !again[i].ctrl && again[i].ch >= static_cast<u32>(lo) && again[i].ch <= '9'; };
                auto skip_count = [&](size_t i) {
                    if (!digit(i, '1')) return i;
                    while (digit(i, '0')) ++i;
                    return i;
                };
                size_t at = 0;
                std::vector<VimKey> out;
                if (again.size() > 1 && again[0].kind == VimKey::kChar && again[0].ch == '"') out.assign(again.begin(), again.begin() + 2), at = 2;
                for (const char d : std::to_string(times)) out.push_back(VimKey{VimKey::kChar, static_cast<u32>(d), false});
                at = skip_count(at);
                if (at < again.size() && again[at].kind == VimKey::kChar && !again[at].ctrl && again[at].ch < 128 && again[at].ch && std::strchr("dcy<>", static_cast<int>(again[at].ch))) out.push_back(again[at++]), at = skip_count(at);
                out.insert(out.end(), again.begin() + static_cast<std::ptrdiff_t>(at), again.end());
                again = out;
                dot_ = again;
                repeats = 1;
            }
            replaying_ = true;
            ed.begin_group();
            for (u32 i = 0; i < repeats; ++i)
                for (const VimKey& key : again) feed(ed, key);
            ed.end_group();
            replaying_ = false;
            return kHandled;
        }
        case 'v':
        case 'V':
            vstart_ = cur;
            vis_eol_ = false;
            mode_ = c == 'v' ? kVisual : kVisualLine;
            return done();
        case kG | 'v':
            if (last_vstart_ == kNone) return fail();  // (nothing has been selected yet)
            mode_ = last_vmode_;
            vstart_ = std::min(last_vstart_, ed.buf.size());
            go(ed, last_vend_);
            return done();
        case 'q':
            if (macro_into_) {  // stop recording (this "q" is no part of it)
                if (!macro_keys_.empty()) macro_keys_.pop_back();
                if (macro_append_) macros_[macro_into_].insert(macros_[macro_into_].end(), macro_keys_.begin(), macro_keys_.end());
                else macros_[macro_into_] = macro_keys_;
                macro_last_ = macro_rec_ = macro_into_;
                macro_into_ = 0;
                return done();
            }
            await_ = kMacroStart;
            return kHandled;
        case '@': await_ = kMacroPlay; return kHandled;
        case 'Q':  // a cursor here, or none ("1Q" only adds, "2Q" only takes away)
            caret_op(ed, {CaretOp::kToggle, cur, counted ? static_cast<i64>(count_) : 0, {}});
            return done();
        case kG | 'Q':  // the last carets back, and the primary where it was
            caret_op(ed, {CaretOp::kRestore, 0, 0, {}});
            return done();
        case 'm': await_ = kMarkSet; return kHandled;
        case ':':
        case '/':
        case '?': return open_line(static_cast<char>(c), vis && c != ':' ? mode_ : kNormal);
        // Neovim's bracket keys: [b ]b to the tab before and after ([B ]B the
        // first and last), [d ]d to the diagnostic before and after ([D ]D),
        // [<Space> ]<Space> an empty line above or below; and [c ]c.
        case kLB | 'b': requests_.push_back({VimRequest::kTab, {}, -static_cast<i64>(times)}); return done();
        case kRB | 'b': requests_.push_back({VimRequest::kTab, {}, static_cast<i64>(times)}); return done();
        case kLB | 'B': requests_.push_back({VimRequest::kTab, "first"}); return done();
        case kRB | 'B': requests_.push_back({VimRequest::kTab, "last"}); return done();
        case kLB | 'd': requests_.push_back({VimRequest::kDiagnostic, {}, -static_cast<i64>(times)}); return done();
        case kRB | 'd': requests_.push_back({VimRequest::kDiagnostic, {}, static_cast<i64>(times)}); return done();
        case kLB | 'D': requests_.push_back({VimRequest::kDiagnostic, "first"}); return done();
        case kRB | 'D': requests_.push_back({VimRequest::kDiagnostic, "last"}); return done();
        // ([c ]c: to the git change before and after, as in Vim's diff mode.)
        case kLB | 'c': requests_.push_back({VimRequest::kChange, {}, -static_cast<i64>(times)}); return done();
        case kRB | 'c': requests_.push_back({VimRequest::kChange, {}, static_cast<i64>(times)}); return done();
        // ([l ]l, [L ]L: the same for the location list, as :lprev :lnext :lfirst :llast.)
        case kLB | 'l':
        case kRB | 'l':
        case kLB | 'L':
        case kRB | 'L': {
            VimRequest q{VimRequest::kEx, c == (kLB | 'l') || c == (kRB | 'l') ? std::to_string(times) : std::string()};
            q.name = c == (kLB | 'l') ? "lprev" : c == (kRB | 'l') ? "lnext" : c == (kLB | 'L') ? "lfirst" : "llast";
            requests_.push_back(std::move(q));
            return done();
        }
        // ([q ]q: the quickfix list's entry before and after, [Q ]Q its first and last, as :cprev :cnext :cfirst :clast.)
        case kLB | 'q':
        case kRB | 'q':
        case kLB | 'Q':
        case kRB | 'Q': {
            VimRequest q{VimRequest::kEx, c == (kLB | 'q') || c == (kRB | 'q') ? std::to_string(times) : std::string()};
            q.name = c == (kLB | 'q') ? "cprev" : c == (kRB | 'q') ? "cnext" : c == (kLB | 'Q') ? "cfirst" : "clast";
            requests_.push_back(std::move(q));
            return done();
        }
        case kLB | ' ':
        case kRB | ' ': {
            if (refuse()) return done();
            const bool above = c == (kLB | ' ');
            const u64 at = above ? ed.buf.line_start(line) : ed.line_end(line);
            std::string breaks;
            for (u32 i = 0; i < times; ++i) breaks += line_break(ed);
            ed.replace(at, at, breaks);
            changing_ = true;
            go(ed, above ? cur + breaks.size() : cur, true);
            return done();
        }
        case kG | 't': requests_.push_back({VimRequest::kTab, {}, 1}); return done();
        case kG | 'T': requests_.push_back({VimRequest::kTab, {}, -1}); return done();
        case kG | 'r':  // (Neovim's: gr waits for another key, grr grn gra gri grt)
            await_ = kPrefixGr;
            return kHandled;
        case kG | 'd':
            remember_jump(ed, cur);
            requests_.push_back({VimRequest::kDefinition, {}});
            return done();
        case kG | 'D':  // (Vim's own gD: the declaration, here the server's)
            remember_jump(ed, cur);
            requests_.push_back({VimRequest::kPlaces, {}, 2});
            return done();
        case kG | 'y':
            remember_jump(ed, cur);
            requests_.push_back({VimRequest::kPlaces, {}, 1});
            return done();
        case kG | 'O': requests_.push_back({VimRequest::kOutline, {}}); return done();
        case 'K': requests_.push_back({VimRequest::kHover, {}}); return done();
        default:
            for (const VimCommandKey& v : kVimCommands)
                if (c == (kG | static_cast<u32>(v.key))) requests_.push_back({VimRequest::kCommand, std::string(v.title)});
            return done();
    }
}

// ---------------------------------------------------------------- the command line

void Vim::open_command(Editor& ed, char kind, std::string_view text, bool selected) {
    if (confirm_.on) confirm_end(ed);
    if (mode_ == kInsert || mode_ == kReplace || insert_once_) leave_insert(ed);
    if (visual()) leave_visual(ed);
    if (mode_ == kCommand) mode_ = cmd_return_;
    clear_pending();
    cmd_op_ = cmd_reg_ = 0;
    cmd_count_ = 1;
    cmd_ctrl_r_ = false;
    mode_ = kCommand;
    cmd_return_ = kNormal;
    cmd_kind_ = kind;
    cmd_ = std::string(text);
    cmd_at_ = std::string::npos;
    cmd_selected_ = selected && !cmd_.empty();
    cmd_origin_ = ed.cursor();
    saved_pattern_ = pattern_;
    saved_highlight_ = highlight_on_;
    previewed_ = false;
    preview_ = {};
    inc_rev_ = ~0ull;
    history_at_ = history_.size();
    message_.clear();
    if (kind != ':' && !cmd_.empty()) incsearch(ed);
}

// Shows where the search being typed would land (incsearch).
void Vim::incsearch(Editor& ed) {
    pattern_ = typed_pattern(std::string_view(cmd_).substr(0, search_offset_at(cmd_, cmd_kind_)));
    highlight_on_ = true;
    u64 hit = kNone;
    if (!pattern_.empty() && !pattern_.bad()) {  // (half a pattern, "\(" on its way to "\(a\)", finds nothing yet)
        const bool forward = cmd_kind_ == '/';
        const Pattern& was = inc_pattern_;
        // Text typed onto the end: a match of this is a match of what was
        // there before, so none comes before the one found then.
        const bool longer = inc_rev_ == ed.revision() && !pattern_.re && !was.re && !was.bad() && !pattern_.word && !was.word &&
                            pattern_.ignore_case == was.ignore_case && pattern_.text.size() > was.text.size() && pattern_.text.starts_with(was.text);
        const u64 o = cmd_origin_, h = inc_hit_, size = ed.buf.size();
        if (!longer) hit = find(ed.buf, pattern_, o, forward, true);
        else if (h != kNone && forward) hit = find(ed.buf, pattern_, h - 1, true, true, nullptr, h > o ? size - h + o + 1 : o + 1 - h);
        else if (h != kNone) hit = find(ed.buf, pattern_, h + 1, false, true, nullptr, h < o ? h + 1 + size - o : h - o + 1);
        inc_pattern_ = pattern_;
        inc_hit_ = hit;
        inc_rev_ = ed.revision();
    }
    const Mode keep = mode_;
    mode_ = kNormal;  // (so that the cursor is put on a character)
    go(ed, hit == kNone ? cmd_origin_ : hit);
    mode_ = keep;
    jumped_ = true;  // (to the match, or back: shown as a jump's place is)
}

// Text typed or put on the command line, at its cursor.
void Vim::put_on_command(std::string_view text) {
    const size_t at = cmd_cursor();
    cmd_.insert(at, text);
    cmd_at_ = at + text.size() >= cmd_.size() ? std::string::npos : at + text.size();
}

bool Vim::global_mark(char c, u64* buffer, u64* off, std::string* path, u64* line, u64* col) const {
    for (const auto& [key, at] : marks_)
        if ((key & 0xFF) == static_cast<u8>(c)) return *buffer = key / 256, *off = at, true;
    for (const auto& [p, those] : file_marks_)
        for (const FileMark& f : those)
            if (f.name == c) return *buffer = 0, *path = p, *line = f.line, *col = f.col, true;
    return false;
}

u32 Vim::command_key(Editor& ed, const VimKey& k) {
    const bool searching = cmd_kind_ != ':';
    const char op = cmd_op_, op_reg = cmd_reg_;
    auto close = [&] {
        preview_ = {};
        mode_ = cmd_return_;  // (Visual mode, if a search was begun there)
        cmd_return_ = kNormal;
        cmd_op_ = 0;
        cmd_selected_ = false;
        clear_pending();
    };
    if (k.kind == VimKey::kEsc || (k.ctrl && (k.ch == '[' || k.ch == 'c'))) {
        close();
        if (std::exchange(previewed_, false)) pattern_ = saved_pattern_, highlight_on_ = saved_highlight_;
        if (searching) {
            pattern_ = saved_pattern_;
            go(ed, cmd_origin_);
            jumped_ = true;
        }
        return kHandled;
    }
    if (k.ctrl && k.ch == 'f') {  // the command-line window, what is typed so far on its last line
        requests_.push_back({VimRequest::kCmdWindow, cmd_, static_cast<i64>(cmd_kind_)});
        close();
        if (std::exchange(previewed_, false)) pattern_ = saved_pattern_, highlight_on_ = saved_highlight_;
        if (searching) {
            pattern_ = saved_pattern_;
            go(ed, cmd_origin_);
        }
        return kHandled;
    }
    if (k.kind == VimKey::kEnter || (k.ctrl && (k.ch == 'm' || k.ch == 'j'))) {
        const std::string line = cmd_;
        close();
        if (std::exchange(previewed_, false)) pattern_ = saved_pattern_, highlight_on_ = saved_highlight_;  // (the command sets its own)
        if (!line.empty() && (history_.empty() || history_.back() != std::string(1, cmd_kind_) + line)) history_.push_back(std::string(1, cmd_kind_) + line);
        if (searching) {
            // (An offset after the pattern, /foo/e+1, and searches after it,
            // /foo/;/bar: each from where the last left the cursor. Nothing
            // typed: the last pattern again, with its offset.)
            ed.move_to(cmd_origin_, false);
            bool found = true;
            char sep = cmd_kind_;
            std::string_view typed = line;
            for (u32 times = cmd_count_;; times = 1) {
                const size_t cut = line.empty() ? std::string_view::npos : search_offset_at(typed, sep);
                const std::string_view pat = typed.substr(0, cut);
                std::string_view chain;
                if (!line.empty()) {
                    pattern_ = pat.empty() ? saved_pattern_ : typed_pattern(pat);
                    search_off_ = {};
                    if (cut != std::string_view::npos && !parse_search_offset(typed.substr(cut + 1), &search_off_, &chain)) {
                        message_ = "E488: Trailing characters: " + std::string(typed.substr(cut + 1));
                        found = false;
                        break;
                    }
                } else {
                    pattern_ = saved_pattern_;
                }
                search_forward_ = sep == '/';
                found = search(ed, search_forward_, times);
                if (!found || chain.empty()) break;
                sep = chain[0];
                if (sep != '/' && sep != '?') {
                    message_ = "E386: Expected '?' or '/'  after ';'";
                    found = false;
                    break;
                }
                typed = chain.substr(1);
            }
            if (!found) failed_ = true;
            const u64 to = ed.cursor();
            if (found && op) {  // "d/word": from where the cursor was to where the word is
                ed.move_to(cmd_origin_, false);
                reg_ = op_reg;
                u64 lo = std::min(cmd_origin_, to), hi = std::max(cmd_origin_, to);
                // (A line offset: the lines, whole; an end offset: up to and
                // with the character it lands on.)
                bool linewise = search_off_.kind == 'l';
                if (search_off_.kind == 'e') hi = std::min(ed.next_char(hi), ed.buf.size());
                else if (!linewise) linewise = exclusive_trim(ed, &lo, &hi);
                if (linewise) {  // (the lines from lo's to hi's, whole)
                    const u64 last = ed.buf.line_of(hi);
                    lo = ed.buf.line_start(ed.buf.line_of(lo));
                    hi = last + 1 < ed.buf.line_count() ? ed.buf.line_start(last + 1) : ed.buf.size();
                }
                operate(ed, op, lo, hi, linewise);
                if (mode_ == kNormal) clear_pending();
                else reg_ = 0;
            } else if (found && to != cmd_origin_) {
                remember_jump(ed, cmd_origin_);
            }
        } else {
            run_command(ed, line);
        }
        return kHandled;
    }
    // What is on the line selected (Cmd+F put it there): what is typed
    // takes its place, Backspace clears it, an arrow keeps it.
    if (std::exchange(cmd_selected_, false)) {
        const bool cut = k.kind == VimKey::kBackspace || (k.ctrl && (k.ch == 'h' || k.ch == 'u' || k.ch == 'w'));
        if (cut || (k.kind == VimKey::kChar && !k.ctrl) || k.kind == VimKey::kTab || (k.ctrl && k.ch == 'r')) cmd_.clear(), cmd_at_ = std::string::npos;
        if (cut) {
            if (searching) incsearch(ed);
            return kHandled;
        }
        if (k.kind == VimKey::kLeft || k.kind == VimKey::kRight || k.kind == VimKey::kHome || k.kind == VimKey::kEnd) return kHandled;
    }
    bool edited = false;
    if (std::exchange(cmd_ctrl_r_, false)) {
        // <C-r> then <C-w> (the word at the cursor), <C-a> (its WORD), <C-l>
        // (its line), or a register's name: that put on the line; any other
        // key, nothing.
        std::string put;
        const u64 line = ed.buf.line_of(cmd_origin_), start = ed.buf.line_start(line);
        const std::string text = ed.buf.text(start, ed.line_end(line) - start);
        const size_t at = std::min<size_t>(cmd_origin_ - start, text.size());
        if (k.ctrl && (k.ch == 'w' || k.ch == 'a')) {
            auto in = [&](char c) { return k.ch == 'a' ? c != ' ' && c != '\t' : std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; };
            size_t a = at;
            while (a < text.size() && !in(text[a])) ++a;  // (as Vim's: the word at or after the cursor)
            size_t b = a;
            while (a > 0 && in(text[a - 1])) --a;
            while (b < text.size() && in(text[b])) ++b;
            put = text.substr(a, b - a);
        } else if (k.ctrl && k.ch == 'l') {
            put = text;
        } else if (k.kind == VimKey::kChar && !k.ctrl && k.ch < 0x80) {
            if (const auto r = fetch(static_cast<char>(k.ch))) put = r->text.substr(0, r->text.find('\n'));
        }
        put_on_command(put);
        edited = !put.empty();
    } else if (k.kind == VimKey::kBackspace || (k.ctrl && k.ch == 'h')) {
        if (cmd_.empty()) {
            close();
            if (searching) pattern_ = saved_pattern_, go(ed, cmd_origin_);
            return kHandled;
        }
        // (the character before the cursor: a letter with its marks, an emoji with what is joined to it, one)
        const size_t at = cmd_cursor();
        if (at == 0) return kHandled;
        const size_t from = last_char_start(std::string_view(cmd_).substr(0, at));
        cmd_.erase(from, at - from);
        cmd_at_ = from;
        edited = true;
    } else if (k.kind == VimKey::kDelete) {  // (the character at the cursor)
        const size_t at = cmd_cursor();
        if (at < cmd_.size()) {
            size_t to = at + 1;
            while (to < cmd_.size() && (static_cast<unsigned char>(cmd_[to]) & 0xC0) == 0x80) ++to;
            cmd_.erase(at, to - at);
            cmd_at_ = at;
            edited = true;
        }
    } else if (k.ctrl && k.ch == 'u') {  // (what is before the cursor)
        cmd_.erase(0, cmd_cursor());
        cmd_at_ = 0;
        edited = true;
    } else if (k.ctrl && k.ch == 'w') {  // (the word before the cursor)
        size_t at = cmd_cursor();
        const size_t end = at;
        while (at > 0 && cmd_[at - 1] == ' ') --at;
        while (at > 0 && cmd_[at - 1] != ' ') --at;
        cmd_.erase(at, end - at);
        cmd_at_ = at;
        edited = true;
    } else if (k.kind == VimKey::kLeft || k.kind == VimKey::kRight) {  // (a character back or on)
        size_t at = cmd_cursor();
        if (k.kind == VimKey::kLeft && at > 0) {
            --at;
            while (at > 0 && (static_cast<unsigned char>(cmd_[at]) & 0xC0) == 0x80) --at;
        } else if (k.kind == VimKey::kRight && at < cmd_.size()) {
            ++at;
            while (at < cmd_.size() && (static_cast<unsigned char>(cmd_[at]) & 0xC0) == 0x80) ++at;
        }
        cmd_at_ = at;
        return kHandled;
    } else if (k.kind == VimKey::kHome || (k.ctrl && k.ch == 'b')) {
        cmd_at_ = 0;
        return kHandled;
    } else if (k.kind == VimKey::kEnd || (k.ctrl && k.ch == 'e')) {
        cmd_at_ = std::string::npos;
        return kHandled;
    } else if (k.ctrl && k.ch == 'r') {
        cmd_ctrl_r_ = true;  // (the next key says what)
        return kHandled;
    } else if (k.kind == VimKey::kUp || k.kind == VimKey::kDown) {
        // Earlier and later lines of the same kind.
        for (size_t i = history_at_;;) {
            if (k.kind == VimKey::kUp ? i == 0 : i + 1 >= history_.size()) break;
            k.kind == VimKey::kUp ? --i : ++i;
            if (history_[i][0] == cmd_kind_) {
                history_at_ = i;
                cmd_ = history_[i].substr(1);
                cmd_at_ = std::string::npos;
                edited = true;
                break;
            }
        }
    } else if (k.kind == VimKey::kChar && !k.ctrl) {
        put_on_command(utf8_of(k.ch));
        edited = true;
    } else if (k.kind == VimKey::kTab) {
        put_on_command("\t");
        edited = true;
    }
    if (edited && searching) incsearch(ed);
    else if (edited) preview_command(ed);
    return kHandled;
}

// The command line as typed so far: :s's matches and what they would
// become shown (preview_), :g's and :v's matches lit, as a search's are.
void Vim::preview_command(Editor& ed) {
    preview_ = {};
    if (std::exchange(previewed_, false)) pattern_ = saved_pattern_, highlight_on_ = saved_highlight_;
    const std::string& line = cmd_;
    size_t at = 0;
    while (at < line.size() && (line[at] == ' ' || line[at] == ':')) ++at;
    const Pattern keep = pattern_;
    const bool keep_on = highlight_on_;
    std::string error;
    bool global = false;
    u64 line0, line1;
    ex_range(ed, line, &at, &line0, &line1, &error);
    pattern_ = keep, highlight_on_ = keep_on;  // (an address's /pat/ is no search yet)
    if (!error.empty() || at >= line.size()) return;
    size_t end = at;
    while (end < line.size() && std::isalpha(static_cast<u8>(line[end]))) ++end;
    const std::string_view name = std::string_view(line).substr(at, end - at);
    if (name == "g" || name == "global" || name == "v" || name == "vglobal") {
        global = true;
        at = end;
        if (at < line.size() && line[at] == '!') ++at;
    } else if (name == "s" || name == "substitute") {
        at = end;
    } else {
        return;
    }
    if (at >= line.size() || std::isalnum(static_cast<u8>(line[at])) || line[at] == ' ' || line[at] == '"' || line[at] == '|' || line[at] == '\\') return;
    const char delim = line[at++];
    std::string parts[3];
    int part = 0;
    for (; at < line.size(); ++at) {
        if (line[at] == '\\' && at + 1 < line.size() && line[at + 1] == delim) {
            parts[part] += delim;
            ++at;
        } else if (line[at] == '\\' && at + 1 < line.size() && part < 2) {
            parts[part] += line[at];
            parts[part] += line[++at];
        } else if (line[at] == delim && part < 2) {
            ++part;
            if (global) break;
        } else {
            parts[part] += line[at];
        }
    }
    const std::string& fl = parts[2];
    const int icase = fl.find('i') != std::string::npos ? 1 : fl.find('I') != std::string::npos ? 0 : -1;
    Pattern p;
    if (parts[0].empty()) {
        p = saved_pattern_;
    } else {
        VimRegex::Options o;
        o.ignore_case = icase == 1 || (icase < 0 && ignore_case);
        o.smart_case = icase < 0 && smart_case;
        o.last_sub = last_with_;
        p = compiled(parts[0].find("%V") != std::string::npos && ed_now_ ? visual_area_atoms(*ed_now_, parts[0]) : parts[0], o);
        if (p.re) p.text = parts[0];  // (said as typed)
    }
    if (p.empty() || p.bad()) return;
    pattern_ = p;
    highlight_on_ = true;
    previewed_ = true;
    if (global || part < 1 || fl.find('n') != std::string::npos) return;  // (the matches lit; nothing replaced to show yet)
    preview_.on = true;
    preview_.p = p;
    for (size_t k = 0; k < parts[1].size(); ++k) {  // ("~": what the last :s put in)
        if (parts[1][k] == '\\' && k + 1 < parts[1].size()) {
            preview_.with += parts[1][k];
            preview_.with += parts[1][++k];
        } else if (parts[1][k] == '~') {
            preview_.with += last_with_;
        } else {
            preview_.with += parts[1][k];
        }
    }
    preview_.line0 = line0, preview_.line1 = line1;
    preview_.all = fl.find('g') != std::string::npos;
}

// :s/this/that/flags on lines line0..line1. The flags: g every match on a
// line (else the first), c ask about each, i and I ignore case or not, n
// only count them, e say nothing when there is none, & the last :s's flags
// first.
void Vim::substitute(Editor& ed, u64 line0, u64 line1, std::string_view rest, bool flags) {
    if (rest.empty()) return;
    const std::string whole(rest);  // (`rest` may be last_sub_ itself)
    rest = whole;
    const char delim = rest[0];
    std::string parts[3];
    int part = 0;
    for (size_t i = 1; i < rest.size(); ++i) {
        if (rest[i] == '\\' && i + 1 < rest.size() && rest[i + 1] == delim) {
            parts[part] += delim;
            ++i;
        } else if (rest[i] == '\\' && i + 1 < rest.size() && part < 2) {  // (an escape is the pattern's or the replacement's to read)
            parts[part] += rest[i];
            parts[part] += rest[++i];
        } else if (rest[i] == delim && part < 2) {
            ++part;
        } else {
            parts[part] += rest[i];
        }
    }
    if (parts[1].starts_with("\\=")) {  // (Vim script's expressions: not blit's, said rather than put in as text)
        message_ = "E: \\= expressions are not supported in the replacement (\\0 to \\9, & and \\u \\l \\U \\L are)";
        return;
    }
    if (const size_t bar = parts[2].find('|'); flags && bar != std::string::npos) {  // (after the flags: another command, which is not run)
        message_ = "E488: Trailing characters: " + parts[2].substr(bar);
        return;
    }
    std::string fl = flags ? parts[2] : std::string();
    if (fl.starts_with('&')) fl = last_flags_ + fl.substr(1);
    auto has = [&](char f) { return fl.find(f) != std::string::npos; };
    const bool all = has('g'), ask = has('c'), count_only = has('n'), quiet = has('e');
    // The pattern (none typed: the last search's), and the case: i and I
    // say, over what it was ("\c" and "\C" in it still decide).
    Pattern p;
    const int icase = has('i') ? 1 : has('I') ? 0 : -1;
    if (parts[0].empty() && (icase < 0 || !pattern_.re)) {
        p = pattern_;
        if (icase >= 0) p.ignore_case = icase == 1;
    } else {
        VimRegex::Options o;
        o.ignore_case = icase == 1 || (icase < 0 && ignore_case);
        o.smart_case = icase < 0 && smart_case;
        o.last_sub = last_with_;
        const std::string src = parts[0].empty() ? pattern_.text : parts[0];
        p = compiled(src.find("%V") != std::string::npos && ed_now_ ? visual_area_atoms(*ed_now_, src) : src, o);
        if (p.re) p.text = src;  // (said as typed)
    }
    if (p.empty()) {
        message_ = "E35: No previous regular expression";
        return;
    }
    if (p.bad()) {
        message_ = p.error;
        return;
    }
    // "~" in what it becomes: what the last :s put in.
    std::string with;
    for (size_t k = 0; k < parts[1].size(); ++k) {
        if (parts[1][k] == '\\' && k + 1 < parts[1].size()) {
            with += parts[1][k];
            with += parts[1][++k];
        } else if (parts[1][k] == '~') {
            with += last_with_;
        } else {
            with += parts[1][k];
        }
    }
    if (!count_only && refuse()) return;
    last_sub_ = whole;
    last_flags_ = fl;
    last_with_ = with;
    pattern_ = p;
    highlight_on_ = true;
    const u64 last = std::min(line1, lines_of(ed) - 1);
    if (line0 > last) return;
    // Matches start on the lines (their ends included, for "$" and "\n"); they may run on past them.
    const u64 lo = ed.buf.line_start(line0), hi = ed.line_end(last) + 1;
    const u32 runs = overruns(p);
    if (count_only) {
        u64 count = 0, lines = 0, line_was = kNone;
        NextLines lines_after(ed.buf);
        each_whole(ed.buf, p, lo, hi, !all, [&](const RegexMatch& m) {
            ++count;
            if (line_was == kNone || m.start >= line_was) {
                ++lines;
                line_was = lines_after.after(m.start);
            }
            return true;
        });
        if (overruns(p) != runs) {
            message_ = VimRegex::kTooSlow;
            return;
        }
        if (count == 0) {
            if (!quiet) message_ = "E486: Pattern not found: " + p.text;
            return;
        }
        message_ = std::to_string(count) + (count == 1 ? " match on " : " matches on ") + std::to_string(lines) + (lines == 1 ? " line" : " lines");
        return;
    }
    if (ask) {
        confirm_ = Confirm{};
        confirm_.on = true;
        confirm_.p = p;
        confirm_.with = with;
        confirm_.next = lo;
        confirm_.end = hi;
        confirm_.per_line = !all;
        ed.begin_group();
        confirm_next(ed);
        if (confirm_.on || confirm_.count) return;
        if (!quiet || overruns(p) != runs) message_ = not_found(p, runs);
        return;
    }
    u64 lines = 0, at = 0;
    const u64 count = replace_all(ed, p, with, true, lo, hi, !all, &lines, &at);
    if (count == 0) {
        if (!quiet || overruns(p) != runs) message_ = not_found(p, runs);
        return;
    }
    go(ed, first_nonblank(ed, std::min(ed.buf.line_of(at), lines_of(ed) - 1)));
    if (count > 2 || lines > 1) message_ = std::to_string(count) + (count == 1 ? " substitution on " : " substitutions on ") + std::to_string(lines) + (lines == 1 ? " line" : " lines");
}

// :s///c: the next match, shown, and the question asked; or the end.
void Vim::confirm_next(Editor& ed) {
    Confirm& c = confirm_;
    bool found = false;
    each_whole(ed.buf, c.p, c.next, c.end, false, [&](const RegexMatch& m) {
        if (m.start == m.end && m.start == c.last_end) return true;  // (nothing, where the last one ended)
        c.m = m;
        found = true;
        return false;
    });
    if (!found) return confirm_end(ed);
    highlight_on_ = true;
    go(ed, c.m.start);
    message_ = "replace with " + c.with + " (y/n/a/q/l/^E/^Y)?";
}

void Vim::confirm_end(Editor& ed) {
    Confirm& c = confirm_;
    if (!c.on) return;
    c.on = false;
    ed.end_group();
    message_.clear();
    if (c.count == 0) return;
    go(ed, first_nonblank(ed, std::min(c.last_line, lines_of(ed) - 1)));
    if (c.count > 2 || c.lines > 1)
        message_ = std::to_string(c.count) + (c.count == 1 ? " substitution on " : " substitutions on ") + std::to_string(c.lines) + (c.lines == 1 ? " line" : " lines");
}

u32 Vim::confirm_key(Editor& ed, const VimKey& k) {
    Confirm& c = confirm_;
    // The match asked about, replaced; the next is looked for after it.
    auto take = [&] {
        std::string out;
        replacement(c.m, c.with, true, [&](u64 a, u64 b) { return ed.buf.text(a, b > a ? b - a : 0); }, &out, line_break(ed));
        if (!ed.replace(c.m.start, c.m.end, out)) out.resize(c.m.end - c.m.start);  // (refused: on past it)
        const u64 e = c.m.start + out.size();
        c.end = c.end > c.m.end ? c.end - c.m.end + e : e;  // (a match may end past the lines: then nothing of them is left)
        const u64 line = ed.buf.line_of(c.m.start);
        if (line != c.last_line) ++c.lines;
        c.last_line = line;
        ++c.count;
        c.last_end = e;
        c.next = e;
        if (c.per_line) {
            char before = 0;
            if (e > c.m.start) ed.buf.read(e - 1, &before, 1);
            c.next = before == '\n' ? e : next_line_start(ed.buf, e);
        }
    };
    const u32 ch = k.kind == VimKey::kChar && !k.ctrl ? k.ch : 0;
    if (k.kind == VimKey::kEsc || ch == 'q' || (k.ctrl && (k.ch == 'c' || k.ch == '['))) {
        confirm_end(ed);
    } else if (ch == 'y') {
        take();
        confirm_next(ed);
    } else if (ch == 'l') {
        take();
        confirm_end(ed);
    } else if (ch == 'n') {
        c.last_end = c.m.end;
        c.next = c.per_line ? next_line_start(ed.buf, c.m.start) : std::max(c.m.end, c.m.anchor);
        confirm_next(ed);
    } else if (ch == 'a') {  // this one and all the rest, without asking
        take();
        bool same_line = false;  // (the next one is on the line of the one just taken: no line more)
        each_whole(ed.buf, c.p, c.next, c.end, c.per_line, [&](const RegexMatch& m) {
            same_line = ed.buf.line_of(m.start) == c.last_line;
            return false;
        });
        u64 lines = 0, last = 0;
        const u64 more = replace_all(ed, c.p, c.with, true, c.next, c.end, c.per_line, &lines, &last);
        if (more) {
            c.lines += lines - (same_line ? 1 : 0);
            c.last_line = ed.buf.line_of(last);
        }
        c.count += more;
        confirm_end(ed);
    }
    return kHandled;
}

Vim::Pattern Vim::typed_pattern(std::string_view typed, bool smart) const {
    VimRegex::Options o;
    o.ignore_case = ignore_case;
    o.smart_case = smart && smart_case;
    o.last_sub = last_with_;
    if (typed.find("%V") != std::string_view::npos && ed_now_) {
        Pattern p = compiled(visual_area_atoms(*ed_now_, typed), o);
        if (p.re) p.text = std::string(typed);  // (said as typed: E486 names \%V, not the lines it was written out as)
        return p;
    }
    return compiled(typed, o);
}

// \%V in a pattern (a place inside the last Visual selection) written out
// as the lines and columns that selection takes (\%23l, \%>4c), which the
// regular expressions know: whole lines; from the first character on its
// line to the last on its; or, for a block, the columns of its corners (as
// bytes: a tab or a wide character before them makes them differ). No
// selection yet: nowhere (\%0l). After \v the same without backslashes.
std::string Vim::visual_area_atoms(const Editor& ed, std::string_view typed) const {
    std::string area;
    const u64 size = ed.buf.size();
    if (last_vstart_ == kNone || last_vend_ == kNone) {
        area = "\\%0l";
    } else {
        const u64 lo = std::min({last_vstart_, last_vend_, size}), hi = std::min(std::max(last_vstart_, last_vend_), size);
        const u64 l0 = ed.buf.line_of(lo), l1 = ed.buf.line_of(hi);
        const u64 c0 = lo - ed.buf.line_start(l0) + 1, e1 = std::max(std::min(ed.next_char(hi), ed.line_end(l1)), hi + 1) - ed.buf.line_start(l1);  // (1 on: the first byte, and the last byte of the last character)
        const std::string L0 = std::to_string(l0 + 1), L1 = std::to_string(l1 + 1);
        if (last_vmode_ == kVisualLine) {
            area = "\\%(\\%>" + std::to_string(l0) + "l\\%<" + std::to_string(l1 + 2) + "l\\)";
        } else if (last_vmode_ == kVisualBlock) {
            const u64 b0 = std::min(last_vstart_, size), b1 = std::min(last_vend_, size);
            const u64 x0 = b0 - ed.buf.line_start(ed.buf.line_of(b0)), x1 = b1 - ed.buf.line_start(ed.buf.line_of(b1));
            const u64 left = std::min(x0, x1) + 1, right = std::max(x0, x1) + 1;
            area = "\\%(\\%>" + std::to_string(l0) + "l\\%<" + std::to_string(l1 + 2) + "l\\%>" + std::to_string(left - 1) + "c\\%<" + std::to_string(right + 1) + "c\\)";
        } else if (l0 == l1) {
            area = "\\%(\\%" + L0 + "l\\%>" + std::to_string(c0 - 1) + "c\\%<" + std::to_string(e1 + 1) + "c\\)";
        } else {
            area = "\\%(\\%" + L0 + "l\\%>" + std::to_string(c0 - 1) + "c\\|\\%>" + L0 + "l\\%<" + L1 + "l\\|\\%" + L1 + "l\\%<" + std::to_string(e1 + 1) + "c\\)";
        }
    }
    std::string bare;  // (for after \v)
    for (size_t i = 0; i < area.size(); ++i)
        if (area[i] != '\\') bare += area[i];
    std::string out;
    bool very = false;
    for (size_t i = 0; i < typed.size();) {
        if (typed[i] == '\\' && i + 1 < typed.size()) {
            const char x = typed[i + 1];
            if (x == 'v') very = true;
            else if (x == 'm' || x == 'M' || x == 'V') very = false;
            if (!very && x == '%' && i + 2 < typed.size() && typed[i + 2] == 'V') {
                out += area;
                i += 3;
                continue;
            }
            out.append(typed.substr(i, 2));
            i += 2;
            continue;
        }
        if (very && typed[i] == '%' && i + 1 < typed.size() && typed[i + 1] == 'V') {
            out += bare;
            i += 2;
            continue;
        }
        out += typed[i++];
    }
    return out;
}

namespace {

// Where a command's "|" is, the one that ends it and starts another: none
// in the commands that take the rest of the line as it stands (:g, :normal,
// :!, :lua, the mappings, :command, the searches in files), nor one after
// a backslash (it is the command's: \| in a pattern). npos: none.
size_t ex_bar(std::string_view line) {
    size_t at = 0;
    auto skip = [&] {
        while (at < line.size() && (line[at] == ' ' || line[at] == ':')) ++at;
    };
    skip();
    // The range: numbers, marks, patterns and the signs between them.
    while (at < line.size()) {
        const char c = line[at];
        if (std::isdigit(static_cast<u8>(c)) || c == '.' || c == '$' || c == '%' || c == ',' || c == ';' || c == '+' || c == '-' || c == ' ') {
            ++at;
        } else if (c == '\'' && at + 1 < line.size()) {
            at += 2;
        } else if (c == '\\' && at + 1 < line.size() && (line[at + 1] == '/' || line[at + 1] == '?' || line[at + 1] == '&')) {
            at += 2;
        } else if (c == '/' || c == '?') {
            ++at;
            while (at < line.size() && line[at] != c) at += line[at] == '\\' && at + 1 < line.size() ? 2 : 1;
            if (at < line.size()) ++at;
        } else {
            break;
        }
    }
    if (at < line.size() && line[at] == '!') return std::string_view::npos;  // :!CMD, :'<,'>!CMD
    size_t end = at;
    while (end < line.size() && (std::isalnum(static_cast<u8>(line[end])) || (end > at && line[end] == '_'))) ++end;
    const std::string_view name = line.substr(at, end - at);
    static constexpr std::string_view kWhole[] = {"g", "gl", "glo", "glob", "globa", "global", "v", "vg", "vgl", "vglo", "vglob", "vgloba", "vglobal", "norm", "norma", "normal",
                                                  "lua", "command", "com", "gr", "grep", "vim", "vimgrep", "Rg", "r", "read", "w", "write", "cdo", "cfdo"};
    for (const std::string_view w : kWhole)
        if (name == w) {
            // (:w and :r take "|" only after "!": ":w !cmd", ":r !cmd". :g with a name of another kind, ":gr", is not :g.)
            if (name != "w" && name != "write" && name != "r" && name != "read") return std::string_view::npos;
            size_t k = end;
            while (k < line.size() && line[k] == ' ') ++k;
            if (k < line.size() && line[k] == '!') return std::string_view::npos;
        }
    if (name.ends_with("map") || name.ends_with("unmap")) return std::string_view::npos;
    for (size_t i = end; i < line.size(); ++i) {
        if (line[i] == '\\' && i + 1 < line.size()) ++i;
        else if (line[i] == '|') return i;
    }
    return std::string_view::npos;
}

bool is_error(const std::string& said) { return said.size() > 2 && said[0] == 'E' && said[1] >= '0' && said[1] <= '9'; }

}  // namespace

// A command line: its commands one after another, "|" between them, until one fails.
void Vim::run_command(Editor& ed, std::string line) {
    const Editor* const was = std::exchange(ed_now_, &ed);
    struct Back {
        const Editor*& to;
        const Editor* was;
        ~Back() { to = was; }
    } back{ed_now_, was};
    for (;;) {
        const size_t bar = ex_bar(line);
        if (bar == std::string::npos) return run_one(ed, std::move(line));
        std::string rest = line.substr(bar + 1);
        line.resize(bar);
        message_.clear();
        run_one(ed, std::move(line));
        if (is_error(message_.text) || failed_) return;
        line = std::move(rest);
    }
}

bool Vim::ex_address(Editor& ed, const std::string& line, size_t* pat, u64 here, i64* out, std::string* error) {
    size_t& at = *pat;
    const i64 n = static_cast<i64>(lines_of(ed));
    auto skip = [&] {
        while (at < line.size() && line[at] == ' ') ++at;
    };
    auto number = [&](i64* v) {
        if (at >= line.size() || !std::isdigit(static_cast<u8>(line[at]))) return false;
        i64 x = 0;
        while (at < line.size() && std::isdigit(static_cast<u8>(line[at]))) x = std::min<i64>(x * 10 + (line[at++] - '0'), 1'000'000'000);
        *v = x;
        return true;
    };
    // A pattern's line: the next (or the one before) with a match, wrapping round.
    auto search_line = [&](const Pattern& p, bool forward, i64 from) -> bool {
        if (p.empty()) {
            *error = "E35: No previous regular expression";
            return false;
        }
        if (p.bad()) {
            *error = p.error;
            return false;
        }
        const u64 fl = static_cast<u64>(std::clamp<i64>(from, 1, n) - 1);
        const u64 start = forward ? (fl + 1 < ed.buf.line_count() ? ed.buf.line_start(fl + 1) - 1 : ed.buf.size()) : ed.buf.line_start(fl);
        const u32 runs = overruns(p);
        const u64 hit = find(ed.buf, p, start, forward, true);
        if (hit == kNone) {
            *error = not_found(p, runs);
            return false;
        }
        *out = static_cast<i64>(ed.buf.line_of(std::min(hit, ed.buf.size()))) + 1;
        return true;
    };
    skip();
    if (at >= line.size()) return false;
    bool have = true;
    const i64 cur = static_cast<i64>(here) + 1;
    const char c = line[at];
    if (std::isdigit(static_cast<u8>(c))) {
        number(out);
    } else if (c == '.') {
        *out = cur, ++at;
    } else if (c == '$') {
        *out = n, ++at;
    } else if (c == '\'' && at + 1 < line.size()) {
        const char m = line[at + 1];
        u64 off = kNone;
        if (m == '<' || m == '>') {
            const u64 a = std::min(last_vstart_, last_vend_), b = std::max(last_vstart_, last_vend_);
            off = a == kNone ? kNone : m == '<' ? a : b;
        } else if (m == '\'' || m == '`') {
            off = prev_jump_;
        } else if (m == '.') {
            off = last_change_;
        } else if (m == '^') {
            off = last_insert_at_;
        } else if (const auto it = marks_.find(buffer_id * 256 + static_cast<u8>(m)); it != marks_.end()) {
            off = it->second;
        }
        at += 2;
        if (off == kNone) {
            *error = "E20: Mark not set";
            return false;
        }
        *out = static_cast<i64>(ed.buf.line_of(std::min(off, ed.buf.size()))) + 1;
    } else if (c == '/' || c == '?') {
        const size_t from = ++at;
        std::string typed;
        while (at < line.size() && line[at] != c) {
            if (line[at] == '\\' && at + 1 < line.size() && line[at + 1] == c) typed += c, at += 2;
            else if (line[at] == '\\' && at + 1 < line.size()) typed += line[at], typed += line[at + 1], at += 2;  // (an escape is the pattern's to read, "\\" too)
            else typed += line[at++];
        }
        (void)from;
        if (at < line.size()) ++at;
        Pattern p = typed.empty() ? pattern_ : typed_pattern(typed);
        if (!typed.empty() && !p.bad()) pattern_ = p, highlight_on_ = true;
        if (!search_line(p, c == '/', cur)) return false;
    } else if (c == '\\' && at + 1 < line.size() && (line[at + 1] == '/' || line[at + 1] == '?' || line[at + 1] == '&')) {
        const char k = line[at + 1];
        at += 2;
        if (!search_line(pattern_, k != '?', cur)) return false;
    } else if (c == '+' || c == '-') {
        *out = cur;  // (the offsets below are from the cursor's line)
    } else {
        have = false;
    }
    if (!have) return false;
    // Offsets: +N, -N, a lone + or - (one), and a number after the address (added).
    for (;;) {
        skip();
        if (at >= line.size()) break;
        if (line[at] == '+' || line[at] == '-') {
            const i64 sign = line[at++] == '+' ? 1 : -1;
            i64 v = 1;
            number(&v);
            *out += sign * v;
        } else if (std::isdigit(static_cast<u8>(line[at])) && at > 0 && line[at - 1] != ' ') {
            i64 v = 0;
            number(&v);
            *out += v;
        } else {
            break;
        }
    }
    return true;
}

bool Vim::ex_range(Editor& ed, const std::string& line, size_t* at, u64* line0, u64* line1, std::string* error) {
    const u64 n = lines_of(ed);
    u64 here = ed.buf.line_of(ed.cursor());
    *line0 = *line1 = here;
    if (*at < line.size() && line[*at] == '%') {
        *line0 = 0, *line1 = n - 1, ++*at;
        return true;
    }
    i64 a0 = 0, a1 = 0;
    if (!ex_address(ed, line, at, here, &a0, error)) return false;
    // (Numbers past the end are taken as the last line, before the first as the first.)
    auto line_of = [&](i64 v) { return static_cast<u64>(std::clamp<i64>(v, 1, static_cast<i64>(n)) - 1); };
    a1 = a0;
    for (;;) {
        while (*at < line.size() && line[*at] == ' ') ++*at;
        if (*at >= line.size() || (line[*at] != ',' && line[*at] != ';')) break;
        if (line[(*at)++] == ';') here = line_of(a1);  // (";": the next address is from this one)
        a0 = a1;
        if (!ex_address(ed, line, at, here, &a1, error)) {
            if (!error->empty()) break;
            a1 = a0;
        }
    }
    *line0 = line_of(std::min(a0, a1)), *line1 = line_of(std::max(a0, a1));
    return true;
}

void Vim::run_one(Editor& ed, std::string line) {
    size_t at = 0;
    auto skip = [&] {
        while (at < line.size() && line[at] == ' ') ++at;
    };
    auto skip_colons = [&] {
        while (at < line.size() && (line[at] == ' ' || line[at] == ':')) ++at;
    };
    skip_colons();
    if (at < line.size() && line[at] == '"') return;  // a comment
    // The lines it is about.
    const u64 n = lines_of(ed);
    u64 line0, line1;
    std::string error;
    const bool ranged = ex_range(ed, line, &at, &line0, &line1, &error);
    if (!error.empty()) {
        message_ = error;
        failed_ = true;
        return;
    }
    // A count after a command (":d 3"): that many lines from the range's
    // last on. False, said, if it is 0.
    auto counted_lines = [&](std::string_view digits) {
        u64 count = 0;
        for (size_t i = 0; i < digits.size() && std::isdigit(static_cast<u8>(digits[i])); ++i) count = std::min<u64>(count * 10 + static_cast<u64>(digits[i] - '0'), 1'000'000'000'000);
        if (count == 0) {
            message_ = "E939: Positive count required";
            failed_ = true;
            return false;
        }
        line0 = line1;
        line1 = std::min<u64>(line0 + count - 1, n - 1);
        return true;
    };
    skip_colons();
    if (at >= line.size()) {  // a number alone: go to that line (in the cursor's column: 'startofline' is off)
        if (ranged) {
            if (line1 != ed.buf.line_of(ed.cursor())) remember_jump(ed, ed.cursor());
            go(ed, std::min(ed.off_at(line1, want_col_), line_last(ed, line1)), true);
        }
        return;
    }
    // :!CMD, and a range's lines through it.
    if (line[at] == '!') {
        std::string cmd = line.substr(at + 1);
        while (!cmd.empty() && cmd.front() == ' ') cmd.erase(0, 1);
        if (cmd.empty()) return;
        VimRequest q{VimRequest::kShell, cmd};
        if (ranged) {
            if (refuse()) return;
            q.ranged = true, q.line0 = line0, q.line1 = line1;
            const u64 lo = ed.buf.line_start(line0), hi = line1 + 1 < ed.buf.line_count() ? ed.buf.line_start(line1 + 1) : ed.buf.size();
            q.name = ed.buf.text(lo, hi - lo);
        }
        requests_.push_back(std::move(q));
        return;
    }
    // :s and its delimiter, :> and :<, then the commands that are words.
    if (line[at] == 's' && at + 1 < line.size() && !std::isalpha(static_cast<u8>(line[at + 1])) && line[at + 1] != ' ' && line[at + 1] != '!')
        return substitute(ed, line0, line1, std::string_view(line).substr(at + 1));
    if ((line[at] == '&' || line.substr(at) == "s") && !last_sub_.empty()) return substitute(ed, line0, line1, last_sub_, line.substr(at) == "&&");  // :s and :& again, :&& with its flags
    if ((line[at] == '&' || line.substr(at) == "s") && last_sub_.empty()) {
        message_ = "E35: No previous regular expression";
        return;
    }
    if (line[at] == '>' || line[at] == '<') {
        // :> and :>>> (a level each), with a count after: that many lines from the last.
        const char op = line[at];
        u32 levels = 0;
        while (at < line.size() && line[at] == op) ++levels, ++at;
        skip();
        if (at < line.size() && std::isdigit(static_cast<u8>(line[at])) && !counted_lines(std::string_view(line).substr(at))) return;
        if (refuse()) return;
        ed.begin_group();
        for (u32 i = 0; i < levels; ++i) operate_lines(ed, op, line0, line1);
        ed.end_group();
        return;
    }
    // What the application or a script does: :=EXPR, :lua and the like, :set, and commands with a capital.
    auto outside = [&](std::string name, std::string arg, bool bang) {
        VimRequest q{VimRequest::kEx, std::move(arg), 0, bang};
        q.name = std::move(name);
        q.line0 = line0, q.line1 = line1, q.ranged = ranged;
        requests_.push_back(std::move(q));
    };
    if (line[at] == '=') return outside("=", line.substr(at + 1), false);
    // A command's name is letters ("m0" is :m and 0); a script's, which starts with a capital, may have digits too.
    size_t end = at;
    const bool user = at < line.size() && std::isupper(static_cast<u8>(line[at]));
    while (end < line.size() && (std::isalpha(static_cast<u8>(line[end])) || (user && end > at && (std::isdigit(static_cast<u8>(line[end])) || line[end] == '_')))) ++end;
    if (end == at && end < line.size() && line[end] == '#') ++end;  // (":#", as :number)
    std::string name = line.substr(at, end - at);
    if (name.size() == 2 && name[0] == 'k' && name != "ke") {  // :ka, the mark's letter straight after the command
        name = "k";
        end = at + 1;
    }
    const bool bang = end < line.size() && line[end] == '!';
    at = end + (bang ? 1 : 0);
    const std::string raw = line.substr(at);  // (what follows, its spaces kept: :normal's keys)
    skip();
    std::string arg = line.substr(at);
    while (!arg.empty() && arg.back() == ' ') arg.pop_back();
    if (!name.empty() && std::isupper(static_cast<u8>(name[0])) && has_user_command && has_user_command(name)) return outside(name, arg, bang);
    auto is = [&](std::initializer_list<const char*> names) {
        for (const char* x : names)
            if (name == x) return true;
        return false;
    };
    auto lines_range = [&](u64* lo, u64* hi) {
        *lo = ed.buf.line_start(line0);
        *hi = line1 + 1 < ed.buf.line_count() ? ed.buf.line_start(line1 + 1) : ed.buf.size();
    };
    if (is({"w", "write"}) && arg.starts_with('!')) {  // :w !CMD: the lines given to it, and nothing written
        u64 lo, hi;
        if (!ranged) line0 = 0, line1 = n - 1;
        lines_range(&lo, &hi);
        VimRequest q{VimRequest::kShell, arg.substr(1)};
        q.name = ed.buf.text(lo, hi - lo);
        q.n = 1;  // (its input, not lines to replace)
        requests_.push_back(std::move(q));
    } else if (is({"r", "read"}) && arg.starts_with('!')) {  // :r !CMD: what it prints, under the line
        VimRequest q{VimRequest::kShell, arg.substr(1)};
        q.line0 = q.line1 = line1;
        q.n = 2;  // (put under line1)
        if (!refuse()) requests_.push_back(std::move(q));
    } else if (is({"w", "write"})) {  // (:w!: over a file changed on disk, or a read-only one, without asking)
        requests_.push_back({VimRequest::kSave, arg, 0, bang});
    } else if (is({"sav", "save", "savea", "saveas"})) {  // :saveas NAME: written there, and the tab is that file (no NAME: asked for)
        requests_.push_back({VimRequest::kSave, arg, arg.empty() ? 2 : 0, bang});
    } else if (is({"q", "quit", "close", "clo", "bd", "bdelete", "bw", "bwipeout", "tabc", "tabclose"})) {
        requests_.push_back({VimRequest::kClose, {}, 0, bang});
    } else if (is({"wq", "x", "xit", "exit"})) {
        requests_.push_back({VimRequest::kSave, arg, 0, bang, true});
    } else if (is({"wa", "wall"})) {
        requests_.push_back({VimRequest::kSaveAll, {}});
    } else if (is({"qa", "qall", "quita", "quitall"})) {
        requests_.push_back({VimRequest::kQuitAll, {}, 0, bang});
    } else if (is({"wqa", "wqall", "xa", "xall"})) {
        requests_.push_back({VimRequest::kSaveAll, {}, 0, false, true});
    } else if (is({"e", "edit"}) && bang && arg.empty()) {
        requests_.push_back({VimRequest::kReload, {}});
    } else if ((is({"e", "edit"}) && arg == "#") || (is({"b", "bu", "buf", "buffer"}) && arg == "#") || name == "b#") {
        requests_.push_back({VimRequest::kAlternate, {}});
    } else if (is({"b", "bu", "buf", "buffer", "sb", "sbuffer"}) && !arg.empty()) {  // (:b 4, :b name: the split's tab by its :ls number or a piece of its name)
        outside(name, arg, bang);
    } else if (is({"e", "edit", "tabe", "tabedit", "tabnew", "new", "enew"})) {
        requests_.push_back(arg.empty() ? VimRequest{VimRequest::kTab, {}, 0} : VimRequest{VimRequest::kOpen, arg});
    } else if (is({"bn", "bnext", "tabn", "tabnext"})) {
        requests_.push_back({VimRequest::kTab, {}, 1});
    } else if (is({"bp", "bprev", "bprevious", "bN", "bNext", "tabp", "tabprevious", "tabN", "tabNext"})) {
        requests_.push_back({VimRequest::kTab, {}, -1});
    } else if (is({"G", "Git"})) {  // (git's own command, in a terminal below: :G status, :G log --oneline)
        outside(name, arg, bang);
    } else if (is({"on", "only"})) {
        requests_.push_back({VimRequest::kCommand, "Close the other splits"});
    } else if (is({"sp", "split"})) {
        requests_.push_back({VimRequest::kSplit, arg, 1});
    } else if (is({"vs", "vsp", "vsplit"})) {
        requests_.push_back({VimRequest::kSplit, arg, 0});
    } else if (is({"fin", "find", "Files"})) {
        requests_.push_back({VimRequest::kFind, arg, 0});
    } else if (is({"gr", "grep", "vim", "vimgrep", "Rg"})) {
        requests_.push_back({VimRequest::kFind, arg, 1});
    } else if (is({"noh", "nohl", "nohlsearch"})) {
        highlight_on_ = false, requests_.push_back({VimRequest::kNoHighlight, {}});
    } else if (is({"d", "de", "del", "delete"}) || is({"y", "ya", "yan", "yank"})) {
        // :d x, :y x: into a register; a count after: that many lines from the last.
        std::string a = arg;
        char reg = 0;
        if (!a.empty() && !std::isdigit(static_cast<u8>(a[0]))) {
            reg = a[0];
            a.erase(0, 1);
            while (!a.empty() && a[0] == ' ') a.erase(0, 1);
        }
        if (!a.empty() && std::isdigit(static_cast<u8>(a[0])) && !counted_lines(a)) return;
        u64 lo, hi;
        lines_range(&lo, &hi);
        reg_ = reg;
        operate(ed, name[0] == 'd' ? 'd' : 'y', lo, hi, true);
        reg_ = 0;
    } else if (is({"u", "un", "undo"})) {
        if (!refuse()) ed.undo(), go(ed, ed.cursor());
    } else if (is({"red", "redo"})) {
        if (!refuse()) ed.redo(), go(ed, ed.cursor());
    } else if (is({"ea", "earlier", "lat", "later"})) {
        // :earlier N (states), Ns Nm Nh Nd (that long), Nf (saves); :later the same on.
        if (refuse()) return;
        i64 count = 1;
        char unit = 0;
        size_t k = 0;
        if (k < arg.size() && std::isdigit(static_cast<u8>(arg[k]))) {
            count = 0;
            while (k < arg.size() && std::isdigit(static_cast<u8>(arg[k]))) count = std::min<i64>(count * 10 + (arg[k++] - '0'), 1'000'000'000);
        }
        i64 scale = 1;
        if (k < arg.size()) {
            switch (arg[k]) {
                case 's': unit = 's'; break;
                case 'm': unit = 's', scale = 60; break;
                case 'h': unit = 's', scale = 3600; break;
                case 'd': unit = 's', scale = 86400; break;
                case 'f': unit = 'f'; break;
                default: message_ = "E475: Invalid argument: " + arg; return;
            }
            ++k;
        }
        if (k != arg.size()) {
            message_ = "E475: Invalid argument: " + arg;
            return;
        }
        const bool back = name[0] == 'e';
        if (!ed.undo_time(back ? -count * scale : count * scale, unit)) message_ = back ? "Already at oldest change" : "Already at newest change";
        go(ed, std::min(ed.cursor(), ed.buf.size()));
    } else if (is({"undol", "undolist"})) {  // (the undo tree's states, in the box)
        requests_.push_back({VimRequest::kCommand, "Show the undo tree"});
    } else if (is({"g", "gl", "glo", "glob", "globa", "global"})) {
        if (!ranged) line0 = 0, line1 = n - 1;
        ex_global(ed, line0, line1, raw, bang);
    } else if (is({"v", "vg", "vgl", "vglo", "vglob", "vgloba", "vglobal"})) {
        if (!ranged) line0 = 0, line1 = n - 1;
        ex_global(ed, line0, line1, raw, true);
    } else if (is({"norm", "norma", "normal"})) {
        std::string keys = raw;
        if (!keys.empty() && keys[0] == ' ') keys.erase(0, 1);
        ex_normal(ed, ranged, line0, line1, keys);
    } else if (is({"sor", "sort"})) {
        if (!ranged) line0 = 0, line1 = n - 1;
        ex_sort(ed, line0, line1, arg, bang);
    } else if (is({"m", "mo", "mov", "move"})) {
        ex_move(ed, line0, line1, arg, false);
    } else if (is({"t", "co", "cop", "copy"})) {
        ex_move(ed, line0, line1, arg, true);
    } else if (is({"j", "jo", "joi", "join"})) {
        // :j joins the range's lines (two at least: the line under too, without a range of more).
        if (refuse()) return;
        if (!arg.empty() && std::isdigit(static_cast<u8>(arg[0])) && !counted_lines(arg)) return;
        if (line1 == line0) ++line1;
        line1 = std::min(line1, n - 1);
        if (line1 <= line0) return;
        go(ed, ed.buf.line_start(line0));
        const std::string count = std::to_string(line1 - line0 + 1);
        ++macro_depth_;
        for (const char ch : count) feed(ed, VimKey{VimKey::kChar, static_cast<u32>(ch)});
        if (bang) feed(ed, VimKey{VimKey::kChar, 'g'});
        feed(ed, VimKey{VimKey::kChar, 'J'});
        --macro_depth_;
    } else if (is({"k", "ma", "mar", "mark"})) {
        if (arg.size() != 1 || static_cast<u8>(arg[0]) >= 128) {
            message_ = arg.empty() ? "E471: Argument required" : "E191: Argument must be a letter or forward/backward quote";
            return;
        }
        const u64 off = ed.buf.line_start(line1);
        if (arg[0] == '\'' || arg[0] == '`') prev_jump_ = off;
        else marks_[buffer_id * 256 + static_cast<u8>(arg[0])] = off;
    } else if (is({"p", "pr", "pri", "print", "P", "Print", "nu", "number", "#", "l", "list"})) {
        message_ = ed.buf.text(ed.buf.line_start(line1), ed.line_end(line1) - ed.buf.line_start(line1));
        go(ed, first_nonblank(ed, line1));
    } else if (is({"se", "set", "setl", "setlocal", "lua", "luafile", "so", "source", "mes", "messages", "map", "nmap", "imap", "vmap", "xmap", "omap", "noremap",
                   "nnoremap", "inoremap", "vnoremap", "xnoremap", "onoremap", "unmap", "nunmap", "iunmap", "vunmap", "xunmap", "ounmap", "command", "com", "delcommand", "delc",
                   "ls", "buffers", "files", "reg", "registers", "di", "display", "marks", "ju", "jumps", "cn", "cne", "cnext", "cp", "cpr", "cprev", "cprevious", "cN",
                   "cNe", "cNext", "cfir", "cfirst", "cr", "crewind", "cla", "clast", "cc", "cope", "copen", "cw", "cwindow", "ccl", "cclose", "cdo", "cfdo", "cfil", "Cfilter",
                   "cfilter", "cl", "clist", "pw", "pwd", "cd", "chd", "chdir", "lcd", "lch", "lchdir", "tcd", "tch", "tchdir", "te", "ter", "term", "terminal",
                   "windo", "wind", "bufdo", "bufd", "tabdo", "tabd", "mak", "make", "changes", "h", "help",
                   "lne", "lnext", "lp", "lprev", "lprevious", "lN", "lNext", "lNe", "lfir", "lfirst", "lr", "lrewind", "lla", "llast", "ll",
                   "lop", "lopen", "lw", "lwindow", "lli", "llist", "ldo", "lfdo", "lfil", "lfilter", "Lfilter", "lcl", "lclose", "lv", "lvim", "lvimgrep", "lgr", "lgrep"})) {
        outside(name, arg, bang);
    } else if (is({"ret", "retab"})) {
        if (refuse()) return;
        if (!ranged) line0 = 0, line1 = n - 1;
        retab(ed, line0, line1, bang, arg);
    } else if (is({"let"})) {
        let(ed, arg);
    } else {
        message_ = "E492: Not an editor command: " + line;
    }
}

// :g/pat/cmd (:v, :g!: the lines without a match): the lines with a match
// marked first, then cmd run on each that is still there, the cursor on it.
void Vim::ex_global(Editor& ed, u64 line0, u64 line1, std::string_view rest, bool invert) {
    if (in_global_) {
        message_ = "E147: Cannot do :global recursive";
        return;
    }
    size_t i = 0;
    while (i < rest.size() && rest[i] == ' ') ++i;
    if (i >= rest.size()) {
        message_ = "E476: Invalid command";
        return;
    }
    const char delim = rest[i++];
    if (std::isalnum(static_cast<u8>(delim)) || delim == '"' || delim == '|' || delim == '\\') {
        message_ = "E146: Regular expressions can't be delimited by letters";
        return;
    }
    std::string typed;
    while (i < rest.size() && rest[i] != delim) {
        if (rest[i] == '\\' && i + 1 < rest.size() && rest[i + 1] == delim) typed += delim, i += 2;
        else if (rest[i] == '\\' && i + 1 < rest.size()) typed += rest[i], typed += rest[i + 1], i += 2;
        else typed += rest[i++];
    }
    if (i < rest.size()) ++i;
    std::string cmd(rest.substr(i));
    while (!cmd.empty() && cmd.front() == ' ') cmd.erase(0, 1);
    const Pattern p = typed.empty() ? pattern_ : typed_pattern(typed);
    if (p.empty()) {
        message_ = "E35: No previous regular expression";
        return;
    }
    if (p.bad()) {
        message_ = p.error;
        return;
    }
    pattern_ = p;
    highlight_on_ = true;
    const u64 last = std::min(line1, lines_of(ed) - 1);
    // Which lines have a match (one is enough for a line).
    std::vector<bool> hit(last - line0 + 1, false);
    const u32 runs = overruns(p);
    NextLines lines_after(ed.buf);
    each_whole(ed.buf, p, ed.buf.line_start(line0), ed.line_end(last) + 1, true, [&](const RegexMatch& m) {
        const u64 l = ed.buf.line_of(std::min(m.start, ed.buf.size()));
        if (l >= line0 && l <= last) hit[l - line0] = true;
        return true;
    });
    (void)lines_after;
    if (overruns(p) != runs) {
        message_ = VimRegex::kTooSlow;
        return;
    }
    LineMarks marks;
    for (u64 l = line0; l <= last; ++l)
        if (hit[l - line0] != invert) marks.add(ed.buf.line_start(l), ed.line_end(l));
    if (marks.ls.empty()) {
        message_ = invert ? "Pattern found in every line: " + p.text : "Pattern not found: " + p.text;
        return;
    }
    if (cmd.empty()) {  // (Vim prints them: here, how many)
        message_ = std::to_string(marks.ls.size()) + (marks.ls.size() == 1 ? " line" : " lines");
        go(ed, first_nonblank(ed, ed.buf.line_of(marks.ls.back())));
        return;
    }
    if (refuse()) return;
    line_marks_.push_back(std::move(marks));
    ++ex_depth_;
    in_global_ = true;
    ed.begin_group();
    std::string said;
    for (u64 ls; line_marks_.back().take(&ls);) {
        if (ls == kNone) continue;
        go(ed, std::min(ls, ed.buf.size()));
        message_.clear();
        failed_ = false;
        run_command(ed, cmd);
        if (!message_.text.empty()) said = message_.text;
        if (is_error(message_.text)) break;
    }
    ed.end_group();
    in_global_ = false;
    --ex_depth_;
    line_marks_.pop_back();
    failed_ = false;
    message_ = said;
}

// :normal KEYS: typed as Normal mode commands (no mappings), on each line of a
// range from its start, or once where the cursor is; whatever they leave
// unfinished is given up, as by Esc.
void Vim::ex_normal(Editor& ed, bool ranged, u64 line0, u64 line1, std::string_view keys) {
    if (keys.empty() || ex_depth_ > 20) return;
    LineMarks marks;
    if (ranged) {
        for (u64 l = line0; l <= line1 && l < lines_of(ed); ++l) marks.add(ed.buf.line_start(l), ed.line_end(l));
    } else {
        marks.add(0, 0);
        marks.here = true;  // (the cursor where it is)
    }
    line_marks_.push_back(std::move(marks));
    ++ex_depth_;
    ++macro_depth_;  // (its keys are no part of a macro being recorded, nor of ".")
    ed.begin_group();
    const bool here = line_marks_.back().here;
    for (u64 ls; line_marks_.back().take(&ls);) {
        if (ls == kNone && !here) continue;
        mode_ = kNormal;
        clear_pending();
        if (!here) go(ed, std::min(ls, ed.buf.size()));
        for (size_t i = 0; i < keys.size();) {
            const Decoded d = decode_utf8(reinterpret_cast<const u8*>(keys.data()) + i, keys.size() - i);
            i += d.len;
            VimKey key;
            key.ch = d.cp;
            if (d.cp == 27) key.kind = VimKey::kEsc, key.ch = 0;
            else if (d.cp == '\r' || d.cp == '\n') key.kind = VimKey::kEnter, key.ch = 0;
            else if (d.cp < 32) key.ctrl = true, key.ch = d.cp + 'a' - 1;
            feed(ed, key);
        }
        if (mode_ == kInsert || mode_ == kReplace) leave_insert(ed);
        else if (visual()) leave_visual(ed);
        else if (mode_ == kCommand) mode_ = cmd_return_;
        if (confirm_.on) confirm_end(ed);
        mode_ = kNormal;
        clear_pending();
    }
    ed.end_group();
    --macro_depth_;
    --ex_depth_;
    line_marks_.pop_back();
}

namespace {

// The text's lines from l0 to l1, without their line breaks.
std::vector<std::string> lines_text(const Editor& ed, u64 l0, u64 l1) {
    std::vector<std::string> out;
    for (u64 l = l0; l <= l1; ++l) {
        const u64 s = ed.buf.line_start(l);
        out.push_back(ed.buf.text(s, ed.line_end(l) - s));
    }
    return out;
}

// Lines l0 to l1 become `lines` (as many or not), in one replace.
void set_lines(Editor& ed, u64 l0, u64 l1, const std::vector<std::string>& lines) {
    const char* nl = line_break(ed);
    const u64 lo = ed.buf.line_start(l0), hi = ed.line_end(l1);
    std::string text;
    for (size_t i = 0; i < lines.size(); ++i) {
        if (i) text += nl;
        text += lines[i];
    }
    if (lines.empty()) {  // (the lines and a line break with them: the one after, else the one before)
        u64 a = lo, b = hi;
        if (l1 + 1 < ed.buf.line_count()) b = ed.buf.line_start(l1 + 1);
        else if (l0 > 0) a = ed.line_end(l0 - 1);
        ed.replace(a, b, "");
        return;
    }
    ed.replace(lo, hi, text);
}

}  // namespace

// :sort with its options: ! backwards, i in either case, n by the first
// number on each line (x hexadecimal, f floating point, b binary), u only
// one of lines that are the same, /pat/ by what comes after the pattern's
// match (r: by the match itself).
void Vim::ex_sort(Editor& ed, u64 line0, u64 line1, std::string_view arg, bool reverse) {
    if (refuse()) return;
    bool icase = false, unique = false, by_match = false;
    char numeric = 0;
    std::string typed;
    bool have_pattern = false;
    for (size_t i = 0; i < arg.size();) {
        const char c = arg[i];
        if (c == ' ') {
            ++i;
        } else if (c == 'i' || c == 'u' || c == 'r' || c == 'n' || c == 'x' || c == 'f' || c == 'b' || c == 'o') {
            if (c == 'i') icase = true;
            else if (c == 'u') unique = true;
            else if (c == 'r') by_match = true;
            else numeric = c;
            ++i;
        } else if (!std::isalnum(static_cast<u8>(c)) && c != '"' && c != '\\') {
            have_pattern = true;
            ++i;
            while (i < arg.size() && arg[i] != c) {
                if (arg[i] == '\\' && i + 1 < arg.size() && arg[i + 1] == c) typed += c, i += 2;
                else if (arg[i] == '\\' && i + 1 < arg.size()) typed += arg[i], typed += arg[i + 1], i += 2;
                else typed += arg[i++];
            }
            if (i < arg.size()) ++i;
        } else {
            message_ = "E474: Invalid argument";
            return;
        }
    }
    Pattern p;
    if (have_pattern) {
        p = typed.empty() ? pattern_ : typed_pattern(typed, false);
        if (p.empty()) {
            message_ = "E35: No previous regular expression";
            return;
        }
        if (p.bad()) {
            message_ = p.error;
            return;
        }
    }
    const u64 last = std::min(line1, lines_of(ed) - 1);
    std::vector<std::string> lines = lines_text(ed, line0, last);
    struct Key {
        std::string text;
        double number = 0;
        bool has_number = false;
        size_t index = 0;
    };
    std::vector<Key> keys(lines.size());
    for (size_t k = 0; k < lines.size(); ++k) {
        std::string_view key = lines[k];
        if (have_pattern) {
            RegexMatch m;
            const size_t hit = match_in(key, p, 0, &m);
            if (hit != std::string_view::npos) key = by_match ? key.substr(m.start, m.end - m.start) : key.substr(m.end);
            else if (by_match) key = {};
        }
        Key& kk = keys[k];
        kk.index = k;
        if (numeric) {
            // The first number in what is left: -12, 0x1f, 1.5e3, 0b101.
            const std::string s(key);
            for (size_t i = 0; i < s.size() && !kk.has_number; ++i) {
                const char c = s[i];
                if (numeric == 'x') {
                    if (std::isxdigit(static_cast<u8>(c))) {
                        size_t j = i;
                        if (c == '0' && j + 1 < s.size() && (s[j + 1] == 'x' || s[j + 1] == 'X')) j += 2;
                        char* e = nullptr;
                        const unsigned long long v = std::strtoull(s.c_str() + j, &e, 16);
                        if (e != s.c_str() + j) kk.number = static_cast<double>(v), kk.has_number = true;
                        if (kk.has_number && i > 0 && s[i - 1] == '-') kk.number = -kk.number;
                    }
                } else if (numeric == 'b') {
                    if (c == '0' || c == '1') {
                        size_t j = i;
                        if (c == '0' && j + 1 < s.size() && (s[j + 1] == 'b' || s[j + 1] == 'B')) j += 2;
                        char* e = nullptr;
                        const unsigned long long v = std::strtoull(s.c_str() + j, &e, 2);
                        if (e != s.c_str() + j) kk.number = static_cast<double>(v), kk.has_number = true;
                    }
                } else if (numeric == 'o') {
                    if (c >= '0' && c <= '7') {
                        kk.number = static_cast<double>(std::strtoull(s.c_str() + i, nullptr, 8));
                        kk.has_number = true;
                    }
                } else if (std::isdigit(static_cast<u8>(c)) || (numeric == 'f' && c == '.' && i + 1 < s.size() && std::isdigit(static_cast<u8>(s[i + 1])))) {
                    const bool neg = i > 0 && s[i - 1] == '-';
                    if (numeric == 'f') kk.number = std::strtod(s.c_str() + i, nullptr);
                    else kk.number = static_cast<double>(std::strtoull(s.c_str() + i, nullptr, 10));
                    if (neg) kk.number = -kk.number;
                    kk.has_number = true;
                }
            }
        } else {
            kk.text = std::string(key);
            if (icase)
                for (char& c : kk.text) c = lower(c);
        }
    }
    // (Lines without a number come first, in their order, as in Vim.)
    std::stable_sort(keys.begin(), keys.end(), [&](const Key& a, const Key& b) {
        if (numeric) {
            if (a.has_number != b.has_number) return !a.has_number;
            return a.number < b.number;
        }
        return a.text < b.text;
    });
    if (reverse) std::reverse(keys.begin(), keys.end());
    // (u: one of each run of lines that are the same all through, as in Vim;
    // two that only sort alike, by a number or a part of the line, both stay.)
    auto same = [&](const std::string& a, const std::string& b) {
        return std::ranges::equal(a, b, [&](char x, char y) { return x == y || (icase && lower(x) == lower(y)); });
    };
    std::vector<std::string> out;
    for (const Key& k : keys)
        if (!unique || out.empty() || !same(lines[k.index], out.back())) out.push_back(lines[k.index]);
    if (out == lines) return;
    const u64 removed = lines.size() - out.size();
    set_lines(ed, line0, last, out);
    go(ed, ed.buf.line_start(line0));
    if (removed) message_ = std::to_string(removed) + (removed == 1 ? " fewer line" : " fewer lines");
}

// :m ADDRESS, :t ADDRESS (:co): the lines moved, or copied, to below that
// line (0: to the top); the cursor on the last of them.
void Vim::ex_move(Editor& ed, u64 line0, u64 line1, std::string_view arg, bool copy) {
    const std::string a(arg);
    size_t at = 0;
    i64 dest = 0;
    std::string error;
    const u64 n = lines_of(ed);
    if (!ex_address(ed, a, &at, ed.buf.line_of(ed.cursor()), &dest, &error)) {
        message_ = error.empty() ? "E14: Invalid address" : error;
        return;
    }
    while (at < a.size() && a[at] == ' ') ++at;
    if (at < a.size()) {
        message_ = "E488: Trailing characters: " + a.substr(at);
        return;
    }
    if (dest < 0 || dest > static_cast<i64>(n)) {
        message_ = "E16: Invalid range";
        return;
    }
    if (refuse()) return;
    const u64 d = static_cast<u64>(dest);  // below line d (from 1), 0: above the first
    const u64 last = std::min(line1, n - 1);
    const u64 L1 = line0 + 1, L2 = last + 1;  // (the range, from 1)
    const std::vector<std::string> block = lines_text(ed, line0, last);
    const u64 count = block.size();
    u64 end_line;  // (the last of them afterwards, from 0)
    if (copy) {
        std::vector<std::string> out;
        if (d == 0) {
            out = block;
            out.push_back(lines_text(ed, 0, 0)[0]);
            set_lines(ed, 0, 0, out);
            end_line = count - 1;
        } else {
            out = lines_text(ed, d - 1, d - 1);
            out.insert(out.end(), block.begin(), block.end());
            set_lines(ed, d - 1, d - 1, out);
            end_line = d - 1 + count;
        }
    } else if (d >= L1 && d < L2) {
        message_ = "E134: Cannot move a range of lines into itself";
        return;
    } else if (d == L2 || d + 1 == L1) {  // (where they are already)
        end_line = last;
    } else if (d > L2) {  // down: the lines between come up, then the block
        std::vector<std::string> out = lines_text(ed, last + 1, d - 1);
        out.insert(out.end(), block.begin(), block.end());
        set_lines(ed, line0, d - 1, out);
        end_line = d - 1;
    } else {  // up: the block, then the lines between
        std::vector<std::string> out = block, between = lines_text(ed, d, line0 - 1);
        out.insert(out.end(), between.begin(), between.end());
        set_lines(ed, d, last, out);
        end_line = d + count - 1;
    }
    go(ed, first_nonblank(ed, std::min(end_line, lines_of(ed) - 1)));
}

namespace {

// A register's or a line's text for a list: line breaks as ^J, control characters as ^X, cut short.
std::string shown_text(std::string_view t, size_t most = 120) {
    std::string out;
    for (size_t i = 0; i < t.size() && out.size() < most; ++i) {
        const u8 c = static_cast<u8>(t[i]);
        if (c == '\n') out += "^J";
        else if (c == '\r') out += "^M";
        else if (c < 32) out += '^', out += static_cast<char>(c + 64);
        else out += static_cast<char>(c);
    }
    return out;
}

}  // namespace

std::vector<std::string> Vim::history_of(char kind) const {
    std::vector<std::string> out;
    for (const std::string& h : history_)
        if (h.size() > 1 && (kind == ':' ? h[0] == ':' : h[0] != ':')) out.push_back(h.substr(1));
    return out;
}

std::vector<std::string> Vim::registers_list(std::string_view which) const {
    std::vector<std::string> out{"Type Name Content"};
    auto wanted = [&](char r) { return which.empty() || which.find(r) != std::string_view::npos; };
    auto row = [&](char name, const Register& r) {
        if (r.text.empty() || !wanted(name)) return;
        const char type = r.blockwise ? 'b' : r.linewise ? 'l' : 'c';
        out.push_back(std::string("  ") + type + "  \"" + name + "   " + shown_text(r.text));
    };
    static constexpr std::string_view kOrder = "\"0123456789abcdefghijklmnopqrstuvwxyz-.:/";
    for (const char r : kOrder) {
        const char key = r;
        if (r == '.') {
            if (!last_inserted_.empty() && wanted('.')) out.push_back("  c  \".   " + shown_text(last_inserted_));
            continue;
        }
        if (r == '/') {
            if (!pattern_.empty() && wanted('/')) out.push_back("  c  \"/   " + shown_text(pattern_.text));
            continue;
        }
        if (r == ':') {
            for (size_t i = history_.size(); i-- > 0;)
                if (history_[i][0] == ':') {
                    if (wanted(':')) out.push_back("  c  \":   " + shown_text(std::string_view(history_[i]).substr(1)));
                    break;
                }
            continue;
        }
        const auto it = regs_.find(key);
        if (it != regs_.end() && it->second) row(r, *it->second);
    }
    return out;
}

// :retab[!] [N]: the runs of blanks with a tab in them made again, at the
// same columns: as spaces where the file is indented with spaces, else as
// tabs (and spaces to make up the rest); with !, runs of spaces too. N: the
// tab width they are made for, which the text has from then on (the runs
// read at the width it had).
void Vim::retab(Editor& ed, u64 line0, u64 line1, bool bang, std::string_view arg) {
    u32 to = ed.tab_width;
    if (!arg.empty()) {
        u32 n = 0;
        for (const char c : arg) {
            if (!std::isdigit(static_cast<u8>(c)) || n > 1000) {
                message_ = "E475: Invalid argument: " + std::string(arg);
                return;
            }
            n = n * 10 + static_cast<u32>(c - '0');
        }
        if (n == 0) {
            message_ = "E487: Argument must be positive";
            return;
        }
        to = n;
    }
    bool tabs = false;
    ed.guess_indent(&tabs);
    const u32 from = std::max<u32>(1, ed.tab_width);
    ed.begin_group();
    for (u64 l = std::min(line1, lines_of(ed) - 1) + 1; l-- > line0;) {
        const u64 ls = ed.buf.line_start(l);
        const std::string text = ed.buf.text(ls, ed.line_end(l) - ls);
        // (The runs, from the line's end: each made again where it is.)
        std::vector<std::pair<size_t, size_t>> runs;
        for (size_t i = 0; i < text.size();) {
            if (text[i] != ' ' && text[i] != '\t') {
                ++i;
                continue;
            }
            size_t j = i;
            bool tab = false;
            while (j < text.size() && (text[j] == ' ' || text[j] == '\t')) tab = tab || text[j++] == '\t';
            if (tab || (bang && tabs && j - i > 1)) runs.push_back({i, j});
            i = j;
        }
        for (size_t k = runs.size(); k-- > 0;) {
            const auto [i, j] = runs[k];
            ed.tab_width = from;
            u64 c0 = ed.col_between(ls, ls + i), c1 = c0;
            for (size_t x = i; x < j; ++x) c1 = text[x] == '\t' ? (c1 / from + 1) * from : c1 + 1;
            std::string made;
            if (!tabs) {
                made.assign(c1 - c0, ' ');
            } else {
                u64 c = c0;
                while ((c / to + 1) * to <= c1) made += '\t', c = (c / to + 1) * to;
                made.append(c1 - c, ' ');
            }
            if (made != std::string_view(text).substr(i, j - i)) ed.replace(ls + i, ls + j, made);
        }
    }
    ed.tab_width = to;
    ed.end_group();
    go(ed, std::min(ed.cursor(), ed.buf.size()));
}

// :let @r = 'text' (or "text", with its escapes; or @s, another register):
// a register given text, as Vim's :let does. (Registers only: blit has no
// Vim script variables.)
void Vim::let(Editor& ed, std::string_view arg) {
    (void)ed;
    std::string_view a = trimmed(arg);
    if (a.size() < 2 || a[0] != '@') {
        message_ = "E15: Only registers can be set with :let here (:let @r = 'text')";
        return;
    }
    const char reg = a[1] == '@' ? '"' : a[1];
    a = trimmed(a.substr(2));
    bool append = false;
    if (a.starts_with(".=")) append = true, a.remove_prefix(2);
    else if (a.starts_with("=")) a.remove_prefix(1);
    else return void(message_ = "E15: Invalid expression: " + std::string(arg));
    a = trimmed(a);
    std::string text;
    if (a.size() >= 2 && a.front() == '\'' && a.back() == '\'') {
        for (size_t i = 1; i + 1 < a.size(); ++i) {
            text += a[i];
            if (a[i] == '\'' && a[i + 1] == '\'') ++i;  // ('' is a quote)
        }
    } else if (a.size() >= 2 && a.front() == '"' && a.back() == '"') {
        for (size_t i = 1; i + 1 < a.size(); ++i) {
            if (a[i] != '\\' || i + 2 >= a.size()) {
                text += a[i];
                continue;
            }
            const char e = a[++i];
            text += e == 'n' ? '\n' : e == 't' ? '\t' : e == 'r' ? '\r' : e == 'e' ? '\x1b' : e;
        }
    } else if (a.size() == 2 && a[0] == '@') {
        text = fetch(a[1] == '@' ? '"' : a[1])->text;
    } else {
        message_ = "E15: Invalid expression: " + std::string(a) + " (a string in quotes, or a register: @a)";
        return;
    }
    if (reg == '/') {
        pattern_ = typed_pattern(append ? pattern_.text + text : text);  // (as if typed after "/")
        search_off_ = {};
        highlight_on_ = true;
        return;
    }
    const bool upper = reg >= 'A' && reg <= 'Z';
    if (!(reg == '"' || reg == '+' || reg == '*' || reg == '-' || (reg >= 'a' && reg <= 'z') || upper || (reg >= '0' && reg <= '9'))) {
        message_ = "E354: Invalid register name: '" + std::string(1, reg) + "'";
        return;
    }
    if (append) text = fetch(upper ? static_cast<char>(reg - 'A' + 'a') : reg)->text + text;
    const bool linewise = !text.empty() && text.back() == '\n';
    store(upper && append ? static_cast<char>(reg - 'A' + 'a') : reg == '"' ? 0 : reg, std::move(text), linewise, true, "\n");
}

// :changes: the change list, the newest last, `>` where g; and g, are.
std::vector<std::string> Vim::changes_list(const Editor& ed) const {
    std::vector<std::string> out{"change line  col text"};
    for (size_t i = 0; i < changes_.size(); ++i) {
        const u64 at = std::min(changes_[i], ed.buf.size());
        const u64 l = ed.buf.line_of(at), s0 = ed.buf.line_start(l);
        char head[48];
        const size_t back = changes_.size() - i;
        std::snprintf(head, sizeof head, "%c%6zu %5llu %4llu ", i == change_at_ ? '>' : ' ', back, static_cast<unsigned long long>(l + 1), static_cast<unsigned long long>(at - s0));
        out.push_back(head + shown_text(ed.buf.text(s0, std::min<u64>(ed.line_end(l) - s0, 200))));
    }
    if (change_at_ >= changes_.size()) out.push_back(">");
    return out;
}

std::vector<std::string> Vim::marks_list(const Editor& ed, std::string_view which) const {
    std::vector<std::string> out{"mark line  col file/text"};
    auto add = [&](char name, u64 at) {
        if (at == kNone || (!which.empty() && which.find(name) == std::string_view::npos)) return;
        at = std::min(at, ed.buf.size());
        const u64 l = ed.buf.line_of(at), s0 = ed.buf.line_start(l);
        char head[40];
        std::snprintf(head, sizeof head, " %c %6llu %4llu ", name, static_cast<unsigned long long>(l + 1), static_cast<unsigned long long>(at - s0));
        out.push_back(head + shown_text(ed.buf.text(s0, std::min<u64>(ed.line_end(l) - s0, 200))));
    };
    add('\'', prev_jump_);
    for (char c = 'a'; c <= 'z'; ++c)
        if (const auto it = marks_.find(buffer_id * 256 + static_cast<u8>(c)); it != marks_.end()) add(c, it->second);
    for (char c = 'A'; c <= 'Z'; ++c)
        if (const auto it = marks_.find(buffer_id * 256 + static_cast<u8>(c)); it != marks_.end()) add(c, it->second);
    add('.', last_change_);
    add('^', last_insert_at_);
    add('<', last_vstart_ == kNone ? kNone : std::min(last_vstart_, last_vend_));
    add('>', last_vstart_ == kNone ? kNone : std::max(last_vstart_, last_vend_));
    return out;
}

// ---------------------------------------------------------------- the state file

namespace {

constexpr std::string_view kStateFirst = "blit vim 1";

// A field of the state file: \ \t \n and \r written as escapes.
std::string state_escape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '\t') out += "\\t";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else out += c;
    }
    return out;
}

std::string state_unescape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\' || i + 1 == s.size()) {
            out += s[i];
            continue;
        }
        const char n = s[++i];
        out += n == 't' ? '\t' : n == 'n' ? '\n' : n == 'r' ? '\r' : n;
    }
    return out;
}

// A line's fields, split at tabs (the last takes the rest).
std::vector<std::string_view> state_fields(std::string_view line, size_t most) {
    std::vector<std::string_view> out;
    while (out.size() + 1 < most) {
        const size_t tab = line.find('\t');
        if (tab == std::string_view::npos) break;
        out.push_back(line.substr(0, tab));
        line.remove_prefix(tab + 1);
    }
    out.push_back(line);
    return out;
}

u64 state_number(std::string_view s) {
    u64 n = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') return n;
        n = n * 10 + static_cast<u64>(c - '0');
    }
    return n;
}

bool kept_mark(u64 name) { return (name >= 'a' && name <= 'z') || (name >= 'A' && name <= 'Z'); }
bool kept_register(char name) { return (name >= 'a' && name <= 'z') || (name >= '0' && name <= '9') || name == '-' || name == '"'; }

constexpr size_t kStateHistory = 200;     // the command lines and searches kept
constexpr size_t kStateRegister = 1 << 20;  // a register bigger than this is not kept

}  // namespace

std::string Vim::state_text(const MarkWhere& where) const {
    std::string out = std::string(kStateFirst) + "\n";
    // Registers: reg, its name, l (whole lines) b (a block) or c, its text.
    std::vector<char> names;
    for (const auto& [name, r] : regs_)
        if (kept_register(name) && r && r->text.size() <= kStateRegister) names.push_back(name);
    std::ranges::sort(names);
    for (const char name : names) {
        const Register& r = *regs_.at(name);
        out += "reg\t" + std::string(1, name) + "\t" + (r.blockwise ? "b" : r.linewise ? "l" : "c") + "\t" + state_escape(r.text) + "\n";
    }
    // Macros: macro, its name, its keys (each: its kind, c for Ctrl, the character).
    std::vector<char> macro_names;
    for (const auto& [name, keys] : macros_)
        if (kept_register(name) && !keys.empty()) macro_names.push_back(name);
    std::ranges::sort(macro_names);
    for (const char name : macro_names) {
        out += "macro\t" + std::string(1, name) + "\t";
        const std::vector<VimKey>& keys = macros_.at(name);
        for (size_t i = 0; i < keys.size(); ++i)
            out += (i ? " " : "") + std::to_string(keys[i].kind) + (keys[i].ctrl ? "c" : "") + ":" + std::to_string(keys[i].ch);
        out += "\n";
    }
    // The history: hist, ":" "/" or "?" with what was typed, oldest first.
    for (size_t i = history_.size() > kStateHistory ? history_.size() - kStateHistory : 0; i < history_.size(); ++i)
        out += "hist\t" + state_escape(history_[i]) + "\n";
    // Marks: mark, its letter, the line and the byte in it, the file.
    std::map<std::string, std::vector<FileMark>> marks = file_marks_;
    std::map<std::string, std::set<char>> open;  // (a file with a document: its marks are the document's)
    for (const auto& [key, off] : marks_) {
        const u64 buffer = key / 256;
        const char name = static_cast<char>(key % 256);
        if (!kept_mark(key % 256)) continue;
        std::string path;
        u64 line = 0, col = 0;
        if (!where || !where(buffer, off, &path, &line, &col) || path.empty()) continue;
        if (!open[path].insert(name).second) continue;
        std::vector<FileMark>& those = marks[path];
        std::erase_if(those, [&](const FileMark& m) { return m.name == name; });
        those.push_back({name, line, col});
    }
    for (auto& [path, those] : marks) {
        if (path.find('\n') != std::string::npos) continue;
        std::ranges::sort(those, {}, &FileMark::name);
        for (const FileMark& m : those) out += "mark\t" + std::string(1, m.name) + "\t" + std::to_string(m.line) + "\t" + std::to_string(m.col) + "\t" + path + "\n";
    }
    return out;
}

std::vector<std::pair<char, std::string>> Vim::macros() const {
    std::vector<std::pair<char, std::string>> out;
    for (const auto& [name, keys] : macros_) {
        if (keys.empty()) continue;
        // (Characters as they are, but "<", which starts a key's name, and a
        // space that is not between two of them: it would not be seen, or
        // might be trimmed.)
        auto letter = [&](size_t i) { return i < keys.size() && keys[i].kind == VimKey::kChar && !keys[i].ctrl && keys[i].ch != ' '; };
        std::string text;
        for (size_t i = 0; i < keys.size(); ++i) {
            if (letter(i) ? keys[i].ch != '<' : keys[i].kind == VimKey::kChar && !keys[i].ctrl && i > 0 && letter(i - 1) && letter(i + 1)) {
                append_utf8(&text, keys[i].ch);
                continue;
            }
            MapKey k;
            k.kind = keys[i].kind;
            k.mods = keys[i].ctrl ? static_cast<u8>(MapKey::kCtrl) : u8{0};
            k.ch = keys[i].ch;
            text += key_notation(std::span(&k, 1));
        }
        out.emplace_back(name, std::move(text));
    }
    std::ranges::sort(out);
    return out;
}

bool Vim::set_macro(char name, std::string_view text, std::string* why) {
    std::string whole;
    for (const char c : text)
        if (c != '\n' && c != '\r') whole += c;
    std::vector<MapKey> keys;
    if (!parse_keys(whole, {}, &keys, why)) return false;
    std::vector<VimKey> out;
    for (const MapKey& k : keys) {
        if (k.kind > MapKey::kDelete || (k.mods & ~MapKey::kCtrl)) {
            if (why) *why = key_notation(std::span(&k, 1)) + " is not a key a macro can hold (Vim's own are: characters, <C-a>, <Esc>, <CR>, <Left> ...)";
            return false;
        }
        out.push_back({k.kind, k.ch, (k.mods & MapKey::kCtrl) != 0});
    }
    if (out.empty()) macros_.erase(name);
    else macros_[name] = std::move(out);
    return true;
}

void Vim::state_take(std::string_view text) {
    if (!text.starts_with(kStateFirst)) return;
    std::erase_if(regs_, [](const auto& kv) { return kept_register(kv.first); });  // (the file has what is kept)
    macros_.clear();
    history_.clear();
    file_marks_.clear();
    std::erase_if(marks_, [](const auto& kv) { return kept_mark(kv.first % 256); });
    while (!text.empty()) {
        const size_t nl = text.find('\n');
        const std::string_view line = text.substr(0, nl);
        text = nl == std::string_view::npos ? std::string_view{} : text.substr(nl + 1);
        const std::vector<std::string_view> f = state_fields(line, 5);
        if (f[0] == "reg" && f.size() >= 4 && f[1].size() == 1 && kept_register(f[1][0])) {
            auto r = std::make_shared<Register>();
            r->linewise = f[2] == "l";
            r->blockwise = f[2] == "b";
            r->text = state_unescape(state_fields(line, 4)[3]);
            regs_[f[1][0]] = std::move(r);
        } else if (f[0] == "macro" && f.size() >= 3 && f[1].size() == 1 && kept_register(f[1][0])) {
            std::vector<VimKey>& keys = macros_[f[1][0]];
            std::string_view rest = state_fields(line, 3)[2];
            while (!rest.empty()) {
                const size_t sp = rest.find(' ');
                const std::string_view k = rest.substr(0, sp);
                rest = sp == std::string_view::npos ? std::string_view{} : rest.substr(sp + 1);
                const size_t colon = k.find(':');
                if (colon == std::string_view::npos) continue;
                VimKey key;
                key.kind = static_cast<u8>(std::min<u64>(state_number(k), VimKey::kDelete));
                key.ctrl = k.substr(0, colon).ends_with('c');
                key.ch = static_cast<u32>(state_number(k.substr(colon + 1)));
                keys.push_back(key);
            }
        } else if (f[0] == "hist" && f.size() >= 2) {
            std::string h = state_unescape(state_fields(line, 2)[1]);
            if (h.size() > 1 && (h[0] == ':' || h[0] == '/' || h[0] == '?')) history_.push_back(std::move(h));
        } else if (f[0] == "mark" && f.size() == 5 && f[1].size() == 1 && kept_mark(static_cast<u8>(f[1][0])) && !f[4].empty()) {
            file_marks_[std::string(f[4])].push_back({f[1][0], state_number(f[2]), state_number(f[3])});
        }
    }
    history_at_ = history_.size();
    // The last search: n and N look for it again, with its offset (the last
    // of them, in "/foo/;/bar/e"). A search typed with no pattern ("//e")
    // was for the one before it.
    bool newest = true;
    for (auto it = history_.rbegin(); it != history_.rend(); ++it) {
        char sep = (*it)[0];
        if (sep != '/' && sep != '?') continue;
        std::string_view typed = std::string_view(*it).substr(1), pat;
        SearchOffset off;
        for (;;) {
            const size_t cut = search_offset_at(typed, sep);
            if (cut != 0 && !typed.empty()) pat = typed.substr(0, cut);
            std::string_view chain;
            off = {};
            if (cut == std::string_view::npos || !parse_search_offset(typed.substr(cut + 1), &off, &chain)) break;
            if (chain.empty() || (chain[0] != '/' && chain[0] != '?')) break;
            sep = chain[0];
            typed = chain.substr(1);
        }
        if (std::exchange(newest, false)) search_off_ = off, search_forward_ = sep == '/';
        if (pat.empty()) continue;
        pattern_ = typed_pattern(pat);
        break;
    }
}

void Vim::marks_for(u64 buffer, const std::string& path, const std::function<u64(u64 line, u64 col)>& off) {
    const auto it = file_marks_.find(path);
    if (it == file_marks_.end()) return;
    for (const FileMark& m : it->second) marks_.try_emplace(buffer * 256 + static_cast<u8>(m.name), off(m.line, m.col));  // (one set since is newer)
    file_marks_.erase(it);
}

void Vim::marks_away(u64 buffer, const MarkWhere& where) {
    shelved_.erase(buffer);  // (its jumps and changes: a document opened again is another buffer)
    for (auto it = marks_.begin(); it != marks_.end();) {
        if (it->first / 256 != buffer) {
            ++it;
            continue;
        }
        std::string path;
        u64 line = 0, col = 0;
        if (kept_mark(it->first % 256) && where && where(buffer, it->second, &path, &line, &col) && !path.empty()) {
            std::vector<FileMark>& those = file_marks_[path];
            std::erase_if(those, [&](const FileMark& m) { return m.name == static_cast<char>(it->first % 256); });
            those.push_back({static_cast<char>(it->first % 256), line, col});
        }
        it = marks_.erase(it);
    }
}

// ---------------------------------------------------------------- keys in

u32 Vim::feed(Editor& ed, const VimKey& k) {
    typed_.clear();
    const Editor* const was = std::exchange(ed_now_, &ed);
    struct Back {
        const Editor*& to;
        const Editor* was;
        ~Back() { to = was; }
    } back{ed_now_, was};
    const bool idle = mode_ == kNormal && !op_ && !counted_ && !reg_ && await_ == kNothing;
    if (idle) {
        failed_ = false, cmd_from_ = ed.cursor();
        // The cursor's line as it is before this command, for U (a line
        // too long to keep is not one U can put back).
        const u64 l = ed.buf.line_of(std::min(ed.cursor(), ed.buf.size())), ls = ed.buf.line_start(l), le = ed.line_end(l);
        pre_line_ = le - ls <= 65536 ? l : kNone;
        pre_lines_ = ed.buf.line_count();
        if (pre_line_ != kNone) pre_text_ = ed.buf.text(ls, le - ls);
    }
    if (macro_into_ && macro_depth_ == 0 && !replaying_) macro_keys_.push_back(k);
    if (!replaying_ && macro_depth_ == 0) {
        if (idle) {  // this key starts a command: what it changes, "." will do again
            current_.clear();
            changing_ = false;
        }
        current_.push_back(k);
    }
    u32 r = 0;
    if (confirm_.on) return confirm_key(ed, k);  // (:s///c asks about each match)
    // What a command changes is one step to undo, and undone it puts the
    // cursor back where the command began, as Vim does: before "A" took it
    // to the end of the line, "v" began a selection, ":" was typed. (Insert
    // mode has its group open already.)
    const bool grouped = mode_ != kInsert && mode_ != kReplace;
    if (grouped) ed.begin_group(cmd_from_);
    switch (mode_) {
        case kInsert:
        case kReplace:
            r = insert_key(ed, k);
            if ((r & kTyped) && !is_enter(k)) auto_indent_ = false;  // (something typed after the indent: it stays)
            break;
        case kCommand: r = command_key(ed, k); break;
        default: r = normal_key(ed, k); break;
    }
    if (grouped) ed.end_group();
    if (mode_ == kNormal && !op_ && !counted_ && !reg_ && await_ == kNothing) {
        if (changing_ && !replaying_ && macro_depth_ == 0 && !(current_.size() == 1 && current_[0].kind == VimKey::kChar && current_[0].ch == '.')) dot_ = current_;
        if (changing_) {
            last_change_ = ed.cursor();
            note_change(ed, last_change_);
            note_line_change(ed);
        }
        changing_ = false;
        if (insert_once_ == 2) {  // <C-o>, just now: the next command is the one
            insert_once_ = 1;
        } else if (insert_once_ == 1) {  // and that was it
            insert_once_ = 0;
            mode_ = once_mode_;
            // Typing was going on at the end of the line: it goes on there,
            // if the command left the cursor on that line's last character.
            const u64 at = ed.cursor(), l = ed.buf.line_of(at), end = ed.line_end(l);
            if (once_eol_ && l == once_line_ && at < end && ed.next_char(at) == end) ed.move_to(end, false);
        }
    }
    return r;
}

void Vim::keys(Editor& ed, std::string_view s) {
    static const struct {
        const char* name;
        u8 kind;
        u32 ch;
    } named[] = {{"Esc", VimKey::kEsc, 0},     {"CR", VimKey::kEnter, 0},   {"Enter", VimKey::kEnter, 0}, {"BS", VimKey::kBackspace, 0},
                 {"Tab", VimKey::kTab, 0},     {"Left", VimKey::kLeft, 0},  {"Right", VimKey::kRight, 0}, {"Up", VimKey::kUp, 0},
                 {"Down", VimKey::kDown, 0},   {"Home", VimKey::kHome, 0},  {"End", VimKey::kEnd, 0},     {"Del", VimKey::kDelete, 0},
                 {"PageUp", VimKey::kPageUp, 0}, {"PageDown", VimKey::kPageDown, 0}, {"Space", VimKey::kChar, ' '}, {"lt", VimKey::kChar, '<'}};
    for (size_t i = 0; i < s.size();) {
        VimKey k;
        const size_t close = s[i] == '<' ? s.find('>', i) : std::string_view::npos;
        if (close != std::string_view::npos && close > i + 1) {
            const std::string_view name = s.substr(i + 1, close - i - 1);
            bool known = false;
            if (name.size() == 3 && (name[0] == 'C' || name[0] == 'c') && name[1] == '-') {
                k.ch = static_cast<u32>(lower(name[2]));
                k.ctrl = true;
                known = true;
            }
            for (const auto& x : named)
                if (name == x.name) k.kind = x.kind, k.ch = x.ch, known = true;
            if (known) {
                feed(ed, k);
                i = close + 1;
                continue;
            }
        }
        const Decoded d = decode_utf8(reinterpret_cast<const u8*>(s.data()) + i, s.size() - i);
        k.ch = d.cp;
        if (k.ch == '\n') k.kind = VimKey::kEnter, k.ch = 0;
        feed(ed, k);
        i += d.len;
    }
}

}  // namespace blit
