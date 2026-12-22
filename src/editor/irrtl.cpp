// GCC's RTL (ir.hpp's adapter): the dumps -fdump-rtl-PASS writes. A function
// is a chain of instructions, each a list in brackets that starts with its
// own number and those of the ones before and after it, so those numbers are
// names (insn 12), as labels are, which are instructions of the chain too.
// Blocks (bb 4) are defined by the note at their start.
//
// A register is set more than once: its definition is the first place that
// sets it. After register allocation one is written with the number it had
// before, "(reg:SI 6 bp [orig:106 <retval> ] [106])", and is still followed
// by that, as bp holds other values elsewhere. One read before anything sets
// it (an argument's, the stack pointer) comes in with the function, whose
// heading is then its definition.
#include <algorithm>
#include <charconv>
#include <unordered_map>
#include <unordered_set>

#include "ir.hpp"
#include "ircompilers.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

bool digit(char c) { return c >= '0' && c <= '9'; }
bool alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

size_t digits_end(std::string_view s, size_t at) {
    while (at < s.size() && digit(s[at])) ++at;
    return at;
}
size_t spaces_end(std::string_view s, size_t at) {
    while (at < s.size() && (s[at] == ' ' || s[at] == '\t')) ++at;
    return at;
}
// The end of a string that starts at `at`, on its line.
size_t quoted_end(std::string_view s, size_t at) {
    for (++at; at < s.size() && s[at] != '\n'; ++at) {
        if (s[at] == '\\' && at + 1 < s.size() && s[at + 1] != '\n') ++at;
        else if (s[at] == '"') return at + 1;
    }
    return at;
}
// The end of a bracket that opens at `at`, past what closes it, on its line (`at` + 1: nothing does).
size_t bracket_end(std::string_view s, size_t at) {
    const char open = s[at], shut = open == '[' ? ']' : open == '<' ? '>' : open == '{' ? '}' : ')';
    int depth = 0;
    for (size_t i = at; i < s.size() && s[i] != '\n'; ++i) {
        if (s[i] == open) ++depth;
        else if (s[i] == shut && --depth == 0) return i + 1;
    }
    return at + 1;
}

bool chained(std::string_view code) {
    static const std::unordered_set<std::string_view> codes{"insn", "jump_insn", "call_insn", "debug_insn", "code_label", "barrier", "note", "jump_table_data"};
    return codes.contains(code);
}
// The code a list starts with ("reg/v/f:DI" is reg), after its bracket.
std::string_view code_at(std::string_view s, size_t at) {
    size_t i = at;
    while (i < s.size() && (alpha(s[i]) || digit(s[i]))) ++i;
    return s.substr(at, i - at);
}
// The end of the code's flags and mode, "/v/f:DI".
size_t flags_end(std::string_view s, size_t at) {
    while (at < s.size() && (alpha(s[at]) || digit(s[at]) || s[at] == '/' || s[at] == ':')) ++at;
    return at;
}
// Whether an instruction starts at a line's start.
bool insn_at(std::string_view s, size_t at) { return at < s.size() && s[at] == '(' && chained(code_at(s, at + 1)); }

// An instruction's place, "sum.cpp":7:5 discrim 1: its end if one starts at
// `at` (`at`: none does), and its file and line.
size_t place_end(std::string_view s, size_t at, std::string_view* file = nullptr, u32* line = nullptr) {
    if (at >= s.size() || s[at] != '"') return at;
    const size_t q = quoted_end(s, at);
    if (q >= s.size() || s[q] != ':' || q + 1 >= s.size() || !digit(s[q + 1])) return at;
    size_t end = digits_end(s, q + 1);
    if (file) *file = s.substr(at + 1, q - at - 2);
    if (line) std::from_chars(s.data() + q + 1, s.data() + end, *line);
    if (end + 1 < s.size() && s[end] == ':' && digit(s[end + 1])) end = digits_end(s, end + 1);
    if (constexpr std::string_view kDiscrim = " discrim "; s.substr(end).starts_with(kDiscrim)) end = digits_end(s, end + kDiscrim.size());
    return end;
}

