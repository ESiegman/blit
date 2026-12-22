#include "structedit.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace blit {

namespace {

constexpr u64 kNone = ~0ull;

using Text = std::string_view;

StructPlan refuse(std::string why) {
    StructPlan p;
    p.why = std::move(why);
    return p;
}

bool blank_char(char c) { return c == ' ' || c == '\t'; }
bool name_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }
char at_of(Text t, u64 i) { return i < t.size() ? t[i] : 0; }

u64 line_start(Text t, u64 i) {
    i = std::min<u64>(i, t.size());
    while (i > 0 && t[i - 1] != '\n') --i;
    return i;
}
u64 line_end(Text t, u64 i) {  // (before its break)
    while (i < t.size() && t[i] != '\n') ++i;
    return i > 0 && i < t.size() && t[i - 1] == '\r' ? i - 1 : i;
}
u64 next_line(Text t, u64 i) {  // (where the line after starts; the text's end with none)
    while (i < t.size() && t[i] != '\n') ++i;
    return i < t.size() ? i + 1 : i;
}
u64 skip_blanks(Text t, u64 i) {
    while (i < t.size() && blank_char(t[i])) ++i;
    return i;
}
u64 back_blanks(Text t, u64 i) {
    while (i > 0 && blank_char(t[i - 1])) --i;
    return i;
}
std::string indent_at(Text t, u64 i) {  // the line's
    const u64 ls = line_start(t, i);
    return std::string(t.substr(ls, skip_blanks(t, ls) - ls));
}
bool first_on_line(Text t, u64 i) {
    i = back_blanks(t, i);
    return i == 0 || t[i - 1] == '\n';
}
bool line_done(Text t, u64 i) {  // nothing but blanks from i on
    i = skip_blanks(t, i);
    return i >= t.size() || t[i] == '\n' || t[i] == '\r';
}
bool blank_line(Text t, u64 i) { return line_done(t, line_start(t, i)); }

Text word_before(Text t, u64 end) {
    u64 a = end;
    while (a > 0 && name_char(t[a - 1])) --a;
    return t.substr(a, end - a);
}

// Where the code of the line that starts at `ls` ends: before a comment at its end.
u64 code_end(Text t, const CodeStyle& st, u64 ls) {
    CodeLexer lex(t, st, ls);
    u64 end = ls;
    for (CodeToken k = lex.next(); k.kind != CodeToken::kEnd && k.kind != CodeToken::kNewline && k.kind != CodeToken::kMore; k = lex.next())
        if (!k.blank() && !k.comment()) end = k.e;
    return end;
}

// text[lo, hi) with its lines moved from the indentation `old` to `now`: a
// line's break in a string is the string's, a line for the preprocessor
// stays where it is, and so does one not that far in. (`first`: lo is
// where a line starts, and that line moves too.)
std::string reindent(Text t, const CodeStyle& st, u64 lo, u64 hi, Text old, Text now, bool first) {
    std::string out;
    if (old == now) return std::string(t.substr(lo, hi - lo));
    auto start = [&](u64 at) -> u64 {  // a line that starts at `at`: how much of it is taken
        if (at >= hi || line_done(t, at) || !t.substr(at).starts_with(old)) return 0;
        if (st.directive == '#' && at_of(t, skip_blanks(t, at)) == '#') return 0;
        out += now;
        return old.size();
    };
    u64 at = lo;
    if (first) at += start(lo);
    CodeLexer lex(t, st, at);
    while (lex.at() < hi) {
        const CodeToken k = lex.next();
        const u64 e = std::min(k.e, hi);
        if (k.s >= e) break;
        if (k.kind == CodeToken::kNewline || k.kind == CodeToken::kMore) {
            out += t.substr(k.s, e - k.s);
            if (const u64 took = start(e)) lex.skip_to(e + took);
        } else if (k.kind == CodeToken::kComment) {
            for (u64 i = k.s; i < e;) {
                const u64 n = std::min(next_line(t, i), e);
                out += t.substr(i, n - i);
                i = n;
                if (i < e) i += start(i);
            }
        } else {
            out += t.substr(k.s, e - k.s);
        }
    }
    return out;
}

// ---------------------------------------------------------------- lists

struct Frame {
    u64 open = 0;
    char ch = 0;
    u64 close = kNone;  // (a <'s >)
};

char closer_of(char c) { return c == '(' ? ')' : c == '[' ? ']' : c == '{' ? '}' : '>'; }

// The brackets open at `cur` (one the cursor is on, either end, counts), the outermost first.
std::vector<Frame> frames_at(Text t, const CodeStyle& st, u64 cur) {
    std::vector<Frame> open;
    CodeLexer lex(t, st);
    for (CodeToken k = lex.next(); k.kind != CodeToken::kEnd && k.s <= cur; k = lex.next()) {
        if (k.kind != CodeToken::kSign) continue;
        const char c = t[k.s];
        if (c == '(' || c == '[' || c == '{') {
            open.push_back({k.s, c, kNone});
        } else if (c == '<') {
            if (const u64 to = angle_close(t, st, k.s); to != kNone) open.push_back({k.s, c, to});
        } else if (k.s < cur && (c == ')' || c == ']' || c == '}')) {
            for (size_t i = open.size(); i-- > 0;)
                if (closer_of(open[i].ch) == c && open[i].ch != '<') {
                    open.resize(i);
                    break;
                }
        } else if (k.s < cur && c == '>' && !open.empty() && open.back().close == k.s) {
            open.pop_back();
        }
    }
    return open;
}

struct Item {
    u64 s = kNone, e = kNone;     // its text, with the comments before it
    u64 tail_s = 0, tail_e = 0;   // a comment after it (and its comma) to the line's end
    char sep = 0;                 // what parts it from the next: , ; 'o' (or), ' ' blanks, '\n' the line's end; 0 the last
    u64 sep_s = 0, sep_e = 0;
};
struct List {
    u64 open = 0, close = 0;
    char ch = 0;
    std::vector<Item> items;
    bool rows = false;      // its items are in rows (MATLAB's ;)
    bool trailing = false;  // a comma after the last
    bool code = false;      // statements, not items
    bool notes = false;     // a comment in it that goes to its line's end
    bool lines = false;     // a line for the preprocessor in it
    bool odd = false;       // a comment between an item and its comma
    u64 foot_s = 0, foot_e = 0;  // comments after the last item, on lines of their own
};

