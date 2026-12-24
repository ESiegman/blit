// The copy of a MATLAB or Octave file that writes down what its lines set
// (matlive.hpp), and what it wrote, read.
//
// The calls go in on the line they are of, so the copy's lines are the
// file's, and an error's line is right as it is. In a loop a call is
// counted in place and made for the first passes alone (a call takes ten
// times what a simple statement does in Octave); each loop's first call is
// made once in a thousand after that too, which is where a loop that takes
// too long is stopped.
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <set>
#include <utility>

#include "codetext.hpp"
#include "matlabsession.hpp"
#include "matlive.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u32 kPasses = 8;       // columns shown for a line
constexpr size_t kValueMost = 48;  // characters of one value

constexpr const char* kOpens = " if for parfor while switch try spmd do unwind_protect ";
constexpr const char* kCloses = " end endif endfor endparfor endwhile endswitch end_try_catch end_unwind_protect endfunction endspmd until ";
constexpr const char* kAlone = " else otherwise try do unwind_protect unwind_protect_cleanup break continue spmd ";
constexpr const char* kHeads = " if elseif while switch case until ";
constexpr const char* kPasts = " global persistent import catch ";
// Functions called for what they do, which give nothing back: no value looked for.
constexpr const char* kNothing =
    " disp display fprintf printf puts fputs fdisp plot plot3 figure hold title xlabel ylabel zlabel legend grid axis xlim ylim colorbar colormap surf mesh subplot"
    " clc clear close clf cla error warning drawnow pause tic rng format more pkg addpath rmpath cd delete save fclose exit quit assert keyboard ";

struct Tok {
    CodeToken::Kind kind = CodeToken::kEnd;
    u64 s = 0, e = 0;
    u32 line = 0;
    u32 depth = 0;  // of the brackets it is in (an opening one is in none of its own)
    bool skip() const { return kind == CodeToken::kBlank || kind == CodeToken::kMore || kind == CodeToken::kComment; }
    bool ends() const { return kind == CodeToken::kEnd || kind == CodeToken::kNewline || kind == CodeToken::kLineComment; }
};

bool digit_first(std::string_view w) { return !w.empty() && w[0] >= '0' && w[0] <= '9'; }

// The text in tokens, the lexer's (codetext.hpp), with what is Octave's: a
// # starts a comment, and a backslash in "" takes the next character along.
std::vector<Tok> tokens_of(std::string_view t, bool octave) {
    std::vector<Tok> out;
    CodeLexer lex(t, code_style("matlab"));
    u32 line = 0, depth = 0;
    std::vector<char> open;
    for (;;) {
        const CodeToken k = lex.next();
        Tok o{k.kind, k.s, k.e, line, depth};
        if (k.kind == CodeToken::kString && octave && t[k.s] == '"') {
            u64 e = k.s + 1;
            while (e < t.size() && t[e] != '"' && t[e] != '\n') e += t[e] == '\\' && e + 1 < t.size() && t[e + 1] != '\n' ? 2 : 1;
            o.e = std::min<u64>(e < t.size() && t[e] == '"' ? e + 1 : e, t.size());
            lex.skip_to(o.e);
        } else if (k.kind == CodeToken::kSign) {
            const char c = t[k.s];
            const bool block = c == '#' && k.s + 1 < t.size() && t[k.s + 1] == '{';
            if (c == '#') {
                size_t e = t.find('\n', k.s);
                if (block)
                    if (const size_t close = t.find("\n#}", k.s); close != std::string_view::npos) e = t.find('\n', close + 1);
                o.e = e == std::string_view::npos ? t.size() : e;
                o.kind = block ? CodeToken::kComment : CodeToken::kLineComment;
                lex.skip_to(o.e);
            } else if (c == '(' || c == '[' || c == '{') {
                open.push_back(c);
                ++depth;
            } else if ((c == ')' || c == ']' || c == '}') && depth > 0) {
                open.pop_back();
                o.depth = --depth;
            }
        } else if (k.kind == CodeToken::kNewline && !open.empty() && open.back() == '(') {
            // (No line ends inside ( ): it is not finished, and the lines after it are read as their own.)
            open.clear();
            depth = o.depth = 0;
        }
        out.push_back(o);
        if (k.kind == CodeToken::kEnd) return out;
        line += static_cast<u32>(std::ranges::count(t.substr(o.s, o.e - o.s), '\n'));
    }
}

struct Put {
    u64 at = 0, del = 0;
    std::string text;
};