// ";; Function total (_Z5totalPK5Pointi, funcdef_no=2, ...)": its name, and the assembler's, which calls have.
bool heading(std::string_view l, std::string_view* name, std::string_view* symbol) {
    constexpr std::string_view kFunction = ";; Function ";
    if (!l.starts_with(kFunction)) return false;
    const size_t more = l.find(", funcdef_no=");
    if (more == std::string_view::npos) return false;
    const size_t open = l.rfind(" (", more);
    if (open == std::string_view::npos || open <= kFunction.size() || open + 2 >= more) return false;
    *name = l.substr(kFunction.size(), open - kFunction.size());
    *symbol = l.substr(open + 2, more - open - 2);
    return true;
}

// The chain's numbers after an instruction's code: its own, those before and after it, and its block.
struct Link {
    size_t at[4] = {}, len[4] = {};
    size_t end = 0;
    u32 count = 0;
};
Link link_at(std::string_view s, size_t at, std::string_view code) {
    Link k;
    k.end = at;
    size_t starts[5], ends[5];
    u32 n = 0;
    for (size_t i = spaces_end(s, at); n < 5 && i < s.size() && digit(s[i]); i = spaces_end(s, i)) {
        const size_t end = digits_end(s, i);
        if (end < s.size() && alpha(s[end])) break;  // (0x7f11a980c068: what a note is of)
        starts[n] = i;
        k.end = ends[n++] = i = end;
        if (n == 4 && code != "code_label") break;
    }
    // (A label's last number is its own as a label, .L5, whether or not its block is written.)
    if (code == "code_label" && n > 3) k.end = starts[--n];
    for (k.count = std::min(n, 4u); n-- > 0;)
        if (n < 4) k.at[n] = starts[n], k.len[n] = ends[n] - starts[n];
    return k;
}

// ---------------------------------------------------------------- read

class RtlReader {
public:
    RtlReader(std::string_view text, IrReader& out) : t_(text), out_(out) {}

    void read() {
        size_t written = 0;  // (the last row with something in it)
        while (i_ < t_.size()) {
            const size_t nl = std::min(t_.find('\n', i_), t_.size());
            const std::string_view l = t_.substr(i_, nl - i_);
            if (insn_at(t_, i_)) {
                const size_t from = row_;
                const std::string_view code = code_at(t_, i_ + 1);
                if (starts_block()) {
                    block_end(written);
                    block_ = row_;
                    // (It starts at its label, if it has one; what a barrier is after goes nowhere below.)
                    out_.block({}, block_name(), label_at_ != ~size_t{0} ? label_at_ : i_, !barrier_);
                    if (!label_.empty()) out_.also(label_);
                    label_ = {}, label_at_ = ~size_t{0}, barrier_ = false;
                } else if (code == "code_label") {
                    block_end(written);  // (the next block's, which its note follows)
                    const Link k = link_at(t_, flags_end(t_, i_ + 1 + code.size()), code);
                    label_ = k.count ? t_.substr(k.at[0], k.len[0]) : std::string_view();
                    label_at_ = i_;
                } else if (code == "barrier") {
                    barrier_ = true;
                }
                insn();
                out_.fold(from, row_);
                written = row_;
                // (What is left of its last line.)
                i_ = std::min(t_.find('\n', i_), t_.size()) + 1;
                ++row_;
                continue;
            }
            std::string_view name, symbol;
            if (heading(l, &name, &symbol)) {
                function_end(written, i_);
                in_ = true;
                name_ = name, name_at_ = i_ + static_cast<size_t>(name.data() - l.data());
                head_ = i_, head_row_ = row_;
                const size_t s = i_ + static_cast<size_t>(symbol.data() - l.data());
                out_.ink(i_, name_at_, IrInk::kComment);
                out_.ink(name_at_, name_at_ + name.size(), IrInk::kFunction);
                out_.ink(s, s + symbol.size(), IrInk::kFunction);
                out_.ink(s + symbol.size(), nl, IrInk::kComment);
                out_.define(symbol, s, symbol.size());
                out_.function(symbol, i_, s);
                label_ = {}, label_at_ = ~size_t{0}, barrier_ = false;
                out_.open();
            } else {
                out_.ink(i_, nl, IrInk::kComment);
                if (in_) block_words(l);
            }
            if (!trim(l).empty()) written = row_;
            i_ = nl + 1;
            ++row_;
        }
        function_end(written, t_.size());
    }

private:
    // How a register is written in what is being read.
    enum class Way : u8 { kRead, kSet, kClobber, kNote };
    struct List {
        std::string_view code;
        u32 lists = 0;  // those in it so far
        Way way = Way::kRead;
        bool insn = false;
    };
    struct Reg {
        std::string key;
        size_t at, len;
        Way way;
        bool hard;    // one of the machine's own
        size_t insn;  // the instruction it is in, by its row
    };