// Whether blanks between two tokens part two elements of a row, as MATLAB
// has it: a value's end, then a value's start (a sign with a blank before
// it and none after, [1 -2], starts one).
bool row_breaks(Text t, const CodeToken& a, const CodeToken& b) {
    const char x = t[a.e - 1], c = t[b.s], after = at_of(t, b.e);
    const bool value = a.kind == CodeToken::kWord || a.kind == CodeToken::kString || std::strchr(")]}'", x);
    if (!value) return false;
    if (b.kind == CodeToken::kWord || b.kind == CodeToken::kString) return true;
    if (c == '(' || c == '[' || c == '{' || c == '@') return true;
    if (c == '.') return std::isdigit(static_cast<unsigned char>(after));
    if (c == '~') return after != '=';
    return (c == '+' || c == '-') && !blank_char(after) && after != '=' && after != '\n';
}

bool read_list(Text t, const CodeStyle& st, const Frame& f, List* out) {
    List& l = *out;
    l = List{};
    l.open = f.open;
    l.ch = f.ch;
    const bool matrix = st.rows && f.ch != '(';
    bool events = false;
    if (st.events && f.ch == '(') {
        const u64 b = back_blanks(t, f.open);
        events = b > 0 && t[b - 1] == '@';
    }
    Item it;
    bool started = false, lead = false, after_sep = false, gap = false, line_note = false, handle = false;
    u64 lead_s = 0, lead_e = 0, gap_s = 0;
    int lambda = 0;
    CodeToken prev;
    std::vector<Frame> in;
    auto finish = [&](char sep, u64 s, u64 e) {
        if (started && it.tail_e) {  // (a comment between it and its comma)
            if (line_note) l.odd = true;
            it.e = it.tail_e;
            it.tail_s = it.tail_e = 0;
        }
        if (!started) it.s = lead ? lead_s : s, it.e = lead ? lead_e : s;
        it.sep = sep, it.sep_s = s, it.sep_e = e;
        l.items.push_back(it);
        it = Item{};
        started = lead = handle = false;
        after_sep = true;
    };
    CodeLexer lex(t, st, f.open + 1);
    for (;;) {
        const CodeToken k = lex.next();
        if (k.kind == CodeToken::kEnd) return false;
        if (k.kind == CodeToken::kLineComment) l.notes = true;
        const char c = t[k.s];
        if (st.directive && k.kind == CodeToken::kSign && c == st.directive && first_on_line(t, k.s)) {
            u64 e = skip_blanks(t, k.e), b = e;
            while (e < t.size() && name_char(t[e])) ++e;
            if (c == '#' || word_in(t.substr(b, e - b), " ifdef ifndef elsif else endif ")) l.lines = true;
        }
        if (!in.empty()) {
            if (!k.blank()) it.e = k.e;
            if (k.kind != CodeToken::kSign) continue;
            if (c == '(' || c == '[' || c == '{') {
                in.push_back({k.s, c, kNone});
            } else if (c == '<') {
                if (const u64 to = angle_close(t, st, k.s); to != kNone) in.push_back({k.s, c, to});
            } else if (c == ')' || c == ']' || c == '}') {
                while (!in.empty() && in.back().ch == '<') in.pop_back();
                if (in.empty() || closer_of(in.back().ch) != c) return false;
                in.pop_back();
                prev = k;
                gap = false;
            } else if (c == '>' && in.back().close == k.s) {
                in.pop_back();
                prev = k;
                gap = false;
            }
            continue;
        }
        if (k.blank()) {
            if (!gap) gap = true, gap_s = k.s;
            if (k.kind == CodeToken::kMore && *st.more) {  // (what is after MATLAB's ... is a comment)
                const u64 a = skip_blanks(t, k.s + std::strlen(st.more)), e = back_blanks(t, line_end(t, k.s));
                if (a < e) {
                    l.notes = true;
                    if (started) it.tail_s = a, it.tail_e = e, line_note = false;
                    else if (after_sep && !l.items.empty()) l.items.back().tail_s = a, l.items.back().tail_e = e;
                }
            }
            if (k.kind == CodeToken::kNewline && matrix) {
                if (started) {
                    const Item had = it;  // (a comment at a row's end is the row's)
                    it.tail_s = it.tail_e = 0;
                    finish('\n', k.s, k.e);
                    l.items.back().tail_s = had.tail_s, l.items.back().tail_e = had.tail_e;
                } else if (!lead && !l.items.empty() && l.items.back().sep == ',') {
                    l.items.back().sep = '\n';
                }
            }
            if (k.kind != CodeToken::kBlank) after_sep = false;
            continue;
        }
        if (k.comment()) {
            const bool ends = line_done(t, k.e);
            if (started) {
                if (ends) it.tail_s = it.tail_e ? it.tail_s : k.s, it.tail_e = k.e, line_note = k.kind == CodeToken::kLineComment;
                else it.e = k.e;
            } else if (after_sep && ends && !l.items.empty() && !l.items.back().tail_e) {
                l.items.back().tail_s = k.s, l.items.back().tail_e = k.e;
            } else {
                if (!lead) lead = true, lead_s = k.s;
                lead_e = k.e;
            }
            continue;
        }
        const bool sign = k.kind == CodeToken::kSign;
        if (sign && (f.ch == '<' ? k.s == f.close : c == ')' || c == ']' || c == '}')) {
            if (c != closer_of(f.ch)) return false;
            l.close = k.s;
            break;
        }
        if (sign && c == ',' && !lambda) {
            finish(',', k.s, k.e);
            continue;
        }
        if (sign && c == ';') {
            if (matrix || (st.semis && f.ch == '(')) {
                finish(';', k.s, k.e);
                continue;
            }
            l.code = true;
        }
        if (events && k.kind == CodeToken::kWord && t.substr(k.s, 2) == "or" && k.e == k.s + 2) {
            finish('o', k.s, k.e);
            continue;
        }
        if (started && gap && !handle && (st.blanks || (matrix && row_breaks(t, prev, k)))) finish(' ', gap_s, k.s);
        if (!started) it.s = lead ? lead_s : k.s, started = true, lead = false;
        it.tail_s = it.tail_e = 0;
        it.e = k.e;
        after_sep = false;
        if (st.triple && k.kind == CodeToken::kWord && t.substr(k.s, k.e - k.s) == "lambda") ++lambda;
        else if (sign && c == ':' && lambda) --lambda;
        // (@(x) x + 1: the blank after the brackets parts nothing)
        handle = st.rows && sign && c == '@' && at_of(t, k.e) == '(' ? true : handle && gap ? false : handle;
        prev = k;
        gap = false;
        if (sign && (c == '(' || c == '[' || c == '{')) in.push_back({k.s, c, kNone});
        else if (sign && c == '<')
            if (const u64 to = angle_close(t, st, k.s); to != kNone) in.push_back({k.s, c, to});
    }
    if (started) {
        it.sep = 0;
        l.items.push_back(it);
    } else {
        if (lead) l.foot_s = lead_s, l.foot_e = lead_e;
        if (!l.items.empty()) {
            l.trailing = l.items.back().sep == ',' || l.items.back().sep == ';';
            l.items.back().sep = 0;
        }
    }
    for (size_t i = 0; i + 1 < l.items.size(); ++i) l.rows = l.rows || (matrix && (l.items[i].sep == ';' || l.items[i].sep == '\n'));
    // ((* full_case *): an attribute of SystemVerilog's, not a list in brackets.)
    if (st.events && f.ch == '(' && l.close > f.open + 2 && t[f.open + 1] == '*' && t[l.close - 1] == '*') l.code = true;
    return true;
}