struct Function {
    MatliveFunction f;
    std::vector<std::string> ins;
    size_t head = 0;  // the token its header ends with (its arguments blocks', if it has any)
    bool nested = false;
};

// A file walked statement by statement. Reading (its functions) and
// marking (what is put in) are the same walk.
class Walk {
public:
    Walk(std::string_view text, bool octave) : t_(text), octave_(octave), k_(tokens_of(text, octave)) { ended_ = functions_end(); }

    bool script = false, classdef = false;
    std::vector<Function> functions;
    std::vector<Put> puts;
    std::vector<MatlivePlan::Slot> slots{{}};
    std::string target;    // the function whose own lines say where the run is ("": the script's)

    void run() {
        for (size_t i = 0; k_[i].kind != CodeToken::kEnd && !classdef;) i = statement(i);
        const u32 last = k_.back().line - (t_.ends_with('\n') ? 1 : 0);
        while (!blocks_.empty()) close(k_.size() - 1, last);
    }
    std::string_view word(size_t i) const { return t_.substr(k_[i].s, k_[i].e - k_[i].s); }
    bool ended() const { return ended_; }
    u32 slot(u32 line, bool returned) {
        slots.push_back({line, returned});
        return static_cast<u32>(slots.size() - 1);
    }
    const std::vector<Tok>& tokens() const { return k_; }

private:
    struct Block {
        enum Kind : u8 { kOther, kLoop, kFunction, kOpaque } kind = kOther;
        size_t function = 0;
    };

    // Whether the file's functions have an `end` each, as all do or none.
    bool functions_end() const {
        int open = 0, fns = 0;
        bool start = true;
        for (size_t i = 0; i < k_.size(); ++i) {
            const Tok& k = k_[i];
            if (k.skip()) continue;
            if (k.kind == CodeToken::kWord && k.depth == 0 && !after_dot(i)) {
                const std::string_view w = word(i);
                if (start && w == "function") ++fns;
                else if (start && (word_in(w, kOpens) || is_arguments(i))) ++open;
                else if (word_in(w, kCloses)) --open;
            }
            start = k.ends() || (k.kind == CodeToken::kSign && k.depth == 0 && (t_[k.s] == ';' || t_[k.s] == ',' || t_[k.s] == ')')) ||
                    (k.kind == CodeToken::kWord && word_in(word(i), kAlone));
        }
        return fns > 0 && open < 0;
    }
    bool after_dot(size_t i) const { return k_[i].s > 0 && t_[k_[i].s - 1] == '.'; }
    bool is_arguments(size_t i) const {
        if (word(i) != "arguments") return false;
        size_t j = past(i + 1);
        if (is(j, '(')) {
            while (!k_[j].ends() && !(is(j, ')') && k_[j].depth == 0)) ++j;
            j = past(j + 1);
        }
        return k_[j].ends();
    }
    size_t past(size_t i) const {
        while (k_[i].skip()) ++i;
        return i;
    }
    bool is(size_t i, char c) const { return k_[i].kind == CodeToken::kSign && t_[k_[i].s] == c; }

    // A statement's end from its first token: the token after its last one
    // that is no blank. (A word that closes a block ends it too: "x = 1 end".)
    size_t end_of(size_t i) const {
        size_t last = i;
        for (size_t j = i; !(k_[j].ends() && k_[j].depth == 0) && k_[j].kind != CodeToken::kEnd; ++j) {
            if (k_[j].depth == 0 && (is(j, ';') || is(j, ','))) break;
            if (j > i && k_[j].depth == 0 && k_[j].kind == CodeToken::kWord && word_in(word(j), kCloses) && !after_dot(j)) break;
            if (!k_[j].skip()) last = j;
        }
        return last + 1;
    }

    // What is said after a statement whose last token is before `end`: in
    // place of the ; or , that ends it, so that no two of them meet.
    void after(size_t end, const std::string& text) {
        const size_t next = past(end);
        if (k_[next].depth == 0 && (is(next, ';') || is(next, ','))) puts.push_back({k_[next].s, 1, ";" + text});
        else puts.push_back({k_[end - 1].e, 0, ";" + text});
    }

    bool looping() const { return loop_ != kNone; }
    bool opaque() const {
        return std::ranges::any_of(blocks_, [](const Block& b) { return b.kind == Block::kOpaque; });
    }

    // The call that writes down `args` ("'x',x") for a statement.
    std::string say(u32 line, const std::string& args) {
        const std::string n = std::to_string(slot(line, false)), call = "blit_live(" + n + "," + args + ");";
        if (!looping()) return call;
        counted_.push_back(n);
        const std::string c = "blit_n" + n, often = std::exchange(first_, false) ? "||~mod(" + c + ",1000)" : "";
        return c + "=" + c + "+1;if " + c + "<" + std::to_string(kPasses + 1) + often + "," + call + "end;";
    }