    bool starts_block() const {
        const std::string_view l = t_.substr(i_, t_.find('\n', i_) - i_);
        return l.starts_with("(note") && l.find(" [bb ") != std::string_view::npos;
    }
    std::string_view block_name() const {  // ("bb 4", from its note)
        const size_t at = t_.find("[bb ", i_) + 1;
        return t_.substr(at, digits_end(t_, at + 3) - at);
    }
    void block_end(size_t last) {
        if (block_ != ~size_t{0}) out_.fold(block_, last);
        block_ = ~size_t{0};
    }

    // The registers' definitions, known once all of the function is read.
    void function_end(size_t last, size_t end) {
        block_end(last);
        if (!in_) return;
        struct Seen {
            size_t set = ~size_t{0}, clobber = ~size_t{0};
            size_t insn = ~size_t{0};  // the first it is in
            bool read_first = false, hard = false;
        };
        std::unordered_map<std::string_view, Seen> seen;
        for (size_t k = 0; k < regs_.size(); ++k) {
            Seen& s = seen[regs_[k].key];
            const bool first = s.insn == ~size_t{0};
            if (first) s.insn = regs_[k].insn, s.hard = regs_[k].hard;
            // (sp = sp - 24, the first there is of it: read, then set.)
            if (first ? regs_[k].way == Way::kNote || regs_[k].way == Way::kRead : regs_[k].insn == s.insn && regs_[k].way == Way::kRead) s.read_first = true;
            if (regs_[k].way == Way::kSet && s.set == ~size_t{0}) s.set = k;
            if (regs_[k].way == Way::kClobber && s.clobber == ~size_t{0}) s.clobber = k;
        }
        auto comes_in = [](const Seen& s) { return s.read_first && (s.hard || s.set == ~size_t{0}); };
        for (size_t k = 0; k < regs_.size(); ++k) {
            const Reg& r = regs_[k];
            const Seen& s = seen[r.key];
            if (!comes_in(s) && k == (s.set != ~size_t{0} ? s.set : s.clobber)) out_.define(r.key, r.at, r.len);
            else out_.use(r.key, r.at, r.len);
        }
        for (const auto& [key, s] : seen)
            if (comes_in(s)) out_.define_unwritten(key, head_);
        regs_.clear();
        out_.close();
        out_.fold(head_row_, last);
        out_.symbol(name_, 12, head_, end, name_at_);
        out_.function_end(end);
        in_ = false;
    }

    void name(std::string_view kind, size_t at, size_t len, bool def, IrInk ink) {
        const std::string key = std::string(kind) + " " + std::string(t_.substr(at, len));
        if (ink != IrInk::kPlain) out_.ink(at, at + len, ink);
        if (def) out_.define(key, at, len);
        else out_.use(key, at, len);
    }

