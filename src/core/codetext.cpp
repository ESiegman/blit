#include "codetext.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <iterator>
#include <string>

namespace blit {

namespace {

constexpr u64 kNone = ~0ull;

constexpr const char* kCControls = " if else for while do ";
constexpr const char* kSvControls =
    " if else for foreach while repeat forever do always always_ff always_comb always_latch initial final ";

// (The languages blit has a grammar for, and those its comment table knows
// that a grammar from the settings brings.)
constexpr CodeStyle kStyles[] = {
    {.langs = " cpp cuda hip metal ", .line = "//", .open = "/*", .close = "*/", .tick = CodeStyle::kChar, .raw = true, .angles = true, .directive = '#',
     .comma_counts_round = true, .block_open = "{", .block_close = "}", .controls = kCControls, .format_open = "std::format(\"", .format_close = "\")"},
    {.langs = " c objc ", .line = "//", .open = "/*", .close = "*/", .tick = CodeStyle::kChar, .directive = '#', .comma_counts_round = true, .block_open = "{",
     .block_close = "}", .controls = kCControls},
    {.langs = " hlsl slang glsl wgsl devicetree ", .line = "//", .open = "/*", .close = "*/", .tick = CodeStyle::kChar, .angles = true, .directive = '#',
     .comma_counts_round = true, .block_open = "{", .block_close = "}", .controls = kCControls},
    {.langs = " java kotlin swift dart scala zig ", .line = "//", .open = "/*", .close = "*/", .tick = CodeStyle::kChar, .angles = true, .block_open = "{",
     .block_close = "}", .controls = kCControls},
    {.langs = " c_sharp ", .line = "//", .open = "/*", .close = "*/", .tick = CodeStyle::kChar, .angles = true, .directive = '#', .block_open = "{",
     .block_close = "}", .controls = " if else for foreach while do ", .format_open = "$\"", .format_close = "\""},
    {.langs = " javascript typescript tsx php ", .line = "//", .open = "/*", .close = "*/", .backtick = true, .angles = true, .block_open = "{", .block_close = "}",
     .controls = kCControls, .format_open = "`", .format_close = "`"},
    {.langs = " rust ", .line = "//", .open = "/*", .close = "*/", .tick = CodeStyle::kChar, .angles = true, .comma = CodeStyle::kUsual, .block_open = "{",
     .block_close = "}", .controls = " if else for while loop unsafe ", .format_open = "format!(\"", .format_close = "\")"},
    {.langs = " go ", .line = "//", .open = "/*", .close = "*/", .tick = CodeStyle::kChar, .backtick = true, .comma = CodeStyle::kMust, .block_open = "{",
     .block_close = "}", .controls = " if else for "},
    {.langs = " json json5 jsonc ", .line = "//", .open = "/*", .close = "*/"},
    {.langs = " css scss linkerscript asm ", .open = "/*", .close = "*/", .block_open = "{", .block_close = "}"},
    {.langs = " python ", .line = "#", .triple = true, .comma = CodeStyle::kUsual, .headed = true, .colon = true,
     .controls = " if for while with try async match ", .format_open = "f\"", .format_close = "\""},
    {.langs = " systemverilog verilog ", .line = "//", .open = "/*", .close = "*/", .tick = CodeStyle::kBase, .directive = '`', .events = true, .comma_counts = true,
     .block_open = "begin", .block_close = "end", .controls = kSvControls, .format_open = "$sformatf(\"", .format_close = "\")"},
    {.langs = " veryl ", .line = "//", .open = "/*", .close = "*/", .tick = CodeStyle::kBase, .comma = CodeStyle::kUsual, .block_open = "{", .block_close = "}",
     .controls = " if else for case switch ", .format_open = "$sformatf(\"", .format_close = "\")"},
    {.langs = " vhdl ", .line = "--", .open = "/*", .close = "*/", .tick = CodeStyle::kChar, .backslash = false, .any_case = true, .semis = true},
    {.langs = " matlab ", .line = "%", .open = "%{", .close = "%}", .own_lines = true, .tick = CodeStyle::kTranspose, .backslash = false, .more = "...", .rows = true,
     .block_close = "end", .headed = true, .controls = " if for parfor while switch try spmd ",
     .nests = " function classdef methods properties events enumeration arguments ", .format_open = "sprintf(\"", .format_close = "\")"},
    {.langs = " tlaplus ", .line = "\\*", .open = "(*", .close = "*)", .tick = CodeStyle::kBase},
    {.langs = " alloy ", .line = "//", .open = "/*", .close = "*/", .tick = CodeStyle::kBase, .block_open = "{", .block_close = "}", .controls = " "},
    {.langs = " quint ", .line = "//", .open = "/*", .close = "*/", .tick = CodeStyle::kBase, .comma = CodeStyle::kUsual, .block_open = "{", .block_close = "}",
     .controls = " if else "},
    {.langs = " lua ", .line = "--", .open = "--[[", .close = "]]", .block_open = "do", .block_close = "end", .controls = " for while ", .nests = " function if ",
     .format_open = "string.format(\"", .format_close = "\")"},
    {.langs = " ruby ", .line = "#"},
    {.langs = " cmake ", .line = "#", .tick = CodeStyle::kBase, .blanks = true},
    {.langs = " bash sh zsh tcl ", .line = "#", .block_open = "{", .block_close = "}"},
    {.langs = " toml yaml make graphql kconfig pio ", .line = "#"},
    {.langs = " latex bibtex ", .line = "%", .tick = CodeStyle::kBase},
    {.langs = " html xml markdown ", .open = "<!--", .close = "-->", .tick = CodeStyle::kBase},
    {.langs = " typst ", .line = "//", .open = "/*", .close = "*/", .tick = CodeStyle::kBase},
};
constexpr CodeStyle kPlain{};

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || static_cast<unsigned char>(c) >= 0x80; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool line_break_at(std::string_view t, u64 i) { return i < t.size() && (t[i] == '\n' || (t[i] == '\r' && i + 1 < t.size() && t[i + 1] == '\n')); }
u64 past_break(std::string_view t, u64 i) { return i < t.size() ? i + (t[i] == '\r' ? 2 : 1) : i; }

// Whether the word right before the ' at `at` is what a wide character's starts with (L'x', u8'x').
bool char_prefix(std::string_view t, u64 at) {
    u64 b = at;
    while (b > 0 && at - b < 3 && word_char(t[b - 1])) --b;
    const std::string_view w = t.substr(b, at - b);
    return w == "L" || w == "u" || w == "U" || w == "u8";
}

// Whether `what` is all there is on the line it is on.
bool alone_on_line(std::string_view t, u64 at, u64 end) {
    while (at > 0 && (t[at - 1] == ' ' || t[at - 1] == '\t')) --at;
    if (at > 0 && t[at - 1] != '\n') return false;
    while (end < t.size() && (t[end] == ' ' || t[end] == '\t' || t[end] == '\r')) ++end;
    return end >= t.size() || t[end] == '\n';
}

}  // namespace

const CodeStyle& code_style(std::string_view lang) {
    if (!lang.empty())
        for (const CodeStyle& s : kStyles)
            if (word_in(lang, s.langs)) return s;
    return kPlain;
}

bool word_in(std::string_view word, const char* list) {
    if (word.empty()) return false;
    const std::string_view l(list);
    for (size_t at = l.find(word); at != std::string_view::npos; at = l.find(word, at + 1))
        if (at > 0 && l[at - 1] == ' ' && at + word.size() < l.size() && l[at + word.size()] == ' ') return true;
    return false;
}

CodeToken CodeLexer::make(CodeToken::Kind k, u64 e) {
    CodeToken t;
    t.kind = k;
    t.s = at_;
    t.e = std::min<u64>(e, t_.size());
    at_ = t.e;
    return t;
}

// Past the closing quote of the string whose quote is at `q`; with none, the line's end.
u64 CodeLexer::string_end(u64 q, bool triple) const {
    const char c = t_[q];
    if (triple) {
        for (u64 i = q + 3; i < t_.size(); ++i) {
            if (t_[i] == '\\') ++i;
            else if (t_[i] == c && i + 2 < t_.size() && t_[i + 1] == c && t_[i + 2] == c) return i + 3;
        }
        return t_.size();
    }
    for (u64 i = q + 1; i < t_.size(); ++i) {
        if (st_.backslash && t_[i] == '\\') {
            if (line_break_at(t_, i + 1)) i = past_break(t_, i + 1) - 1;
            else ++i;
        } else if (t_[i] == c) {
            if (!st_.backslash && i + 1 < t_.size() && t_[i + 1] == c) ++i;
            else return i + 1;
        } else if (c != '`' && line_break_at(t_, i)) {
            return i;
        }
    }
    return t_.size();
}

CodeToken CodeLexer::next() {
    const u64 i = at_, n = t_.size();
    if (i >= n) return make(CodeToken::kEnd, n);
    const char c = t_[i];
    if (line_break_at(t_, i)) return make(CodeToken::kNewline, past_break(t_, i));
    if (c == ' ' || c == '\t' || c == '\r' || c == '\f') {
        u64 e = i + 1;
        while (e < n && (t_[e] == ' ' || t_[e] == '\t' || t_[e] == '\f' || (t_[e] == '\r' && !line_break_at(t_, e)))) ++e;
        return make(CodeToken::kBlank, e);
    }
    const std::string_view rest = t_.substr(i);
    auto to_line_end = [&](u64 from) {
        while (from < n && !line_break_at(t_, from)) ++from;
        return from;
    };
    if (*st_.open && rest.starts_with(st_.open) && (!st_.own_lines || alone_on_line(t_, i, i + std::strlen(st_.open)))) {
        const size_t len = std::strlen(st_.close);
        for (u64 at = t_.find(st_.close, i + std::strlen(st_.open)); at != std::string_view::npos; at = t_.find(st_.close, at + 1))
            if (!st_.own_lines || alone_on_line(t_, at, at + len)) return make(CodeToken::kComment, at + len);
        return make(CodeToken::kComment, n);
    }
    if (*st_.line && rest.starts_with(st_.line)) return make(CodeToken::kLineComment, to_line_end(i));
    if (*st_.more && rest.starts_with(st_.more)) return make(CodeToken::kMore, past_break(t_, to_line_end(i)));
    if (c == '\\' && line_break_at(t_, i + 1)) return make(CodeToken::kMore, past_break(t_, i + 1));
    if (c == '"' || (c == '`' && st_.backtick)) {
        const bool triple = c == '"' && st_.triple && rest.starts_with("\"\"\"");
        return make(CodeToken::kString, string_end(i, triple));
    }
    if (c == '\'') {
        const char before = i > 0 ? t_[i - 1] : 0;
        switch (st_.tick) {
            case CodeStyle::kBase: break;
            case CodeStyle::kQuote: return make(CodeToken::kString, string_end(i, st_.triple && rest.starts_with("'''")));
            case CodeStyle::kTranspose:
                if (word_char(before) || (before && std::strchr(")]}'\".", before))) break;
                return make(CodeToken::kString, string_end(i, false));
            case CodeStyle::kChar: {
                // ('x', '\n', '\u{1F600}', 'abcd'; and not Rust's 'a or an apostrophe in an #error.)
                if (word_char(before) && !(st_.directive == '#' && char_prefix(t_, i))) break;
                u64 e = i + 1;
                if (e < n && t_[e] == '\\') {
                    e += 2;
                    while (e < n && e - i < 14 && t_[e] != '\'' && !line_break_at(t_, e)) ++e;
                } else if (e < n && word_char(t_[e])) {
                    while (e < n && e - i < 9 && word_char(t_[e])) ++e;
                } else if (e < n && t_[e] != '\'' && !line_break_at(t_, e)) {
                    ++e;
                }
                if (e < n && e > i + 1 && t_[e] == '\'') return make(CodeToken::kString, e + 1);
                break;
            }
        }
        return make(CodeToken::kSign, i + 1);
    }
    if (word_char(c)) {
        u64 e = i + 1;
        while (e < n && (word_char(t_[e]) || (t_[e] == '\'' && st_.tick == CodeStyle::kChar && digit(c) && e + 1 < n && word_char(t_[e + 1])))) ++e;
        const std::string_view word = t_.substr(i, e - i);
        if (e < n && st_.triple && word.size() <= 2 && (t_[e] == '"' || t_[e] == '\'')) {
            bool prefix = true;
            for (const char w : word) prefix = prefix && std::strchr("rRbBuUfFtT", w);
            if (prefix) {
                const std::string_view q = t_.substr(e);
                return make(CodeToken::kString, string_end(e, q.starts_with("\"\"\"") || q.starts_with("'''")));
            }
        }
        if (e < n && st_.raw && t_[e] == '"' && word_in(word, " R LR uR UR u8R ")) {
            const size_t paren = t_.find('(', e);
            if (paren != std::string_view::npos && paren - e <= 17) {
                const std::string end = ")" + std::string(t_.substr(e + 1, paren - e - 1)) + "\"";
                const size_t at = t_.find(end, paren);
                return make(CodeToken::kString, at == std::string_view::npos ? n : at + end.size());
            }
        }
        return make(CodeToken::kWord, e);
    }
    return make(CodeToken::kSign, i + 1);
}

std::string code_uncommented(std::string_view text, const CodeStyle& style) {
    std::string out(text);
    const auto blank = [&](u64 from, u64 to) {
        for (to = std::min<u64>(to, out.size()); from < to; ++from)
            if (out[from] != '\n') out[from] = ' ';
    };
    CodeLexer lex(text, style);
    for (CodeToken k = lex.next(); k.kind != CodeToken::kEnd; k = lex.next()) {
        if (k.comment()) {
            blank(k.s, k.e);
        } else if (k.kind == CodeToken::kMore && *style.more && text.substr(k.s).starts_with(style.more)) {
            blank(k.s + std::strlen(style.more), k.e);  // (MATLAB's: the rest of the line is a comment)
        } else if (k.kind == CodeToken::kString && (style.raw || style.triple)) {
            const std::string_view s = text.substr(k.s, k.e - k.s);
            const size_t q = s.find_first_of("\"'");
            if (q == std::string_view::npos) continue;
            std::string close;
            size_t open = 0;  // (past what opens it)
            if (style.triple && s.size() >= q + 3 && s[q + 1] == s[q] && s[q + 2] == s[q]) {
                close.assign(3, s[q]), open = q + 3;
            } else if (style.raw && q > 0 && s[q] == '"' && s[q - 1] == 'R') {
                open = s.find('(', q) + 1;
                close = ")" + std::string(s.substr(q + 1, open - q - 2)) + "\"";
            } else {
                continue;
            }
            const bool closed = s.size() >= open + close.size() && s.ends_with(close);
            blank(k.s + open, k.e - (closed ? close.size() : 0));
        }
    }
    return out;
}

// The < is right after a name (or "template"), what is up to its > reads as
// types and constants do, and what comes after the > is not a value.
u64 angle_close(std::string_view t, const CodeStyle& st, u64 at) {
    if (!st.angles || at == 0) return kNone;
    u64 w = at;
    while (w > 0 && t[w - 1] == ' ') --w;
    u64 a = w;
    while (a > 0 && word_char(t[a - 1])) --a;
    if (a == w || (w != at && t.substr(a, w - a) != "template") || digit(t[a])) return kNone;
    std::vector<char> open;
    for (u64 i = at + 1; i < t.size() && i - at < 4000; ++i) {
        const char c = t[i];
        if (c == '(' || c == '[' || c == '{') {
            open.push_back(c);
        } else if (c == ')' || c == ']' || c == '}') {
            if (open.empty() || open.back() == '<') return kNone;
            open.pop_back();
        } else if (c == '<') {
            open.push_back(c);
        } else if (c == '>') {
            if (i > 0 && t[i - 1] == '-') continue;  // (->)
            if (!open.empty() && open.back() == '<') {
                open.pop_back();
            } else if (open.empty()) {
                const char after = i + 1 < t.size() ? t[i + 1] : 0;
                return word_char(after) || after == '=' ? kNone : i;
            }
        } else if (c == ';' || (c == '|' && open.empty()) || c == '"' || (c == '&' && open.empty() && i + 2 < t.size() && t[i + 1] == '&' && (t[i + 2] == ' ' || word_char(t[i + 2])))) {
            return kNone;
        }
    }
    return kNone;
}

namespace {

// The lines the comments that start a line cover, those on lines one after
// another together.
std::vector<std::pair<u64, u64>> comment_runs(std::string_view t, const CodeStyle& st) {
    std::vector<std::pair<u64, u64>> out;
    CodeLexer lex(t, st);
    u64 line = 0, depth = 0;
    bool first = true;  // (nothing but blanks on the line so far)
    std::pair<u64, u64> held{1, 0};  // a comment that started its line, until its line is seen to end with it
    auto keep = [&] {
        if (held.first > held.second) return;
        if (!out.empty() && out.back().second + 1 == held.first) out.back().second = held.second;
        else out.push_back(held);
        held = {1, 0};
    };
    for (CodeToken k = lex.next();; k = lex.next()) {
        if (k.kind == CodeToken::kEnd) {
            keep();
            break;
        }
        u64 breaks = 0;
        if (k.kind == CodeToken::kNewline || k.kind == CodeToken::kMore || k.kind == CodeToken::kComment || k.kind == CodeToken::kString)
            for (u64 i = k.s; i < k.e; ++i) breaks += t[i] == '\n';
        if (k.kind == CodeToken::kNewline || k.kind == CodeToken::kMore) {
            keep();
            line += breaks;
            first = k.kind == CodeToken::kNewline;
            continue;
        }
        if (k.kind == CodeToken::kBlank) continue;
        const bool told = k.comment() || (st.triple && k.kind == CodeToken::kString && depth == 0);
        if (told && (first || held.first <= held.second)) held = {held.first <= held.second ? held.first : line, line + breaks};
        else held = {1, 0};
        first = false;
        line += breaks;
        if (k.kind == CodeToken::kSign) {
            if (std::strchr("([{", t[k.s])) ++depth;
            else if (std::strchr(")]}", t[k.s]) && depth > 0) --depth;
        }
    }
    std::erase_if(out, [](const std::pair<u64, u64>& r) { return r.first == r.second; });
    return out;
}

std::vector<std::pair<u64, u64>> branches(std::string_view t, const CodeStyle& st) {
    std::vector<std::pair<u64, u64>> out;
    if (!st.directive) return out;
    struct Open {
        u64 line;
        bool guard;  // the #ifndef a header starts with
        size_t from;  // (of `out`: what it has given so far)
    };
    std::vector<Open> open;
    CodeLexer lex(t, st);
    u64 line = 0, codes = 0;       // (how many lines with code on them so far)
    bool first = true, was_guard = false;
    std::string guard;
    size_t guard_from = kNone, guard_to = 0;  // the guard's own branch, in `out`, until something is seen after it
    for (CodeToken k = lex.next(); k.kind != CodeToken::kEnd; k = lex.next()) {
        if (k.kind == CodeToken::kBlank || k.comment() || k.blank() || k.kind == CodeToken::kString) {
            for (u64 i = k.s; i < k.e; ++i) line += t[i] == '\n';
            if (k.kind == CodeToken::kNewline) first = true;
            if (k.kind != CodeToken::kString) continue;
        }
        const bool starts = std::exchange(first, false);
        if (starts) ++codes, guard_from = kNone;
        if (!starts || k.kind != CodeToken::kSign || t[k.s] != st.directive) continue;
        auto word = [&]() -> std::string_view {
            CodeToken w = lex.next();
            if (w.kind == CodeToken::kBlank) w = lex.next();
            if (w.blank()) line += 1, first = true;
            return w.kind == CodeToken::kWord ? t.substr(w.s, w.e - w.s) : std::string_view();
        };
        const std::string_view what = word();
        auto give = [&](const Open& o) {
            if (line > o.line + 1) out.emplace_back(o.line, line - 1);
        };
        const bool after_guard = std::exchange(was_guard, false);
        if (word_in(what, " if ifdef ifndef ")) {
            open.push_back({line, false, out.size()});
            if (what == "ifndef" && codes == 1) guard = word(), was_guard = !guard.empty();
        } else if (what == "define" && after_guard && codes == 2 && word() == guard) {
            open.back().guard = true;
        } else if (word_in(what, " elif elifdef elifndef elsif else ")) {
            if (!open.empty()) give(open.back()), open.back().line = line;
        } else if (what == "endif" && !open.empty()) {
            const size_t at = out.size();
            give(open.back());
            if (open.back().guard && open.size() == 1 && out.size() > at) guard_from = at, guard_to = out.size();
            open.pop_back();
        }
    }
    if (guard_from != kNone) out.erase(out.begin() + static_cast<std::ptrdiff_t>(guard_from), out.begin() + static_cast<std::ptrdiff_t>(guard_to));
    return out;
}

}  // namespace

std::vector<std::pair<u64, u64>> code_folds(std::string_view text, const CodeStyle& style, CodeFold what) {
    return what == CodeFold::kComments ? comment_runs(text, style) : branches(text, style);
}

}  // namespace blit