    static std::string arg(const std::string& expr) { return "'" + expr + "'," + expr; }

    // What an assignment's left side sets, from its first token: a name, with
    // the fields after it as far as an index ("s.fit" of s.fit(3)).
    std::string name_at(size_t i, size_t end, bool fields) const {
        std::string name(word(i));
        for (size_t j = i + 1; fields && j + 1 < end && is(j, '.') && k_[j + 1].kind == CodeToken::kWord && !digit_first(word(j + 1)); j += 2) name += "." + std::string(word(j + 1));
        return name;
    }
    // In a loop, what one pass sets of an array: y(k), c{i, j}, s.y(k + 1),
    // where asking for that again says just that ("": it may not, or the
    // left side is no such thing).
    std::string element(size_t i, size_t end) const {
        if (!looping() || k_[i].kind != CodeToken::kWord) return {};
        const std::string name = name_at(i, end, true);
        size_t open = i + 1;
        while (open < end && !is(open, '(') && !is(open, '{')) ++open;
        size_t close = end;
        while (close > open && k_[close - 1].skip()) --close;
        if (open + 1 >= close || k_[open].s != k_[i].s + name.size() || !(is(close - 1, ')') || is(close - 1, '}'))) return {};
        for (size_t j = open + 1; j < close - 1; ++j) {
            if (k_[j].kind == CodeToken::kBlank) continue;
            if (k_[j].kind == CodeToken::kWord ? word(j) == "end" || word(j) == word(i) || after_dot(j) : k_[j].kind != CodeToken::kSign || !std::strchr(",:+-*", t_[k_[j].s])) return {};
        }
        // (y(k) = [] takes it out.)
        size_t value = close;
        while (!is(value, '=')) ++value;
        value = past(value + 1);
        if (is(value, '[') && is(past(value + 1), ']')) return {};
        const std::string said(t_.substr(k_[i].s, k_[close - 1].e - k_[i].s));
        return "'" + said + "'," + said;
    }
    std::string sets(size_t i, size_t end) const {
        if (k_[i].kind == CodeToken::kWord) return digit_first(word(i)) ? std::string() : arg(name_at(i, end, true));
        if (!is(i, '[')) return {};
        std::string out;
        const u32 inside = k_[i].depth + 1;
        bool start = true;
        for (size_t j = i + 1; j < end; ++j) {
            const Tok& k = k_[j];
            if (k.depth < inside) break;
            if (k.depth == inside && (k.skip() || is(j, ','))) start = true;
            else if (start) {
                start = false;
                if (k.kind == CodeToken::kWord && !digit_first(word(j))) out += (out.empty() ? "" : ",") + arg(name_at(j, end, false));
            }
        }
        return out;
    }

    // Where an assignment's = is (0: it is none), and where its left side ends (before a += 's +).
    size_t equals(size_t i, size_t end, size_t* left) const {
        for (size_t j = i; j < end; ++j) {
            if (k_[j].depth || !is(j, '=')) continue;
            if (is(j + 1, '=') && k_[j + 1].s == k_[j].e) {
                ++j;
                continue;
            }
            const char before = j > i && k_[j - 1].kind == CodeToken::kSign ? t_[k_[j - 1].s] : 0;
            if (before && std::strchr("<>~!", before)) continue;
            *left = j;
            while (*left > i + 1 && k_[*left - 1].kind == CodeToken::kSign && std::strchr("+-*/^|&\\.", t_[k_[*left - 1].s])) --*left;
            return j;
        }
        return 0;
    }

    // "hold on", "clear -all", "format long": a function given words.
    bool command(size_t i, size_t end) const {
        if (i + 2 >= end || k_[i + 1].kind != CodeToken::kBlank) return false;
        const Tok& k = k_[i + 2];
        if (k.kind == CodeToken::kWord || k.kind == CodeToken::kString) return true;
        if (k.kind != CodeToken::kSign || std::strchr("=([{", t_[k.s])) return false;
        return i + 3 < end && k_[i + 3].kind != CodeToken::kBlank && !is(i + 3, '=') && !(is(i + 3, t_[k.s]));
    }