    // The blocks a comment about them names: ";; basic block 4, loop depth 1",
    // ";;  prev block 2, next block 5", ";;  pred:   3 [89.0%]". (0 and 1 are
    // the function's way in and out, which are nowhere.)
    void block_words(std::string_view l) {
        if (!l.starts_with(";;")) return;
        auto block = [&](size_t at) {
            const size_t end = digits_end(l, at);
            if (end > at && l.substr(at, end - at) != "0" && l.substr(at, end - at) != "1") name("bb", i_ + at, end - at, false, IrInk::kPlain);
        };
        size_t at = spaces_end(l, 2);
        for (const std::string_view before : {"basic block ", "prev block "})
            if (l.substr(at).starts_with(before)) block(at + before.size());
        constexpr std::string_view kNext = ", next block ";
        if (const size_t next = l.find(kNext); next != std::string_view::npos) block(next + kNext.size());
        // (Those after the first are on lines of their own.)
        if (l.substr(at).starts_with("pred:") || l.substr(at).starts_with("succ:")) at = spaces_end(l, at + 5);
        if (l.substr(digits_end(l, at)).starts_with(" [")) block(at);
    }

    // The numbers an instruction starts with.
    void link(std::string_view code) {
        const Link k = link_at(t_, i_, code);
        for (u32 n = 0; n < k.count; ++n) {
            if (n < 3 && t_.substr(k.at[n], k.len[n]) == "0") out_.ink(k.at[n], k.at[n] + k.len[n], IrInk::kNumber);  // (the chain's end)
            else if (n < 3) name("insn", k.at[n], k.len[n], n == 0, IrInk::kLabel);
            else name("bb", k.at[n], k.len[n], false, IrInk::kNumber);
        }
        i_ = k.end;
    }

    // A register, from after its code: "105 [ p ]", "5 di", "6 bp [orig:106 <retval> ] [106]", "9 st(1)", "0 ax+4".
    void reg(Way way) {
        i_ = spaces_end(t_, i_);
        const size_t at = i_, num = digits_end(t_, i_);
        if (num == at) return;
        std::string key = "reg " + std::string(t_.substr(at, num - at));
        i_ = num;
        const size_t from = spaces_end(t_, num);
        const bool hard = from > num && from < t_.size() && t_[from] != '[' && t_[from] != ')' && t_[from] != '\n';
        if (hard) {
            size_t to = from, plain = 0;
            for (int depth = 0; to < t_.size() && t_[to] != ' ' && t_[to] != '\n'; ++to) {
                if (t_[to] == '(') ++depth;
                else if (t_[to] == ')' && --depth < 0) break;
                else if (t_[to] == '+' && !plain) plain = to;  // (a part of a value in more than one)
            }
            key = std::string(t_.substr(from, (plain ? plain : to) - from));
            i_ = to;
        }
        const size_t len = i_ - at;
        out_.ink(at, i_, hard ? IrInk::kGlobal : IrInk::kValue);
        // What it was before allocation: its number is in the last bracket.
        for (size_t b; (b = spaces_end(t_, i_)) < t_.size() && t_[b] == '[';) {
            i_ = bracket_end(t_, b);
            out_.ink(b, i_, IrInk::kComment);
            if (const std::string_view in = t_.substr(b + 1, i_ - b - 1); hard && in.size() > 1 && digits_end(in, 0) == in.size() - 1) key = "reg " + std::string(in.substr(0, in.size() - 1));
        }
        if (in_) regs_.push_back({key, at, len, way, hard, insn_row_});
        else out_.use(key, at, len);
    }