// The item the cursor is in: a comma, and a comment after it, go with the one before.
size_t item_at(const List& l, u64 cur) {
    size_t k = 0;
    while (k + 1 < l.items.size() && cur >= std::max(l.items[k].sep_e, l.items[k].tail_e)) ++k;
    return k;
}

// A matrix's rows as its items; and the row the cursor is in, its elements the items.
List rows_of(const List& l) {
    List r = l;
    r.items.clear();
    bool open = false;
    for (const Item& it : l.items) {
        if (!open) r.items.push_back(it);
        else r.items.back().e = it.e, r.items.back().tail_s = it.tail_s, r.items.back().tail_e = it.tail_e, r.items.back().sep = it.sep, r.items.back().sep_s = it.sep_s, r.items.back().sep_e = it.sep_e;
        open = it.sep == ',' || it.sep == ' ';
    }
    return r;
}
List row_at(const List& l, u64 cur) {
    const size_t k = item_at(l, cur);
    auto parts = [&](size_t i) { return l.items[i].sep == ';' || l.items[i].sep == '\n' || !l.items[i].sep; };
    size_t a = k, b = k;
    while (a > 0 && !parts(a - 1)) --a;
    while (b + 1 < l.items.size() && !parts(b)) ++b;
    List r = l;
    r.items.assign(l.items.begin() + static_cast<std::ptrdiff_t>(a), l.items.begin() + static_cast<std::ptrdiff_t>(b) + 1);
    return r;
}

// Replacements in order, as one; the cursor goes `off` into the one marked.
struct Piece {
    u64 lo, hi;
    std::string with;
    bool cursor = false;
};
StructPlan join_pieces(Text t, const std::vector<Piece>& ps, u64 off) {
    StructPlan p;
    p.ok = true;
    p.lo = ps.front().lo;
    p.hi = ps.back().hi;
    u64 at = p.lo;
    p.cursor = p.lo;
    for (const Piece& x : ps) {
        p.with += t.substr(at, x.lo - at);
        if (x.cursor) p.cursor = p.lo + p.with.size() + std::min<u64>(off, x.with.size());
        p.with += x.with;
        at = x.hi;
    }
    return p;
}

StructPlan swap_in_list(Text t, const List& l, u64 cur, bool forward) {
    const size_t k = item_at(l, cur), n = l.items.size();
    if (forward ? k + 1 >= n : k == 0) return refuse(forward ? "Nothing after it in the list to swap with" : "Nothing before it in the list to swap with");
    if (l.lines) return refuse("The list has lines for the preprocessor in it: nothing moved");
    if (l.odd) return refuse("The list has a comment between an item and its comma: nothing moved");
    const Item &a = l.items[forward ? k : k - 1], &b = l.items[forward ? k + 1 : k];
    auto text = [&](u64 s, u64 e) { return std::string(t.substr(s, e - s)); };
    std::vector<Piece> ps;
    ps.push_back({a.s, a.e, text(b.s, b.e), !forward});
    // A comment at an item's line's end goes with it, where the other's line has room for one.
    auto end_of = [&](const Item& i) { return i.sep == ',' || i.sep == ';' || i.sep == 'o' ? i.sep_e : i.e; };
    const u64 ea = end_of(a), eb = end_of(b);
    const bool ta = a.tail_e != 0, tb = b.tail_e != 0;
    const std::string sa = text(a.tail_s, a.tail_e), sb = text(b.tail_s, b.tail_e);
    std::vector<Piece> last;
    if (ta && tb) {
        ps.push_back({a.tail_s, a.tail_e, sb});
        last.push_back({b.tail_s, b.tail_e, sa});
    } else if (ta && line_done(t, eb) && back_blanks(t, a.tail_s) == ea) {
        ps.push_back({ea, a.tail_e, ""});
        last.push_back({eb, eb, "  " + sa});
    } else if (tb && line_done(t, ea) && back_blanks(t, b.tail_s) == eb) {
        ps.push_back({ea, ea, "  " + sb});
        last.push_back({eb, b.tail_e, ""});
    }
    ps.push_back({b.s, b.e, text(a.s, a.e), forward});
    ps.insert(ps.end(), last.begin(), last.end());
    const Item& mine = l.items[k];
    return join_pieces(t, ps, cur > mine.s ? std::min(cur, mine.e) - mine.s : 0);
}

// ---------------------------------------------------------------- statements

// The byte to ask the tree about: on code, where the cursor is on a
// comment (the code it is about), the line's indentation or its end. kNone
// on an empty line.
u64 code_probe(Text t, const CodeStyle& st, u64 cur) {
    u64 ls = line_start(t, cur);
    if (blank_line(t, ls)) return kNone;
    for (int i = 0; i < 10000; ++i) {
        const u64 end = code_end(t, st, ls), first = skip_blanks(t, ls);
        if (end > ls) return std::clamp<u64>(i ? first : cur, first, end - 1);
        ls = next_line(t, ls);  // (a comment alone: the line it is over)
        if (ls >= t.size() || blank_line(t, ls)) return kNone;
    }
    return kNone;
}

// A line that is a comment and nothing else.
bool comment_line(Text t, const CodeStyle& st, u64 ls) {
    CodeLexer lex(t, st, ls);
    bool any = false;
    for (CodeToken k = lex.next();; k = lex.next()) {
        if (k.comment()) any = true;
        else if (k.kind != CodeToken::kBlank) return any && k.blank();
        if (k.comment() && lex.at() >= t.size()) return true;
    }
}

struct Statement {
    u64 s = 0, e = 0;  // with its comments and its ;
    bool own = false;  // it has its lines to itself
};