    size_t function(size_t i) {
        Function fn;
        fn.f.line = k_[i].line;
        size_t end = i + 1, equal = 0;
        for (; !k_[end].ends(); ++end) {
            if (is(end, '=') && k_[end].depth == 0) equal = end;
            if (is(end, ')') && k_[end].depth == 0) {
                ++end;
                break;
            }
            if (k_[end].depth == 0 && (is(end, ';') || is(end, ','))) break;
        }
        while (end > i + 1 && k_[end - 1].skip()) --end;
        bool args = false;
        for (size_t j = i + 1; j < end; ++j) {
            if (is(j, '(')) args = true;
            if (k_[j].kind != CodeToken::kWord) continue;
            const std::string w(word(j));
            if (j < equal) fn.f.outs.push_back(w);
            else if (args) fn.ins.push_back(w);
            else fn.f.name += (fn.f.name.empty() ? "" : ".") + w;
        }
        fn.f.takes = !fn.ins.empty();
        // (Its arguments blocks, which nothing may come before.)
        fn.head = end;
        for (size_t j = end;;) {
            while (k_[j].skip() || k_[j].kind == CodeToken::kNewline || k_[j].kind == CodeToken::kLineComment || is(j, ';') || is(j, ',')) ++j;
            if (k_[j].kind != CodeToken::kWord || !is_arguments(j)) break;
            bool start = false;
            for (++j; k_[j].kind != CodeToken::kEnd; ++j) {
                if (start && k_[j].kind == CodeToken::kWord && word(j) == "end") break;
                if (!k_[j].skip()) start = k_[j].ends() && k_[j].depth == 0;
            }
            if (k_[j].kind == CodeToken::kEnd) break;
            fn.head = ++j;
        }
        if (!ended_)
            while (!blocks_.empty()) close(i, k_[i].line ? k_[i].line - 1 : 0);
        fn.nested = !blocks_.empty();
        blocks_.push_back({Block::kFunction, functions.size()});
        std::string said;
        const size_t loop = std::exchange(loop_, kNone);
        for (const std::string& a : fn.ins) said += "if exist('" + a + "','var')," + say(fn.f.line, arg(a)) + "end;";
        loop_ = loop;
        if (!said.empty()) after(fn.head, said);
        const size_t next = fn.head;
        functions.push_back(std::move(fn));
        return next;
    }

    // The innermost block's end: `i` is its closing word (or the text's end).
    void close(size_t i, u32 line) {
        if (blocks_.empty()) return;
        const Block b = blocks_.back();
        blocks_.pop_back();
        if (b.kind == Block::kFunction) functions[b.function].f.last = line;
        if (b.kind != Block::kLoop || blocks_.size() != loop_) return;
        // (The outermost loop's: its counters set before it, and told after it and before a return from inside.)
        loop_ = kNone;
        if (counted_.empty() || k_[i].kind == CodeToken::kEnd) return counted_.clear(), returns_.clear();
        std::string zero, more;
        for (const std::string& n : counted_) zero += "blit_n" + n + "=0;", more += "," + n + ",blit_n" + n;
        puts.push_back({loop_at_, 0, zero});
        for (const u64 at : returns_) puts.push_back({at, 0, "blit_live('more'" + more + ");"});
        after(word(i) == "until" ? end_of(i) : i + 1, "blit_live('more'" + more + ");");
        counted_.clear();
        returns_.clear();
    }

    // Where the run is, written down before each statement of the script's
    // (or the function's) own, not of those in a loop or a branch.
    void here(size_t i) {
        const bool own = target.empty() ? blocks_.empty() : blocks_.size() == 1 && blocks_[0].kind == Block::kFunction && functions[blocks_[0].function].f.name == target;
        if (!own || k_[i].line == here_) return;  // (once for a line)
        here_ = k_[i].line;
        puts.push_back({k_[i].s, 0, "blit_live(-" + std::to_string(here_ + 1) + ");"});
    }