    // An instruction, from its bracket to past the one that closes it (or to the next, where nothing does).
    void insn() {
        std::vector<List> open;
        insn_row_ = row_;
        while (i_ < t_.size()) {
            const char c = t_[i_];
            const size_t from = i_;
            if (c == '\n') {
                // (Cut short: the next one, a function's heading or an empty line.)
                if (insn_at(t_, i_ + 1) || t_.substr(i_ + 1).starts_with(";;") || t_.substr(i_ + 1).starts_with("\n")) return;
                ++row_, ++i_;
            } else if (c == '(') {
                const std::string_view code = code_at(t_, ++i_);
                List in;
                in.code = code;
                in.insn = chained(code);
                if (!open.empty()) {
                    List& up = open.back();
                    const bool first = up.lists++ == 0;
                    if (up.way == Way::kNote || (up.insn && !first && up.code != "sequence")) in.way = Way::kNote;  // (after an instruction's pattern: notes)
                    else if (first && up.code == "set") in.way = Way::kSet;
                    else if (first && up.code == "clobber") in.way = Way::kClobber;
                    // (What is set is a part of it, or each of several.)
                    else if (up.way != Way::kRead && ((first && (up.code == "subreg" || up.code == "strict_low_part" || up.code == "zero_extract" || up.code == "sign_extract" || up.code == "expr_list")) || up.code == "parallel" || up.code == "concat" || up.code == "concatn")) in.way = up.way;
                }
                if (code.empty()) {
                    open.push_back(in);
                    continue;
                }
                i_ += code.size();
                out_.ink(from + 1, i_, in.insn ? IrInk::kFunction : IrInk::kKeyword);
                const size_t mode = i_;
                i_ = flags_end(t_, i_);
                out_.ink(mode, i_, IrInk::kType);
                open.push_back(in);
                if (in.insn) {
                    link(code);
                } else if (code == "reg") {
                    if (open.size() > 2 && open[open.size() - 2].code == "mem" && open[open.size() - 3].code == "call") out_.call({}, i_);
                    reg(in.way);
                } else if (code == "symbol_ref") {
                    symbol(std::ranges::contains(open, std::string_view("call"), &List::code));
                } else if (code == "label_ref" || code == "insn_list") {
                    i_ = spaces_end(t_, i_);
                    // (Where a jump goes, or a table of them; not what a note says of one.)
                    if (code == "label_ref" && in.way != Way::kNote && (open.front().code == "jump_insn" || open.front().code == "jump_table_data")) out_.way(t_.substr(i_, digits_end(t_, i_) - i_));
                    if (const size_t end = digits_end(t_, i_); end > i_) name("insn", i_, end - i_, false, IrInk::kLabel), i_ = end;
                }
            } else if (c == ')') {
                ++i_;
                if (!open.empty()) open.pop_back();
                if (open.empty()) return;
            } else if (c == '"') {
                if (const size_t end = place_end(t_, i_); end > i_ && !open.empty() && open.back().insn) i_ = end, out_.ink(from, i_, IrInk::kComment);
                else i_ = quoted_end(t_, i_), out_.ink(from, i_, IrInk::kString);
            } else if (c == '[') {
                // Several in a row ("(parallel [", a list or a new line after it), or what is said of the thing before it.
                const size_t in = spaces_end(t_, i_ + 1);
                if (t_.substr(i_).starts_with("[bb ") && !open.empty() && open.back().code == "note") {
                    const size_t end = digits_end(t_, i_ + 4);
                    if (end > i_ + 4) out_.ink(i_ + 1, end, IrInk::kLabel), out_.define("bb " + std::string(t_.substr(i_ + 4, end - i_ - 4)), i_ + 1, end - i_ - 1);
                    i_ = end;
                } else if (in >= t_.size() || t_[in] == '\n' || t_[in] == '\r' || t_[in] == '(') {
                    ++i_;
                } else {
                    i_ = bracket_end(t_, i_);
                    out_.ink(from, i_, IrInk::kComment);
                }
            } else if (c == '<' || c == '{') {  // (<var_decl 0x7f5178bde1c8 calls>, {*movsi_internal})
                i_ = bracket_end(t_, i_);
                out_.ink(from, i_, c == '<' ? IrInk::kComment : IrInk::kFunction);
            } else if (c == '-' && t_.substr(i_).starts_with("-> ")) {  // (where a jump goes)
                i_ += 3;
                if (const size_t end = digits_end(t_, i_); end > i_) name("insn", i_, end - i_, false, IrInk::kLabel), i_ = end;
            } else if (digit(c) || (c == '-' && i_ + 1 < t_.size() && digit(t_[i_ + 1]))) {
                ++i_;
                while (i_ < t_.size() && (digit(t_[i_]) || alpha(t_[i_]) || t_[i_] == '.')) ++i_;
                out_.ink(from, i_, IrInk::kNumber);
            } else if (alpha(c)) {
                while (i_ < t_.size() && (alpha(t_[i_]) || digit(t_[i_]) || t_[i_] == '.')) ++i_;
                out_.ink(from, i_, IrInk::kConstant);  // (NOTE_INSN_BASIC_BLOCK, UNSPECV_ALIGN)
            } else {
                ++i_;
            }
        }
    }