Statement whole_statement(Text t, const CodeStyle& st, const std::vector<CodeStatements::Item>& items, size_t k) {
    u64 s = items[k].s, e = items[k].e;
    while (e > s && std::isspace(static_cast<unsigned char>(t[e - 1]))) --e;
    const u64 bare = e;
    if (const u64 semi = skip_blanks(t, e); at_of(t, semi) == ';') e = semi + 1;
    CodeLexer lex(t, st, skip_blanks(t, e));
    const CodeToken after = lex.next();
    const bool note = after.comment() && line_done(t, after.e);
    if (!first_on_line(t, s) || (!note && !line_done(t, e))) return {s, bare, false};
    if (note) e = after.e;
    // The comments on the lines over it, up to an empty line or the one before.
    const u64 floor = k > 0 ? items[k - 1].e : 0;
    for (u64 ls = line_start(t, s); ls > floor;) {
        u64 up = line_start(t, ls - 1);
        const u64 up_end = back_blanks(t, line_end(t, up));
        if (*st.close && t.substr(up, up_end - up).ends_with(st.close)) {  // (one of several lines: from where it opens)
            const size_t open = t.rfind(st.open, up_end - std::strlen(st.close));
            if (open == Text::npos || !first_on_line(t, open)) break;
            up = line_start(t, open);
        } else if (!comment_line(t, st, up)) {
            break;
        }
        if (up < floor || (floor && line_end(t, floor) >= up)) break;
        ls = up;
        s = skip_blanks(t, ls);
    }
    return {s, e, true};
}

StructPlan swap_statements(const StructText& in, const CodeStatements& block, size_t k, bool forward) {
    const Text t = in.text;
    const std::vector<CodeStatements::Item>& items = block.items;
    const size_t o = forward ? k + 1 : k - 1;
    if ((forward ? k + 1 >= items.size() : k == 0) || items[o].fixed || items[k].fixed)
        return refuse(forward ? "Nothing after this statement to swap with" : "Nothing before this statement to swap with");
    Statement mine = whole_statement(t, *in.style, items, k), other = whole_statement(t, *in.style, items, o);
    if (!mine.own || !other.own) {
        for (Statement* x : {&mine, &other})
            if (x->own) *x = {items[x == &mine ? k : o].s, items[x == &mine ? k : o].e, false};
        for (const Statement* x : {&mine, &other})
            if (in.style->colon && t.substr(x->s, x->e - x->s).find('\n') != Text::npos) return refuse("One of the two shares its line with another statement: nothing moved");
    }
    const Statement &a = forward ? mine : other, &b = forward ? other : mine;
    return join_pieces(t, {{a.s, a.e, std::string(t.substr(b.s, b.e - b.s)), !forward}, {b.s, b.e, std::string(t.substr(a.s, a.e - a.s)), forward}},
                       in.cur > mine.s ? std::min(in.cur, mine.e) - mine.s : 0);
}

// ---------------------------------------------------------------- a list's lines

// text[s, e), an item, on one line: each line's end in it a blank, but in
// strings, and in a matrix, where it is a row's end. One with statements
// in it (a lambda's body) keeps its lines, moved to `now`.
std::string flat(Text t, const CodeStyle& st, u64 s, u64 e, Text now) {
    {
        CodeLexer lex(t, st, s);
        std::vector<char> in;
        bool code = false;
        while (lex.at() < e && !st.rows) {
            const CodeToken k = lex.next();
            if (k.kind != CodeToken::kSign) continue;
            const char c = t[k.s];
            if (c == '(' || c == '[' || c == '{') in.push_back(c);
            else if ((c == ')' || c == ']' || c == '}') && !in.empty()) in.pop_back();
            else if (c == ';' && !in.empty() && in.back() == '{') code = true;
        }
        if (code) return reindent(t, st, s, e, indent_at(t, s), now, false);
    }
    std::string out;
    std::vector<char> in;
    CodeLexer lex(t, st, s);
    bool gap = false, row = false;
    while (lex.at() < e) {
        const CodeToken k = lex.next();
        if (k.kind == CodeToken::kEnd) break;
        if (k.kind == CodeToken::kNewline || k.kind == CodeToken::kMore) {
            while (!out.empty() && blank_char(out.back())) out.pop_back();
            gap = true;
            row = row || (k.kind == CodeToken::kNewline && st.rows && !in.empty() && in.back() != '(');
            continue;
        }
        if (k.kind == CodeToken::kBlank && gap) continue;
        const char c = t[k.s], had = out.empty() ? 0 : out.back();
        if (gap) {
            const bool inner = had && std::strchr("([{", had), closing = k.kind == CodeToken::kSign && std::strchr(")]}", c);
            if (row && !inner && !closing && had != ';') {
                if (had == ',') out.pop_back();
                out += ';';
            }
            if (!inner && !closing && had) out += ' ';
            gap = row = false;
        }
        out += t.substr(k.s, std::min(k.e, e) - k.s);
        if (k.kind == CodeToken::kSign) {
            if (c == '(' || c == '[' || c == '{') in.push_back(c);
            else if ((c == ')' || c == ']' || c == '}') && !in.empty()) in.pop_back();
        }
    }
    return out;
}

// Whether a comma after the last item is there to stay when the list goes
// on one line: an empty argument, or what makes (a,) a tuple.
bool comma_stays(Text t, const CodeStyle& st, const List& l) {
    if (st.comma_counts || (st.comma_counts_round && (l.ch == '(' || l.ch == '<'))) return true;
    if (st.comma != CodeStyle::kUsual || l.items.size() != 1) return false;
    const char before = l.open > 0 ? t[l.open - 1] : 0;  // (a call, a subscript)
    const bool after_name = name_char(before) || before == ')' || before == ']';
    return l.ch == '(' ? !after_name || word_in(word_before(t, l.open), " return in and or not yield else if print assert del ") : l.ch == '[' && after_name;
}

std::string sep_text(char sep) { return sep == 'o' ? " or" : sep == ',' || sep == ';' ? std::string(1, sep) : std::string(); }

StructPlan split_list(const StructText& in, const List& l) {
    const Text t = in.text;
    const CodeStyle& st = *in.style;
    const std::string base = indent_at(t, l.open), ind = base + in.shift;
    const bool more = *st.more && !(l.rows && l.ch != '(');  // (MATLAB's lines carried on; a matrix's rows need nothing)
    const size_t k = item_at(l, in.cur);
    StructPlan p;
    p.ok = true;
    p.lo = l.open + 1;
    p.hi = l.close;
    std::string& w = p.with;
    const std::string on = more ? " " + std::string(st.more) : "";
    w = on + in.nl;
    for (size_t i = 0; i < l.items.size(); ++i) {
        const Item& it = l.items[i];
        const bool last = i + 1 == l.items.size();
        if (i == k) p.cursor = p.lo + w.size() + ind.size() + (in.cur > it.s ? std::min(in.cur, it.e) - it.s : 0);
        w += ind + reindent(t, st, it.s, it.e, indent_at(t, it.s), ind, false);
        if (!last) w += sep_text(it.sep);
        else if (!l.rows && ((l.trailing && !*st.more) || st.comma == CodeStyle::kMust || (st.comma == CodeStyle::kUsual && l.items.size() > 1))) w += ',';
        w += on;
        if (it.tail_e) w += (more ? " " : "  ") + std::string(t.substr(it.tail_s, it.tail_e - it.tail_s));
        w += in.nl;
    }
    if (l.foot_e) w += ind + reindent(t, st, l.foot_s, l.foot_e, indent_at(t, l.foot_s), ind, false) + in.nl;
    w += base;
    return p;
}