    size_t statement(size_t i) {
        const Tok& k = k_[i];
        if (k.skip() || k.ends() || is(i, ';') || is(i, ',')) return i + 1;
        const std::string_view w = k.kind == CodeToken::kWord ? word(i) : std::string_view();
        if (w == "function") return function(i);
        if (w == "classdef" && functions.empty() && !script) {
            classdef = true;
            return i;
        }
        if (word_in(w, kCloses)) {
            const size_t end = w == "until" ? end_of(i) : i + 1;
            close(i, k.line);
            return end;
        }
        if (std::ranges::none_of(blocks_, [](const Block& b) { return b.kind == Block::kFunction; })) script = true;
        if (is(i, '!')) {  // (a shell's command, to the line's end)
            while (!k_[i].ends() || k_[i].kind == CodeToken::kLineComment) ++i;
            return i;
        }
        here(i);
        if (w == "for" || w == "parfor" || w == "while" || w == "do") {
            if (!looping()) loop_ = blocks_.size(), loop_at_ = k.s;
            blocks_.push_back({Block::kLoop, 0});
            first_ = true;
        } else if (word_in(w, kOpens)) {
            blocks_.push_back({w == "spmd" ? Block::kOpaque : Block::kOther, 0});
        }
        if (w == "for" || w == "parfor") return loop(i);
        if (word_in(w, kAlone)) return i + 1;
        if (word_in(w, kHeads)) return header(i);
        if (w == "return") {
            if (looping()) returns_.push_back(k.s);
            return i + 1;
        }
        const size_t end = end_of(i);
        if (w == "clear" && octave_) clear(i, end);
        if (word_in(w, kPasts) || opaque()) return end;
        size_t left = end;
        if (equals(i, end, &left)) {
            const std::string part = element(i, left);
            if (const std::string args = part.empty() ? sets(i, left) : part; !args.empty()) after(end, say(k.line, args));
            return end;
        }
        // (Octave's x++ and x--.)
        if (!w.empty() && end >= i + 3 && ((is(end - 1, '+') && is(end - 2, '+')) || (is(end - 1, '-') && is(end - 2, '-')))) {
            after(end, say(k.line, arg(name_at(i, end - 2, true))));
            return end;
        }
        if (!w.empty() && command(i, end)) return end;
        expression(i, end, w);
        return end;
    }

    // `clear all` in Octave takes a script's own functions too, which its
    // copy has defined by then (in MATLAB nothing does): the variables alone.
    void clear(size_t i, size_t end) {
        std::string what;
        for (size_t j = i + 1; j < end; ++j)
            if (k_[j].kind == CodeToken::kWord || k_[j].kind == CodeToken::kString) what += (what.empty() ? "" : " ") + std::string(word(j));
        std::erase_if(what, [](char c) { return c == '\'' || c == '"' || c == '-'; });
        const bool all = what == "all" || what == "a";
        if (!all && what != "functions" && what != "f") return;
        puts.push_back({k_[i].s, k_[end - 1].e - k_[i].s, all ? "clear -global;clear -variables" : "clear blit_none"});
    }

    // The header of an if, a while: up to the ) of the one it starts with, if a statement follows it.
    size_t header(size_t i) const {
        const size_t first = past(i + 1), end = end_of(i);
        if (!is(first, '(')) return end;
        size_t j = first + 1;
        while (j < end && !(is(j, ')') && k_[j].depth == 0)) ++j;
        if (j >= end) return end;
        const size_t next = past(j + 1);
        return next < end && (k_[next].kind == CodeToken::kWord || (is(next, '[') && next > j + 1)) ? j + 1 : end;
    }

    size_t loop(size_t i) {
        size_t first = past(i + 1), end = end_of(i);
        if (is(first, '(')) {
            size_t j = first + 1, workers = 0;
            for (; j < end && !(is(j, ')') && k_[j].depth == 0); ++j)
                if (is(j, ',') && k_[j].depth == 1) workers = j;
            if (j < end) end = j + 1;
            // (parfor (i = 1:n, 4): how many workers, which a for has no place for.)
            if (word(i) == "parfor" && workers && j < end) puts.push_back({k_[workers].s, k_[j].s - k_[workers].s, {}});
            first = past(first + 1);
        }
        if (word(i) == "parfor") puts.push_back({k_[i].s, 3, {}});  // (no pool of workers started for this)
        size_t left = end;
        const size_t at = std::max(first, i + 1);
        for (left = at; left < end && !is(left, '='); ++left) {}
        if (const std::string args = left < end ? sets(at, left) : std::string(); !args.empty()) after(end, say(k_[i].line, args));
        return end;
    }

    // A statement that sets nothing: what it gives is in ans, if it gives anything.
    void expression(size_t i, size_t end, std::string_view w) {
        if (looping() || word_in(w, kNothing)) return;
        bool plain = true, ans = false;  // (a number or a text alone: 1; at the top of an Octave script)
        for (size_t j = i; j < end; ++j) {
            plain = plain && (k_[j].skip() || k_[j].kind == CodeToken::kString || (k_[j].kind == CodeToken::kWord && digit_first(word(j))) || is(j, '.') || is(j, '-'));
            ans = ans || (k_[j].kind == CodeToken::kWord && word(j) == "ans");
        }
        if (plain) return;
        const std::string name = w.empty() ? std::string() : name_at(i, end, true);
        const bool named = !name.empty() && name.size() == k_[end - 1].e - k_[i].s;  // (a variable's name alone, or a function's)
        std::string said;
        if (named) said = "if exist('" + std::string(w) + "','var')," + say(k_[i].line, arg(name)) + "else";
        if (!ans) puts.push_back({k_[i].s, 0, "if exist('ans','var'),blit_a=ans;clear ans;end;"});
        said += "if exist('ans','var')," + say(k_[i].line, arg("ans"));
        if (!ans) said += "elseif exist('blit_a','var'),ans=blit_a;";
        after(end, said + "end;");
    }