    // ("printf"), after a symbol_ref: * before a name says it is the assembler's as it is.
    void symbol(bool called) {
        const size_t q = spaces_end(t_, i_);
        if (!t_.substr(q).starts_with("(\"")) return;
        const size_t end = quoted_end(t_, q + 1);
        size_t from = q + 2;
        if (from < end && t_[from] == '*') ++from;
        if (end < from + 2 || t_[end - 1] != '"') return;
        out_.ink(from, end - 1, IrInk::kFunction);
        out_.use(t_.substr(from, end - 1 - from), from, end - 1 - from);
        if (called) out_.call(t_.substr(from, end - 1 - from), from);
        i_ = end;
        if (i_ < t_.size() && t_[i_] == ')') ++i_;
    }

    std::string_view t_;
    IrReader& out_;
    size_t i_ = 0, row_ = 0, insn_row_ = 0;
    bool in_ = false;            // in a function: its name, heading and the block being read
    std::string_view name_;
    size_t name_at_ = 0, head_ = 0, head_row_ = 0, block_ = ~size_t{0};
    std::string_view label_;     // the label before the next block's note, its number; where it is
    size_t label_at_ = ~size_t{0};
    bool barrier_ = false;       // nothing goes on past what was read last
    std::vector<Reg> regs_;      // its registers, wherever they are written
};

void rtl_read(std::string_view text, IrReader& out) { RtlReader(text, out).read(); }

// ---------------------------------------------------------------- GCC's output beside the file