StructPlan join_list(const StructText& in, const List& l) {
    const Text t = in.text;
    if (l.notes) return refuse("A comment in the list goes to its line's end: on one line it would take the rest with it");
    const CodeStyle& st = *in.style;
    const std::string base = indent_at(t, l.open);
    const size_t k = item_at(l, in.cur);
    StructPlan p;
    p.ok = true;
    p.lo = l.open + 1;
    p.hi = l.close;
    std::string& w = p.with;
    for (size_t i = 0; i < l.items.size(); ++i) {
        const Item& it = l.items[i];
        const std::string one = flat(t, st, it.s, it.e, base);
        if (i == k) p.cursor = p.lo + w.size() + (in.cur > it.s ? std::min<u64>(in.cur - it.s, one.empty() ? 0 : one.size() - 1) : 0);
        w += one;
        if (it.sep == '\n') w += ';';
        else if (i + 1 < l.items.size()) w += sep_text(it.sep);
        else if (l.trailing && comma_stays(t, st, l)) w += ',';
        if (it.tail_e) w += " " + std::string(t.substr(it.tail_s, it.tail_e - it.tail_s));
        if (i + 1 < l.items.size()) w += ' ';
    }
    if (l.foot_e) w += " " + flat(t, st, l.foot_s, l.foot_e, base);
    return p;
}

// ---------------------------------------------------------------- blocks

// Whether what ends at `at` is something a block hangs from: "if (x)", "else", "always_ff @(posedge clk)", "2'b01:" in a case.
bool control_before(Text t, const CodeStyle& st, u64 at) {
    while (at > 0 && std::isspace(static_cast<unsigned char>(t[at - 1]))) --at;
    if (at == 0) return false;
    if (st.events && t[at - 1] == ':') return true;
    if (t[at - 1] == ')') {
        int depth = 0;
        u64 i = at;
        while (i > 0) {
            --i;
            if (t[i] == ')') ++depth;
            else if (t[i] == '(' && --depth == 0) break;
        }
        if (depth) return false;
        at = back_blanks(t, i);
    } else if (st.events && t[at - 1] == '*') {
        at = back_blanks(t, at - 1);
    }
    if (st.events && at > 0 && t[at - 1] == '@') at = back_blanks(t, at - 1);
    Text w = word_before(t, at);
    if (w == "constexpr" || w == "consteval") w = word_before(t, back_blanks(t, at - w.size()));
    return word_in(w, st.controls);
}

struct Block {
    u64 o = 0, oe = 0;  // its opening word, or its header (to the end of its line)
    u64 c = 0, ce = 0;  // its closing word (a block with none: where it ends, twice)
    bool branches = false;  // an else, a case, a catch
    bool line = true;       // (headed) what is in it starts on the line after
};

// A word block's name: "begin : name".
u64 past_label(Text t, u64 e) {
    u64 i = skip_blanks(t, e);
    if (at_of(t, i) != ':' || at_of(t, i + 1) == ':') return e;
    i = skip_blanks(t, i + 1);
    const u64 a = i;
    while (i < t.size() && name_char(t[i])) ++i;
    return i > a ? i : e;
}

constexpr const char* kBranchWords = " else elseif elif except finally case otherwise catch ";

// Blocks between words (begin and end) or under a header that a word ends (MATLAB's).
bool word_block(const StructText& in, u32 count, Block* out) {
    const Text t = in.text;
    const CodeStyle& st = *in.style;
    struct Open {
        Block b;
        bool counts;
    };
    std::vector<Open> open;
    CodeLexer lex(t, st);
    int depth = 0;
    bool start = true;  // (where a statement starts: MATLAB's words count there alone)
    std::vector<Block> around;  // (the blocks the cursor is in, the innermost first, as they close)
    for (CodeToken k = lex.next(); k.kind != CodeToken::kEnd; k = lex.next()) {
        if (k.kind == CodeToken::kBlank || k.kind == CodeToken::kMore || k.comment()) continue;
        if (k.kind == CodeToken::kNewline) {
            if (!depth) start = true;
            continue;
        }
        const char c = t[k.s];
        if (k.kind == CodeToken::kSign) {
            if (std::strchr("([{", c)) ++depth;
            else if (std::strchr(")]}", c) && depth) --depth;
            start = !depth && (c == ';' || c == ',');
            continue;
        }
        const bool here = std::exchange(start, false);
        if (k.kind != CodeToken::kWord || depth || (st.headed && !here)) continue;
        const Text w = t.substr(k.s, k.e - k.s);
        if (st.headed ? word_in(w, st.controls) : w == st.block_open) {
            Block b;
            b.o = k.s;
            b.oe = st.headed ? k.e : st.events ? past_label(t, k.e) : k.e;
            if (st.headed) {  // (its header: up to the line's end, or a , or ; outside brackets)
                CodeLexer h(t, st, k.e);
                int in_brackets = 0;
                for (CodeToken x = h.next(); x.kind != CodeToken::kEnd; x = h.next()) {
                    const char y = t[x.s];
                    if (x.kind == CodeToken::kNewline || x.comment()) break;
                    if (x.kind == CodeToken::kSign && !in_brackets && (y == ',' || y == ';')) {
                        b.oe = x.e;
                        break;
                    }
                    if (x.kind == CodeToken::kSign && std::strchr("([{", y)) ++in_brackets;
                    if (x.kind == CodeToken::kSign && std::strchr(")]}", y) && in_brackets) --in_brackets;
                    if (!x.blank()) b.oe = x.e;
                }
                b.line = line_done(t, b.oe) || comment_line(t, st, b.oe);
            }
            open.push_back({b, true});
        } else if (word_in(w, st.nests)) {
            open.push_back({{k.s, k.e, 0, 0}, false});
        } else if (st.headed && word_in(w, kBranchWords)) {
            if (!open.empty()) open.back().b.branches = true;
        } else if (w == st.block_close && !open.empty()) {
            Open o = open.back();
            open.pop_back();
            o.b.c = k.s;
            o.b.ce = st.events ? past_label(t, k.e) : k.e;
            if (o.counts && o.b.o <= in.cur && in.cur < o.b.ce) around.push_back(o.b);
            if (around.size() >= count) break;
        }
        if (k.s > in.cur && open.empty()) break;
    }
    if (count == 0 || around.size() < count) return false;
    *out = around[count - 1];
    return true;
}