    static constexpr size_t kNone = ~size_t{0};
    std::string_view t_;
    bool octave_;
    std::vector<Tok> k_;
    bool ended_ = false;
    std::vector<Block> blocks_;
    size_t loop_ = kNone;  // where the outermost loop is in blocks_
    u64 loop_at_ = 0;
    u32 here_ = ~0u;       // the last line `here` was put on
    bool first_ = false;   // (a loop's first call: the one made again once in a thousand)
    std::vector<std::string> counted_;
    std::vector<u64> returns_;
};

// What is a name in the copy only: mfilename says the file's.
void own_name(const Walk& w, const std::string& path, std::vector<Put>* puts) {
    const std::vector<Tok>& k = w.tokens();
    const std::string full = path.ends_with(".m") ? path.substr(0, path.size() - 2) : path, name = full.substr(full.rfind('/') + 1);
    for (size_t i = 0; i + 1 < k.size(); ++i) {
        if (k[i].kind != CodeToken::kWord || w.word(i) != "mfilename") continue;
        std::string said = name;
        size_t end = i + 1;
        if (i + 3 < k.size() && w.word(i + 1) == "(" && k[i + 2].kind == CodeToken::kString && w.word(i + 3) == ")") {
            const std::string_view what = w.word(i + 2).substr(1, w.word(i + 2).size() - 2);
            said = what == "fullpath" ? full : what == "fullpathext" ? path : what == "class" ? std::string() : name;
            end = i + 4;
        }
        puts->push_back({k[i].s, k[end - 1].e - k[i].s, matlab_quote(said)});
    }
}

std::string trimmed(std::string_view s) {
    const size_t a = s.find_first_not_of(" \t\r\n;"), b = s.find_last_not_of(" \t\r\n;");
    return a == std::string_view::npos ? std::string() : std::string(s.substr(a, b - a + 1));
}

// At most `most` characters, the last … where there were more.
std::string cut(std::string s, size_t most) {
    size_t n = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        if ((static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) continue;
        if (++n > most) return s.substr(0, i) + "\xE2\x80\xA6";
    }
    return s;
}

std::vector<std::string_view> split(std::string_view s, char at) {
    std::vector<std::string_view> out;
    for (size_t from = 0;;) {
        const size_t to = s.find(at, from);
        out.push_back(s.substr(from, to == std::string_view::npos ? to : to - from));
        if (to == std::string_view::npos) return out;
        from = to + 1;
    }
}

// The number after `word` in a message (0: none), and where the word starts.
u32 number_after(std::string_view s, std::string_view word, size_t* at) {
    *at = s.find(word);
    if (*at == std::string_view::npos) return 0;
    return static_cast<u32>(std::strtoul(std::string(s.substr(*at + word.size(), 10)).c_str(), nullptr, 10));
}

// A message as one line, and the line of the copy it names, if it does:
// MATLAB's "File: x.m Line: 3 Column: 5" before its text, Octave's
// "parse error near line 3 of file x.m" and "... near line 3, column 5".
std::string message_of(std::string_view said, u32* line) {
    std::string out;
    size_t at = 0;
    for (std::string_view l : split(said, '\x1f')) {
        while (!l.empty() && l.back() == ' ') l.remove_suffix(1);
        while (!l.empty() && l.front() == ' ') l.remove_prefix(1);
        if (l.empty() || l.starts_with(">>>") || l == "^") continue;
        if (const u32 n = number_after(l, " Line: ", &at); n && l.find("File: ") != std::string_view::npos) {
            if (!*line) *line = n;
            continue;
        }
        if (const u32 n = number_after(l, " near line ", &at)) {
            if (!*line) *line = n;
            l = l.substr(0, at);
            if (l == "parse error") continue;
        }
        if (l.starts_with("error: ")) l.remove_prefix(7);
        out += (out.empty() ? "" : " ") + std::string(l);
    }
    return out.empty() ? std::string(said.substr(0, said.find('\x1f'))) : out;
}

}  // namespace