// The functions and their instructions, each of its place's line. What the
// pass said of its work, and the debugger's own instructions, are left out
// unless asked for; the chain is then joined where one was.
IrShown rtl_show(std::string_view text, std::string_view source, bool debug) {
    struct Insn {
        size_t from, to;  // its lines, to past the last
        u32 line;                // of the file compiled (0: of none, or a header's)
        bool heading, dropped;
        LinePlaces::Place place = {};
    };
    std::vector<Insn> all;
    struct Joined {
        std::string_view before, after;
    };
    std::unordered_map<std::string_view, Joined> gone;  // (this function's)
    IrShown v;
    auto put = [&](std::string_view lines, u32 of, LinePlaces::Place place = {}) {
        if (lines.ends_with('\n')) lines.remove_suffix(1);
        for (size_t at = 0; at <= lines.size();) {
            const size_t nl = std::min(lines.find('\n', at), lines.size());
            std::string_view l = lines.substr(at, nl - at);
            if (l.ends_with('\r')) l.remove_suffix(1);
            v.text += l;
            v.text += '\n';
            v.line.push_back(of);
            v.places.add(place.file, place.line);  // (no word of the call it was inlined at)
            v.places.line_done();
            at = nl + 1;
        }
    };
    auto joined = [&](std::string_view uid, bool back) {
        for (size_t hops = 0; hops <= gone.size(); ++hops) {
            const auto g = gone.find(uid);
            if (g == gone.end()) break;
            uid = back ? g->second.before : g->second.after;
        }
        return uid;
    };
    auto flush = [&] {
        for (const Insn& n : all) {
            if (n.dropped) continue;
            const std::string_view s = text.substr(n.from, n.to - n.from);
            const std::string_view code = n.heading ? std::string_view() : code_at(s, 1);
            const Link k = code.empty() ? Link{} : link_at(s, flags_end(s, 1), code);
            if (gone.empty() || k.count < 3) {
                put(s, n.line, n.place);
                continue;
            }
            std::string cut(s.substr(0, k.at[1]));
            cut += joined(s.substr(k.at[1], k.len[1]), true);
            cut += ' ';
            cut += joined(s.substr(k.at[2], k.len[2]), false);
            cut += s.substr(k.at[2] + k.len[2]);
            put(cut, n.line, n.place);
        }
        all.clear();
        gone.clear();
    };
    for (size_t at = 0; at < text.size();) {
        size_t nl = std::min(text.find('\n', at), text.size());
        const std::string_view l = text.substr(at, nl - at);
        std::string_view name, symbol;
        if (heading(l, &name, &symbol)) {
            flush();
            if (!debug && !v.text.empty()) put("", 0);
            all.push_back({at, std::min(nl + 1, text.size()), 0, true, false});
            if (!debug) put(l, 0), put("", 0), all.back().dropped = true;
            at = nl + 1;
            continue;
        }
        if (!insn_at(text, at)) {
            if (debug) all.push_back({at, std::min(nl + 1, text.size()), 0, true, false});
            at = nl + 1;
            continue;
        }
        // An instruction, to the line that closes it, and its place on the way.
        const size_t from = at;
        u32 line = 0;
        LinePlaces::Place place;
        int depth = 0;
        size_t i = at;
        for (; i < text.size(); ++i) {
            const char c = text[i];
            if (c == '(') {
                ++depth;
            } else if (c == ')') {
                if (--depth == 0) break;
            } else if (c == '"') {
                std::string_view file;
                u32 of = 0;
                const size_t end = place_end(text, i, &file, &of);
                if (end > i && depth == 1) {
                    place = {v.places.file(file), of};
                    if (same_source(file, source)) line = of;
                }
                i = std::max(end, quoted_end(text, i)) - 1;
            } else if ((c == '[' && i + 1 < text.size() && text[i + 1] != '\n' && text[i + 1] != '(') || c == '<') {
                i = bracket_end(text, i) - 1;  // (C++ names, and their brackets)
            } else if (c == '\n' && (insn_at(text, i + 1) || text.substr(i + 1).starts_with(";;"))) {
                break;  // (cut short)
            }
        }
        nl = std::min(text.find('\n', std::min(i, text.size())), text.size());
        at = nl + 1;
        const bool drop = !debug && code_at(text, from + 1) == "debug_insn";
        if (drop) {
            const std::string_view s = text.substr(from, nl - from);
            if (const Link k = link_at(s, flags_end(s, 1), "debug_insn"); k.count >= 3) gone[s.substr(k.at[0], k.len[0])] = {s.substr(k.at[1], k.len[1]), s.substr(k.at[2], k.len[2])};
        }
        all.push_back({from, std::min(at, text.size()), line, false, drop, place});
    }
    flush();
    while (!v.text.empty() && v.text.back() == '\n') {
        v.text.pop_back();
        if (!v.text.empty() && v.text.back() == '\n') v.line.pop_back(), v.places.ends.pop_back();
    }
    return v;
}

std::vector<std::string> rtl_command(std::vector<std::string> command, size_t form) {
    // (-fdump-noaddr: no addresses of GCC's own, which differ each time.)
    const std::vector<std::string> with{"-S", std::string("-fdump-rtl-") + (form == 1 ? "final" : "expand") + "=stdout", "-fdump-noaddr", "-o", "/dev/null"};
    command.insert(command.begin() + 1, with.begin(), with.end());
    return command;
}

}  // namespace

BLIT_IR(rtl, 300, {
    .lang = "gcc-rtl",
    .name = "GCC RTL",
    .forms = {"GCC RTL", "GCC RTL, final"},
    .last_form = 1,
    .maker = "gcc",
    // sum.cpp.274r.expand, sum.cpp.370r.final (a dump's own name), or NAME.rtl.
    .is_file = [](std::string_view name) { return name.ends_with(".rtl") || gcc_dump_file(name, 'r'); },
    .read = rtl_read,
    .show = rtl_show,
    .makes = is_gcc,
    .compilers = gcc_compilers,
    .command = rtl_command,
})

}  // namespace blit