// Braces around statements that hang from an "if (x)" or stand alone (not a function's or a type's).
bool brace_block(const StructText& in, u32 count, Block* out) {
    const Text t = in.text;
    const std::vector<Frame> fs = frames_at(t, *in.style, in.cur);
    for (size_t i = fs.size(); i-- > 0;) {
        if (fs[i].ch != '{') continue;
        List l;
        if (!read_list(t, *in.style, fs[i], &l)) return false;
        u64 b = fs[i].open;
        while (b > 0 && std::isspace(static_cast<unsigned char>(t[b - 1]))) --b;
        const char before = b > 0 ? t[b - 1] : ';';
        const bool alone = std::strchr(";{}", before) && (l.code || l.items.size() < 2);
        if (!alone && !control_before(t, *in.style, fs[i].open)) continue;
        if (--count) continue;
        *out = {fs[i].open, fs[i].open + 1, l.close, l.close + 1};
        return true;
    }
    return false;
}

// Python's: a header that ends in ":" and what is indented under it.
struct Logical {
    u64 s = 0, e = 0;  // its code
    u64 in = 0;        // how far in
    u64 colon = kNone; // past the first ":" outside brackets
    Text word;
};
std::vector<Logical> logical_lines(Text t, const CodeStyle& st) {
    std::vector<Logical> out;
    CodeLexer lex(t, st);
    int depth = 0, lambda = 0;
    bool on = false;
    Logical l;
    for (CodeToken k = lex.next();; k = lex.next()) {
        if (k.kind == CodeToken::kEnd || (k.kind == CodeToken::kNewline && !depth)) {
            if (std::exchange(on, false)) out.push_back(l);
            if (k.kind == CodeToken::kEnd) break;
            continue;
        }
        if (k.blank() || k.comment()) continue;
        if (!on) {
            on = true;
            lambda = 0;
            l = Logical{};
            l.s = k.s;
            l.in = k.s - line_start(t, k.s);
            if (k.kind == CodeToken::kWord) l.word = t.substr(k.s, k.e - k.s);
        }
        l.e = k.e;
        const char c = t[k.s];
        if (k.kind == CodeToken::kWord && t.substr(k.s, k.e - k.s) == "lambda") ++lambda;
        if (k.kind != CodeToken::kSign) continue;
        if (std::strchr("([{", c)) ++depth;
        else if (std::strchr(")]}", c) && depth) --depth;
        else if (c == ':' && !depth) {
            if (lambda) --lambda;
            else if (l.colon == kNone) l.colon = k.e;
        }
    }
    return out;
}

bool indent_block(const StructText& in, u32 count, Block* out) {
    const Text t = in.text;
    const std::vector<Logical> ls = logical_lines(t, *in.style);
    size_t i = ls.size();
    while (i > 0 && line_start(t, ls[i - 1].s) > in.cur) --i;
    if (i-- == 0) return false;
    auto heads = [&](const Logical& l) { return l.colon != kNone && (word_in(l.word, in.style->controls) || word_in(l.word, " def class else elif except finally case ")); };
    u64 limit = ls[i].in + (heads(ls[i]) ? 1 : 0);
    for (size_t h = i + 1; h-- > 0;) {
        if (ls[h].in >= limit) continue;
        limit = ls[h].in;
        if (!heads(ls[h])) continue;
        const Text w = ls[h].word;
        if (w == "def" || w == "class" || (w == "async" && t.substr(ls[h].s, 20).find("def") != Text::npos)) return false;
        if (--count) continue;
        out->o = ls[h].s;
        out->oe = ls[h].colon;
        out->line = ls[h].colon == ls[h].e;
        size_t last = h;
        while (last + 1 < ls.size() && ls[last + 1].in > ls[h].in) ++last;
        out->c = out->ce = ls[last].e;
        out->branches = word_in(w, kBranchWords) || w == "try" || w == "match" || (last + 1 < ls.size() && ls[last + 1].in == ls[h].in && word_in(ls[last + 1].word, " else elif except finally "));
        return last > h || !out->line;
    }
    return false;
}

bool find_block(const StructText& in, u32 count, Block* out) {
    const CodeStyle& st = *in.style;
    if (st.colon) return indent_block(in, count, out);
    if (st.block_open[0] == '{') return brace_block(in, count, out);
    return *st.block_close && word_block(in, count, out);
}

const char* const kNoBlock = "No block around the cursor";
const char* const kNoWords = "No words for a block are known for this language";
const char* const kNoFormat = "No string that takes values is known for this language";

std::string header_text(const CodeStyle& st, Text header) {
    while (!header.empty() && std::isspace(static_cast<unsigned char>(header.front()))) header.remove_prefix(1);
    while (!header.empty() && std::isspace(static_cast<unsigned char>(header.back()))) header.remove_suffix(1);
    std::string h(header);
    if (st.colon && !h.empty() && h.back() != ':') h += ':';
    return h;
}

// ---------------------------------------------------------------- strings

bool string_at(const StructText& in, u64* s, u64* e) {
    CodeLexer lex(in.text, *in.style);
    for (CodeToken k = lex.next(); k.kind != CodeToken::kEnd && k.s <= in.cur; k = lex.next())
        if (k.kind == CodeToken::kString && in.cur < k.e) return *s = k.s, *e = k.e, true;
    return false;
}

// What is before a string's own quote in what opens one that takes values, and after it.
std::string before_quote(const CodeStyle& st) { return std::string(st.format_open, std::strlen(st.format_open) - 1); }
std::string after_quote(const CodeStyle& st) { return std::string(st.format_close + 1); }

// A string that is there made one that takes values; "" if it cannot be.
std::string formatted(const CodeStyle& st, Text s, std::string* why) {
    if (st.triple) {
        const size_t q = s.find_first_of("\"'");
        std::string prefix(s.substr(0, q));
        for (const char c : prefix) {
            if (std::strchr("fFtT", c)) return *why = "The string takes values already", std::string();
            if (std::strchr("bB", c)) return *why = "A string of bytes takes no values", std::string();
        }
        std::erase_if(prefix, [](char c) { return c == 'u' || c == 'U'; });
        return "f" + prefix + std::string(s.substr(q));
    }
    if (st.format_open[0] == '`') {
        if (s[0] == '`') return *why = "The string takes values already", std::string();
        return "`" + std::string(s.substr(1, s.size() - 2)) + "`";
    }
    return before_quote(st) + std::string(s) + after_quote(st);
}

}  // namespace