MatliveFile matlive_read(std::string_view text) {
    Walk w(text, true);
    w.run();
    MatliveFile out{w.script, w.classdef, {}};
    for (Function& f : w.functions)
        if (!f.nested) out.functions.push_back(std::move(f.f));
    return out;
}

const MatliveFunction* matlive_function_at(const MatliveFile& file, u32 line) {
    for (const MatliveFunction& f : file.functions)
        if (line >= f.line && line <= f.last) return &f;
    return nullptr;
}

bool matlive_octave_only(std::string_view text) {
    const std::vector<Tok> k = tokens_of(text, true);
    for (size_t i = 0; i < k.size(); ++i) {
        const std::string_view w = text.substr(k[i].s, k[i].e - k[i].s);
        if ((k[i].kind == CodeToken::kLineComment || k[i].kind == CodeToken::kComment) && w.starts_with('#')) return true;
        if (k[i].depth || (i > 0 && !k[i - 1].skip() && !k[i - 1].ends() && k[i - 1].kind != CodeToken::kSign)) continue;
        if (k[i].kind == CodeToken::kWord && w != "end" && word_in(w, kCloses) && (i == 0 || text[k[i].s - 1] != '.')) return true;
        if (k[i].kind == CodeToken::kWord && word_in(w, " do unwind_protect ") && k[i + 1].ends()) return true;
    }
    for (size_t i = 0; i + 1 < k.size(); ++i)  // (x += 1)
        if (k[i].kind == CodeToken::kSign && std::strchr("+-*/", text[k[i].s]) && k[i + 1].s == k[i].e && text[k[i + 1].s] == '=' && k[i + 1].kind == CodeToken::kSign && !k[i].depth) return true;
    return false;
}

MatlivePlan matlive_plan(std::string_view text, const MatliveAsk& ask) {
    MatlivePlan out;
    Walk w(text, ask.octave);
    w.target = ask.function;
    w.run();
    const std::string example = trimmed(ask.example);
    std::string first;
    if (!ask.function.empty()) {  // (a function of blit's before the file's, which calls the example: it reaches them all)
        const auto it = std::ranges::find_if(w.functions, [&](const Function& f) { return !f.nested && f.f.name == ask.function; });
        const u32 line = it == w.functions.end() ? 0 : it->f.line;
        std::string outs, args;
        const u32 n = w.slot(line, true);
        if (it != w.functions.end())
            for (const std::string& o : it->f.outs) {
                if (o == "varargout") continue;
                const std::string v = "blit_o" + std::to_string(std::ranges::count(outs, ',') + (outs.empty() ? 1 : 2));
                outs += (outs.empty() ? "" : ",") + v;
                args += ",'" + o + "'," + v;
            }
        first = "function " + ask.run_name + "()\nblit_live(-" + std::to_string(line + 1) + ");" + (outs.empty() ? "" : "[" + outs + "]=") + example + ";" +
                (args.empty() ? "" : "blit_live(" + std::to_string(n) + args + ");") + "\n" + (w.ended() ? "end" : "") + "\n";
        out.from = {-1, static_cast<i32>(line), -1};
    }
    out.slots = w.slots;
    own_name(w, ask.path, &w.puts);
    std::ranges::stable_sort(w.puts, {}, [](const Put& p) { return std::pair(p.at, p.del > 0); });  // (what is put before a word, before the word is taken out)
    std::string code;
    u64 at = 0;
    for (const Put& p : w.puts) {
        if (p.at < at) continue;
        code += text.substr(at, p.at - at);
        code += p.text;
        at = p.at + p.del;
    }
    code += text.substr(std::min<u64>(at, text.size()));
    std::vector<std::string_view> lines = split(code, '\n');
    if (!lines.empty() && lines.back().empty()) lines.pop_back();
    // (Octave defines a script's functions as it comes to them: they go
    // first, after a statement that makes the file a script to it.)
    std::vector<bool> later(lines.size(), false);
    const bool sorted = ask.octave && ask.function.empty() && !w.functions.empty();
    if (sorted) {
        first = "1;\n";
        out.from = {-1};
        std::ranges::fill(later, true);
        for (const Function& f : w.functions)
            for (u32 l = f.f.line; l <= f.f.last && l < later.size(); ++l) later[l] = false;
    }
    out.code = std::move(first);
    for (const bool pass : {false, true})
        for (size_t l = 0; l < lines.size(); ++l)
            if (later[l] == pass) {
                out.code += std::string(lines[l]) + "\n";
                out.from.push_back(static_cast<i32>(l));
            }
    // The names it uses: the script's, or the example's.
    std::set<std::string> names;
    auto take = [&](const std::vector<Tok>& k, std::string_view of) {
        for (const Tok& x : k)
            if (x.kind == CodeToken::kWord && !digit_first(of.substr(x.s, x.e - x.s)) && (x.s == 0 || of[x.s - 1] != '.')) names.emplace(of.substr(x.s, x.e - x.s));
    };
    if (ask.function.empty()) take(w.tokens(), text);
    else take(tokens_of(example, ask.octave), example);
    out.names.assign(names.begin(), names.end());
    return out;
}

MatliveValues matlive_values(const MatlivePlan& plan, std::string_view record, bool gone) {
    MatliveValues out;
    struct Row {
        std::vector<std::string> cols;
        size_t last = 0;      // the call the last column's last value is of
        std::string returned;
        u64 passes = 0;       // the most any of its statements had (0: as many as are here)
    };
    std::map<u32, Row> rows;
    bool done = false, any = false;
    u32 here = 0;
    auto source = [&](u32 line) -> u32 {  // (the copy's line, from 1, as the file's, from 0)
        if (line > plan.from.size()) line = static_cast<u32>(plan.from.size());  // (past its end: something is not closed)
        const i32 l = line >= 1 && line <= plan.from.size() ? plan.from[line - 1] : -1;
        return l < 0 ? here : static_cast<u32>(l);
    };
    for (const std::string_view l : split(record, '\n')) {
        if (l == "d") done = true;
        if (l.size() < 3 || l[1] != ' ') continue;
        const std::string_view rest = l.substr(2);
        const std::string number(rest.substr(0, rest.find(' ')));
        const size_t n = std::strtoull(number.c_str(), nullptr, 10);
        const std::string_view said = rest.size() > number.size() ? rest.substr(number.size() + 1) : std::string_view();
        if (l[0] == 'a') {
            here = static_cast<u32>(n ? n - 1 : 0);
            any = true;
        } else if (l[0] == 'v' && n > 0 && n < plan.slots.size()) {
            any = true;
            std::string text;
            for (const std::string_view v : split(said, '\t')) {
                const size_t eq = v.find('=');
                text += (text.empty() ? "" : ", ") + std::string(v.substr(0, eq == std::string_view::npos ? 0 : eq + 1)) + cut(std::string(eq == std::string_view::npos ? v : v.substr(eq + 1)), kValueMost);
            }
            Row& r = rows[plan.slots[n].line];
            if (plan.slots[n].returned) {
                r.returned = text;
            } else if (r.cols.empty() || n <= r.last) {
                r.cols.push_back(text);
                r.last = n;
            } else {
                r.cols.back() += ", " + text;
                r.last = n;
            }
        } else if (l[0] == 'm' && n > 0 && n < plan.slots.size()) {
            u64& p = rows[plan.slots[n].line].passes;
            p = std::max<u64>(p, std::strtoull(std::string(said).c_str(), nullptr, 10));
        } else if (l[0] == 's') {
            out.slow = true;
            out.error_line = source(static_cast<u32>(n));
        } else if (l[0] == 'e') {
            u32 line = static_cast<u32>(n);
            const bool placed = line > 0;
            out.error = message_of(said, &line);
            out.error_line = source(line);
            out.parse = !placed && !any && line > 0;
            if (out.parse && line > plan.from.size()) out.error += " at the end of the file (an end is missing)";
        }
    }
    if (!done && !gone && !out.slow) out.slow = true, out.error_line = here;
    if (out.slow) out.error = "stopped: it had run for a second";
    if (!done && gone) out.slow = false, out.error = "the program ended here", out.error_line = here;
    const bool whole = done && !out.slow;
    for (auto& [line, r] : rows) {
        std::string text;
        const size_t shown = std::min<size_t>(r.cols.size(), kPasses);
        for (size_t i = 0; i < shown; ++i) text += (i ? " \xE2\x94\x82 " : "") + r.cols[i];
        if (r.passes > shown && shown) text += " \xE2\x94\x82 +" + std::to_string(r.passes - shown) + " more";
        else if (shown == kPasses && (!whole || r.cols.size() > shown)) text += " \xE2\x94\x82 \xE2\x80\xA6";
        if (!r.returned.empty()) text += (text.empty() ? "" : " ") + std::string("\xE2\x86\xA6 ") + r.returned;
        if (!text.empty()) out.values[line] = std::move(text);
    }
    return out;
}

}  // namespace blit