StructPlan swap_items(const StructText& in, bool forward) {
    const Text t = in.text;
    const CodeStyle& st = *in.style;
    // The lists around the cursor and the blocks, from the innermost out:
    // the first with something in it to change places with.
    std::vector<Frame> fs = frames_at(t, st, in.cur);
    std::vector<CodeStatements> blocks;
    const u64 probe = code_probe(t, st, in.cur);
    const bool tree = probe != kNone && in.statements && in.statements(probe, &blocks);
    struct Level {
        size_t block = 0, item = 0;
        u64 s = 0;
    };
    std::vector<Level> levels;
    for (size_t b = 0; tree && b < blocks.size(); ++b) {
        const std::vector<CodeStatements::Item>& items = blocks[b].items;
        for (size_t i = 0; i < items.size(); ++i) {
            if (items[i].s > probe) break;
            const u64 semi = skip_blanks(t, items[i].e);
            if (probe < items[i].e || (probe == semi && at_of(t, semi) == ';')) {
                levels.push_back({b, i, items[i].s});
                break;
            }
        }
    }
    size_t at = 0;
    while (!fs.empty() || at < levels.size()) {
        if (!fs.empty() && (at >= levels.size() || fs.back().open >= levels[at].s)) {
            const Frame f = fs.back();
            fs.pop_back();
            List l;
            if (!read_list(t, st, f, &l) || l.code) continue;
            if (l.rows) {
                const List row = row_at(l, in.cur);
                l = row.items.size() > 1 ? row : rows_of(l);
            }
            if (l.items.size() > 1) return swap_in_list(t, l, in.cur, forward);
        } else {
            const Level& v = levels[at++];
            if (blocks[v.block].items.size() > 1) return swap_statements(in, blocks[v.block], v.item, forward);
        }
    }
    if (probe == kNone) return refuse("No list and no statement at the cursor");
    if (!tree) return refuse("No list at the cursor, and telling statements apart takes the language's grammar, which is not installed or not ready");
    return refuse("No list or statement at the cursor has another beside it");
}

StructPlan split_or_join(const StructText& in) {
    const Text t = in.text;
    const CodeStyle& st = *in.style;
    const std::vector<Frame> fs = frames_at(t, st, in.cur);
    List pick;
    bool have = false;
    for (size_t i = fs.size(); i-- > 0;) {
        List l;
        if (!read_list(t, st, fs[i], &l) || l.code || l.items.empty()) continue;
        if (l.rows) l = rows_of(l);
        const bool one = l.items.size() == 1;
        if (one && (have || (fs[i].ch != '[' && control_before(t, st, fs[i].ch == '(' ? l.close + 1 : l.open)) || (st.events && fs[i].open > 0 && t[fs[i].open - 1] == '@'))) continue;
        pick = std::move(l);
        have = true;
        if (!one) break;
    }
    if (!have) return refuse("No list at the cursor");
    if (pick.lines) return refuse("The list has lines for the preprocessor in it: left as it is");
    if (pick.odd) return refuse("The list has a comment between an item and its comma: left as it is");
    const bool apart = std::ranges::all_of(pick.items, [&](const Item& i) { return first_on_line(t, i.s); });
    return apart ? join_list(in, pick) : split_list(in, pick);
}

StructPlan block_add(const StructText& in, u64 lo, u64 hi, std::string_view header) {
    const Text t = in.text;
    const CodeStyle& st = *in.style;
    if (!st.headed && !*st.block_open) return refuse(kNoWords);
    if (hi > lo && hi == line_start(t, hi)) --hi;
    u64 a = line_start(t, lo), e = line_end(t, std::max(lo, hi));
    while (a < e && blank_line(t, a)) a = std::min(next_line(t, a), e);
    while (e > a && blank_line(t, line_start(t, e))) e = line_end(t, line_start(t, line_start(t, e) - 1));
    if (a >= e) return refuse("Nothing here to put a block around");
    const std::string base = indent_at(t, a);
    StructPlan p;
    p.ok = true;
    p.lo = a;
    p.hi = e;
    const std::string body = reindent(t, st, a, e, base, base + in.shift, true);
    if (st.headed) {
        const std::string h = header_text(st, header);
        if (h.empty()) return refuse("A block here needs a header, such as \"if x\"");
        p.with = base + h + in.nl + body + (*st.block_close ? in.nl + base + st.block_close : std::string());
        p.cursor = a + base.size();
        return p;
    }
    // Under an "if (x)" and further in than it: the block is that line's.
    if (a > 0) {
        const u64 up = line_start(t, a - 1), end = code_end(t, st, up);
        const std::string out = indent_at(t, up);
        if (end > up && base.size() > out.size() && control_before(t, st, end)) {
            p.lo = end;
            p.with = " " + std::string(st.block_open);
            p.cursor = end + 1;
            p.with += std::string(t.substr(end, a - end)) + std::string(t.substr(a, e - a)) + in.nl + out + st.block_close;
            // ("} else", "end else")
            const u64 next = next_line(t, e), word = skip_blanks(t, next);
            if (next > e && indent_at(t, next) == out && t.substr(word).starts_with("else") && !name_char(at_of(t, word + 4))) {
                p.hi = word;
                p.with += ' ';
            }
            return p;
        }
    }
    p.with = base + st.block_open + in.nl + body + in.nl + base + st.block_close;
    p.cursor = a + base.size();
    return p;
}

StructPlan block_remove(const StructText& in, u32 count) {
    const Text t = in.text;
    const CodeStyle& st = *in.style;
    if (!st.headed && !*st.block_open) return refuse(kNoWords);
    Block b;
    if (!find_block(in, count, &b)) return refuse(kNoBlock);
    if (b.branches) return refuse("The block has branches (an else, a case, a catch): left as it is");
    // Its opening part: the line, where it has one to itself; else the word and the blanks beside it.
    const bool own = first_on_line(t, b.o), rest = line_done(t, b.oe);
    u64 lo = b.o, from = b.oe;
    bool lines = false;  // (what is left starts where a line does)
    if (own && rest && b.oe < t.size()) lo = line_start(t, b.o), from = next_line(t, b.oe), lines = true;
    else if (!own && (rest || code_end(t, st, line_start(t, b.o)) <= b.oe)) lo = back_blanks(t, b.o);
    else from = skip_blanks(t, b.oe);
    // Its closing part.
    u64 to = b.c, hi = b.ce;
    if (b.ce > b.c) {
        if (st.rows && at_of(t, hi) == ';') ++hi;
        if (first_on_line(t, b.c)) {
            to = line_start(t, b.c);
            if (line_done(t, hi)) {
                hi = line_end(t, hi);  // (the line, and the break before it)
                if (to > from) to = line_end(t, to - 1);
                else hi = next_line(t, hi);
            } else {
                to = b.c;
                hi = skip_blanks(t, hi);
            }
        } else {
            to = std::max(from, back_blanks(t, b.c));
        }
    }
    if (to < from) to = from;
    StructPlan p;
    p.ok = true;
    p.lo = lo;
    p.hi = hi;
    if (lines && (st.headed || !control_before(t, st, b.o))) {
        u64 in_at = from;
        while (in_at < to && blank_line(t, in_at)) in_at = next_line(t, in_at);
        p.with = reindent(t, st, from, to, in_at < to ? indent_at(t, in_at) : std::string(), indent_at(t, b.o), true);
    } else {
        p.with = t.substr(from, to - from);
    }
    p.cursor = lo + (lines ? skip_blanks(p.with, 0) : 0);
    return p;
}

StructPlan block_change(const StructText& in, u32 count, std::string_view header, std::string_view open, std::string_view close) {
    const Text t = in.text;
    const CodeStyle& st = *in.style;
    if (!st.headed && !*st.block_open) return refuse(kNoWords);
    Block b;
    if (!find_block(in, count, &b)) return refuse(kNoBlock);
    if (st.headed) {
        const std::string h = header_text(st, header);
        if (h.empty()) return refuse("A block here has a header, not a pair of signs: cse e changes it");
        u64 end = b.oe;
        std::string with = h;
        if (st.rows && end > b.o && (t[end - 1] == ',' || t[end - 1] == ';') && !b.line) --end;
        return join_pieces(t, {{b.o, end, with, true}}, 0);
    }
    if (open.empty()) return refuse("The block has its words already");
    auto trim = [](Text s) {
        while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
        while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
        return std::string(s);
    };
    return join_pieces(t, {{b.o, b.oe, trim(open), true}, {b.c, b.ce, trim(close)}}, 0);
}

StructPlan pair_to_block(const StructText& in, u64 olo, u64 ohi, u64 clo, u64 chi) {
    const Text t = in.text;
    const CodeStyle& st = *in.style;
    if (st.headed) return refuse("A block here has a header, not a pair of signs: put one around lines with yse");
    if (!*st.block_open) return refuse(kNoWords);
    auto apart = [&](u64 lo, u64 hi, const char* word) {  // (a blank each side, where something is)
        const bool words = name_char(word[0]);
        const char before = lo > 0 ? t[lo - 1] : '\n', after = at_of(t, hi);
        return (words && !std::isspace(static_cast<unsigned char>(before)) ? " " : "") + std::string(word) +
               (words && after && !std::isspace(static_cast<unsigned char>(after)) && after != ';' ? " " : "");
    };
    return join_pieces(t, {{olo, ohi, apart(olo, ohi, st.block_open), true}, {clo, chi, apart(clo, chi, st.block_close)}}, 0);
}

StructPlan format_add(const StructText& in, u64 lo, u64 hi) {
    const Text t = in.text;
    const CodeStyle& st = *in.style;
    if (!*st.format_open) return refuse(kNoFormat);
    const Text what = t.substr(lo, hi - lo);
    std::string with;
    CodeLexer lex(what, st);
    if (const CodeToken k = lex.next(); k.kind == CodeToken::kString && k.e == what.size()) {
        std::string why;
        with = formatted(st, what, &why);
        if (with.empty()) return refuse(why);
    } else if (st.triple) {
        const bool lines = what.find('\n') != Text::npos, two = what.find('"') != Text::npos, one = what.find('\'') != Text::npos;
        const std::string q = lines || (two && one) ? (what.ends_with('"') || what.find("\"\"\"") != Text::npos ? "'''" : "\"\"\"") : two ? "'" : "\"";
        with = "f" + q + std::string(what) + q;
    } else {
        const char q = st.format_close[0];
        with = st.format_open;
        for (size_t i = 0; i < what.size(); ++i) {
            if (what[i] == q && !(st.backslash && i > 0 && what[i - 1] == '\\')) with += st.backslash ? '\\' : q;
            with += what[i];
        }
        with += st.format_close;
    }
    return join_pieces(t, {{lo, hi, with, true}}, 0);
}

bool format_find(const StructText& in, u64* olo, u64* ohi, u64* clo, u64* chi) {
    const Text t = in.text;
    const CodeStyle& st = *in.style;
    if (!*st.format_open) return false;
    u64 s = 0, e = 0;
    const std::string before = before_quote(st), after = after_quote(st);
    if (!string_at(in, &s, &e)) {  // (or on the call around it: std::format( and its bracket)
        StructText on = in;
        const u64 from = in.cur > before.size() ? in.cur - before.size() + 1 : 0;
        if (const size_t at = t.substr(0, std::min<u64>(t.size(), in.cur + before.size())).find(before, from); !before.empty() && at != Text::npos && at <= in.cur) on.cur = at + before.size();
        else if (!after.empty() && in.cur > 0 && t.substr(in.cur).starts_with(after)) on.cur = in.cur - 1;
        else return false;
        if (!string_at(on, &s, &e)) return false;
    }
    if (st.triple) {
        const size_t q = t.find_first_of("\"'", s);
        if (t.substr(s, q - s).find_first_of("fFtT") == Text::npos) return false;
        const u64 n = e - q >= 6 && t[q + 1] == t[q] && t[q + 2] == t[q] ? 3 : 1;
        if (e < q + 2 * n) return false;
        *olo = s, *ohi = q + n, *clo = e - n, *chi = e;
        return true;
    }
    if (t[s] != st.format_close[0] || e < s + 2 || t[e - 1] != t[s]) return false;
    if (s < before.size() || t.substr(s - before.size(), before.size()) != before || !t.substr(e).starts_with(after)) return false;
    *olo = s - before.size(), *ohi = s + 1, *clo = e - 1, *chi = e + after.size();
    return true;
}

StructPlan string_to_format(const StructText& in) {
    if (!*in.style->format_open) return refuse(kNoFormat);
    u64 s = 0, e = 0;
    if (!string_at(in, &s, &e)) return refuse("No string at the cursor");
    std::string why;
    const std::string with = formatted(*in.style, in.text.substr(s, e - s), &why);
    if (with.empty()) return refuse(why);
    // (The cursor stays on its character, past what goes before the quote.)
    return join_pieces(in.text, {{s, e, with, true}}, in.cur - s + (in.style->triple ? 1 : before_quote(*in.style).size()));
}

StructPlan format_to_string(const StructText& in, char quote) {
    if (!*in.style->format_open) return refuse(kNoFormat);
    u64 olo = 0, ohi = 0, clo = 0, chi = 0;
    if (!format_find(in, &olo, &ohi, &clo, &chi)) return refuse("No string that takes values at the cursor");
    const Text t = in.text, inner = t.substr(ohi, clo - ohi);
    std::string prefix, q(1, quote);
    if (in.style->triple) {
        for (const char c : t.substr(olo, ohi - olo))
            if (std::strchr("rR", c)) prefix += c;
        if (chi - clo == 3) q.assign(3, quote);
    }
    if (quote != t[clo])
        for (size_t i = inner.find(q); i != Text::npos; i = inner.find(q, i + 1))
            if (i == 0 || inner[i - 1] != '\\') return refuse("The string has that quote in it: left as it is");
    return join_pieces(t, {{olo, ohi, prefix + q, true}, {clo, chi, q}}, 0);
}

}  // namespace blit
