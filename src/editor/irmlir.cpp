// MLIR (ir.hpp's adapter): a .mlir file, or what a compiler built on it
// prints (Clang's ClangIR). Its operations are each dialect's own, and most
// print themselves as they like, so none is known here: an operation is
// told by where it starts, a region by what its brace holds, and a name by
// its sigil: % a value, ^ a block, @ a symbol, # and ! an alias.
//
// Where a value is defined: what stands before an operation's =, a block's
// arguments, and those an operation gives its regions (a loop's counter, a
// function's parameters), which are the names before an = or in the
// brackets after its symbol, and any other that nothing around defines.
// Whether something does is known only once all is read, so names are
// gathered first, and told to the IrReader after.
#include <algorithm>
#include <charconv>
#include <unordered_map>
#include <unordered_set>

#include "ir.hpp"
#include "ircompilers.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = ~size_t{0};
constexpr u32 kNo = ~0u;

bool digit(char c) { return c >= '0' && c <= '9'; }
bool alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool word_char(char c) { return alpha(c) || digit(c) || c == '$' || c == '.'; }
bool space(char c) { return c == ' ' || c == '\t' || c == '\r'; }
std::string_view trim(std::string_view s) { return str_trim(s, " \t\r"); }

size_t spaces_end(std::string_view s, size_t at) {
    while (at < s.size() && space(s[at])) ++at;
    return at;
}
size_t word_end(std::string_view s, size_t at) {
    while (at < s.size() && word_char(s[at])) ++at;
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
// The end of the name after a sigil at `at` (at + 1: there is none).
size_t sigil_end(std::string_view s, size_t at) {
    size_t i = at + 1;
    if (i < s.size() && s[at] == '@' && s[i] == '"') return quoted_end(s, i);
    if (i < s.size() && digit(s[i]) && s[at] != '@') {  // (%7: a number, and nothing more)
        while (i < s.size() && digit(s[i])) ++i;
        return i;
    }
    while (i < s.size() && (word_char(s[i]) || (s[i] == '-' && s[at] != '#' && s[at] != '!' && i + 1 < s.size() && s[i + 1] != '>'))) ++i;
    return i;
}
// The end of a place, loc(...), that starts at `at`, on its line (`at`: none does).
size_t place_end(std::string_view s, size_t at) {
    if (!s.substr(at).starts_with("loc(")) return at;
    int depth = 0;
    for (size_t i = at + 3; i < s.size() && s[i] != '\n'; ++i) {
        if (s[i] == '"') i = quoted_end(s, i) - 1;
        else if (s[i] == '(') ++depth;
        else if (s[i] == ')' && --depth == 0) return i + 1;
    }
    return at;
}
// A symbol without the quotes it does not need: @"f" is @f.
std::string symbol_key(std::string_view name) {
    if (name.size() < 4 || name[1] != '"' || !name.ends_with('"')) return std::string(name);
    const std::string_view in = name.substr(2, name.size() - 3);
    if (!alpha(in[0]) || !std::ranges::all_of(in, word_char)) return std::string(name);
    return "@" + std::string(in);
}

// Whether the brace at `at` opens a region (a list of operations), not a
// dictionary of attributes or a type's fields: by the first thing in it.
bool opens_region(std::string_view s, size_t at) {
    bool line = false;
    size_t i = at + 1;
    for (; i < s.size(); ++i) {
        if (s[i] == '\n') line = true;
        else if (s.substr(i).starts_with("//")) i = std::min(s.find('\n', i), s.size()) - 1;
        else if (!space(s[i])) break;
    }
    if (i >= s.size() || s[i] == '}') return line;
    if (s[i] == '^' || s[i] == '%') return true;
    if (s[i] == '"') {
        i = spaces_end(s, quoted_end(s, i));
        return i < s.size() && s[i] == '(';
    }
    if (!alpha(s[i])) return false;
    const size_t word = word_end(s, i), next = spaces_end(s, word);
    if (next >= s.size()) return line;
    if (s[next] == '=') return s.substr(next).starts_with("==");
    if (s[next] == ',' || s[word] == ':') return false;
    return s[next] != '}' || line;
}

bool type_word(std::string_view w) {
    static const std::unordered_set<std::string_view> words{"index", "none", "memref", "tensor", "vector", "tuple", "complex", "bf16", "tf32"};
    if (words.contains(w)) return true;
    const size_t bits = w.starts_with("si") || w.starts_with("ui") ? 2 : w.starts_with('i') || w.starts_with('f') ? 1 : 0;
    return bits && w.size() > bits && digit(w[bits]) && std::ranges::all_of(w.substr(bits), [](char c) { return digit(c) || (c >= 'A' && c <= 'Z'); });
}

// ---------------------------------------------------------------- read

class MlirReader {
public:
    MlirReader(std::string_view text, IrReader& out) : t_(text), out_(out) {}

    void read() {
        chunk();
        while (i_ < t_.size()) step();
        while (frames_.size() > 1) close_frame(t_.size(), true);
        end_op();
        aliases_end(row_ + 1);
        resolve();
        tell();
        tell_functions();
    }

private:
    // A name where it is written. What it is of is `in`'s, once resolved.
    enum class Sort : u8 {
        kUse,
        kDef,
        kDefUnlessAround,  // unless something around it defines it
        kDefUnlessHere,    // unless something in the same scope does
    };
    struct Mark {
        size_t at, len;
        std::string key;
        u32 scope;
        Sort sort = Sort::kUse;
        bool strong = false;   // (in an operation's heading: defined there if it has a region)
        u32 after = kNo;       // the mark before it, of @a::@b
        u32 inside = kNo;      // a symbol's definition: the scope of its operation, if it has a region
        bool def = false;      // resolved:
        u32 in = kNo;          // whose the name is (kNo: nothing defines it)
        bool said = false;     // in a comment
        u32 found = kNo;       // its definition's mark
    };
    // Names are known in a scope and those in it: a region's, or an
    // operation's that has regions (what its heading defines).
    struct Scope {
        u32 parent = kNo;
        bool region = false;
        size_t first = kNone;  // a region's first operation
        std::unordered_map<std::string, u32> defs{};     // by their marks
        std::unordered_map<std::string, u32> members{};  // an operation's regions' symbols, for @a::@b
    };
    struct Op {
        bool on = false;
        size_t at = 0, indent = 0, end = 0;
        size_t closed = kNone;     // where its last region ended
        size_t marks = 0;          // the first of its names
        u32 scope = kNo;           // once it has a region
        u32 symbol = kNo;          // the mark of its symbol, if that can be its own name
        bool results = false, function = false, alias = false;
    };
    // A bracket or a region that is open.
    struct Frame {
        char kind;                 // the bracket; 'r': a region
        size_t row = 0, marks = 0;
        bool params = false;       // a function's parameters are in it
        // A region's:
        u32 scope = kNo;
        bool container = false;    // it holds symbols, not a function's code
        bool label = false;        // a block's label is being read
        size_t block = kNone;      // the row of the block being read
        Op op{};                   // the operation being read
    };

    Frame& region() {
        size_t k = frames_.size() - 1;
        while (frames_[k].kind != 'r') --k;
        return frames_[k];
    }
    bool at_region() const { return frames_.back().kind == 'r'; }

    // What "// -----" parts are read as files of their own.
    void chunk() {
        scopes_.push_back({.parent = kNo, .region = true});
        frames_.push_back({.kind = 'r', .scope = static_cast<u32>(scopes_.size() - 1), .container = true});
        fresh_ = true;
    }

    u32 mark(size_t at, size_t len, std::string key, Sort sort) {
        Frame& r = region();
        marks_.push_back({.at = at, .len = len, .key = std::move(key), .scope = r.op.on && r.op.scope != kNo ? r.op.scope : r.scope, .sort = sort});
        return static_cast<u32>(marks_.size() - 1);
    }

    // An operation's end, known at the start of what follows it.
    void end_op() {
        Frame& r = region();
        Op& op = r.op;
        if (op.on && op.symbol != kNo) {
            // (A declaration's parameters, where they have names.)
            if (op.function && r.container && op.scope == kNo && std::any_of(marks_.begin() + static_cast<std::ptrdiff_t>(op.marks), marks_.end(), [](const Mark& p) { return p.strong; })) {
                for (size_t k = op.marks; k < marks_.size(); ++k)
                    if (marks_[k].strong) marks_[k].scope = static_cast<u32>(scopes_.size()), marks_[k].sort = Sort::kDef;
                scopes_.push_back({.parent = r.scope});
            }
            Mark& m = marks_[op.symbol];
            const bool has_region = op.scope != kNo;
            m.inside = op.scope;
            m.scope = r.scope;
            if (m.sort != Sort::kDef) m.sort = r.container ? (has_region ? Sort::kDef : Sort::kDefUnlessHere) : has_region ? Sort::kDefUnlessAround : Sort::kUse;
            if (r.container || (op.function && has_region)) {
                std::string_view name = t_.substr(m.at, m.len);
                if (name.starts_with('@')) name.remove_prefix(1);
                if (name.size() > 1 && name.starts_with('"')) name = name.substr(1, name.size() - 2);
                // (2: a module, 12: a function, 13: a variable.)
                if (!name.empty()) out_.symbol(name, op.function ? 12 : has_region ? 2 : 13, op.at, op.end, m.at);
                if (!name.empty() && op.function && has_region) functions_.push_back({name, op.at, op.end, m.at, op.scope});
            }
        }
        op = Op{};
    }

    void begin_op() {
        end_op();
        Frame& r = region();
        fresh_ = false;
        r.op = {.on = true, .at = i_, .indent = spaces_end(t_, line_at_) - line_at_, .end = i_, .marks = marks_.size()};
        if (scopes_[r.scope].first == kNone) scopes_[r.scope].first = i_;
        // "%a, %b:2 = ", or an alias's "#map = ", "!point = ".
        const char c = t_[i_];
        size_t i = i_;
        std::vector<std::pair<size_t, size_t>> names;
        while (i < t_.size() && t_[i] == c && (c == '%' || c == '#' || c == '!')) {
            const size_t end = sigil_end(t_, i);
            names.emplace_back(i, end);
            i = spaces_end(t_, end);
            if (c != '%') break;
            if (i < t_.size() && t_[i] == ':') i = spaces_end(t_, word_end(t_, i + 1));
            if (i >= t_.size() || t_[i] != ',') break;
            i = spaces_end(t_, i + 1);
        }
        if (!names.empty() && i < t_.size() && t_[i] == '=' && !t_.substr(i).starts_with("==")) {
            const bool alias = c != '%';
            for (const auto& [from, end] : names) {
                out_.ink(from, end, alias ? (c == '!' ? IrInk::kType : IrInk::kAttribute) : IrInk::kValue);
                if (end > from + 1) mark(from, end - from, std::string(t_.substr(from, end - from)), Sort::kDef);
            }
            r.op.results = !alias;
            r.op.alias = alias;
            i_ = spaces_end(t_, i + 1);
        }
        if (!r.op.alias) aliases_end(row_);
        else if (aliases_ == kNone) aliases_ = row_;
        r.op.marks = marks_.size();
        last_ = '=';
        // Its name: "scf.for", or as every operation can be written, "\"scf.for\"(".
        if (r.op.alias || i_ >= t_.size()) return;
        const size_t end = t_[i_] == '"' ? quoted_end(t_, i_) : alpha(t_[i_]) ? word_end(t_, i_) : i_;
        if (end == i_) return;
        out_.ink(i_, end, IrInk::kKeyword);
        i_ = end;
        last_ = 'a';
    }

    // Many aliases in a row fold, as metadata does.
    void aliases_end(size_t row) {
        if (aliases_ != kNone && row - aliases_ > 3) out_.fold(aliases_, last_row_);
        aliases_ = kNone;
    }

    void open_region() {
        Frame& r = region();
        if (!r.op.on) begin_op();
        Op& op = r.op;
        if (op.scope == kNo) {
            op.scope = static_cast<u32>(scopes_.size());
            scopes_.push_back({.parent = r.scope});
            // What its heading names is its own, and may be defined there.
            for (size_t k = op.marks; k < marks_.size(); ++k) {
                Mark& m = marks_[k];
                if (m.scope != r.scope || k == op.symbol) continue;
                m.scope = op.scope;
                if (m.key[0] == '%' && m.sort == Sort::kUse) m.sort = m.strong ? Sort::kDef : Sort::kDefUnlessAround, values_ = true;
            }
        }
        const bool values = std::exchange(values_, false);
        const bool container = r.container && !op.results && !op.function && !values;
        const u32 scope = static_cast<u32>(scopes_.size());
        scopes_.push_back({.parent = op.scope, .region = true});
        frames_.push_back({.kind = 'r', .row = row_, .scope = scope, .container = container});  // (r and op: gone now)
        fresh_ = true;
        ++i_;
    }

    // What the innermost frame's bracket closes, which is before `end` (`cut`: nothing does, the text ends).
    void close_frame(size_t end, bool cut) {
        const bool was = at_region();
        if (was) {
            end_op();
            const Frame& r = frames_.back();
            if (r.block != kNone) out_.fold(r.block, last_row_);
            if (cut || row_ > r.row + 1) out_.fold(r.row, cut ? last_row_ : row_ - 1);
        }
        frames_.pop_back();
        Op& op = region().op;
        op.end = end;
        if (was) op.closed = end;
        fresh_ = false;
    }

    // A closing bracket: those left open in it are closed too; one that closes nothing is passed.
    void close(char open) {
        size_t k = frames_.size();
        while (k > 1 && frames_[k - 1].kind != open && !(open == '{' && frames_[k - 1].kind == 'r')) {
            if (frames_[k - 1].kind == 'r') return;
            --k;
        }
        if (k <= 1) return;
        const size_t marks = frames_[k - 1].marks;
        while (frames_.size() >= k) close_frame(i_ + 1, false);
        // "(%i, %j) = (...)": defined, in the operation's regions.
        const size_t next = spaces_end(t_, i_ + 1);
        if (open == '(' && t_.substr(next).starts_with("= "))
            for (size_t m = marks; m < marks_.size(); ++m) marks_[m].strong = true;
    }

    void step() {
        const char c = t_[i_];
        const size_t from = i_;
        if (c == '\n') {
            ++row_;
            line_at_ = ++i_;
            line_ = true;
            return;
        }
        if (space(c)) {
            ++i_;
            return;
        }
        if (t_.substr(i_).starts_with("//")) return comment();
        // Whether an operation starts here: one that goes on is indented more, was
        // left in the middle, or goes on with what none starts with ("{", "-> i32").
        if (std::exchange(line_, false) && at_region() && !fresh_ && (alpha(c) || std::string_view("\"%^#!").contains(c) || t_.substr(i_).starts_with("{-#"))) {
            const Op& op = region().op;
            const std::string_view word = t_.substr(i_, word_end(t_, i_) - i_);
            fresh_ = !region().label && last_ != ',' && last_ != '=' && word != "else" && word != "do" && (!op.on || op.closed == op.end || i_ - line_at_ <= op.indent || c == '^' || (c == '%' && assigned()));
        }
        if (at_region() && fresh_ && c != '}') {
            if (t_.substr(i_).starts_with("{-#")) return resources();
            if (c == '^') return label();
            begin_op();
            last_row_ = row_;
            return;
        }
        if (c != '}') last_row_ = row_, region().op.end = i_ + 1;
        const char before = std::exchange(last_, c);
        if (c == '"') {
            i_ = quoted_end(t_, i_);
            out_.ink(from, i_, IrInk::kString);
        } else if (c == '%') {
            i_ = std::max(sigil_end(t_, i_), i_ + 1);
            if (i_ == from + 1) return;
            const size_t name = i_;
            if (i_ + 1 < t_.size() && t_[i_] == '#' && digit(t_[i_ + 1]))  // (%5#1: one of its results)
                for (++i_; i_ < t_.size() && digit(t_[i_]);) ++i_;
            out_.ink(from, i_, IrInk::kValue);
            const u32 m = mark(from, i_ - from, std::string(t_.substr(from, name - from)), region().label ? Sort::kDef : Sort::kUse);
            const std::string_view rest = t_.substr(spaces_end(t_, i_));
            marks_[m].strong = frames_.back().params || (rest.starts_with('=') && !rest.starts_with("=="));
        } else if (c == '@') {
            symbol();
        } else if (c == '^') {
            i_ = std::max(sigil_end(t_, i_), i_ + 1);
            out_.ink(from, i_, IrInk::kLabel);
            if (i_ > from + 1) mark(from, i_ - from, std::string(t_.substr(from, i_ - from)), Sort::kUse);
        } else if (c == '#' || c == '!') {
            alias();
        } else if (c == '{') {
            if (before != '=' && before != '<' && opens_region(t_, i_)) return open_region();
            frames_.push_back({.kind = c, .row = row_, .marks = marks_.size()});
            ++i_;
        } else if (c == '(' || c == '[') {
            Op& op = region().op;
            const bool params = c == '(' && at_region() && op.symbol != kNo && marks_[op.symbol].at + marks_[op.symbol].len == i_ && parameters();
            if (params) op.function = true;
            frames_.push_back({.kind = c, .row = row_, .marks = marks_.size(), .params = params});
            ++i_;
        } else if (c == ')' || c == ']' || c == '}') {
            close(c == ')' ? '(' : c == ']' ? '[' : '{');
            last_row_ = row_;
            ++i_;
        } else if (c == ':' && at_region() && region().label) {
            region().label = false;
            fresh_ = true;
            ++i_;
        } else if (digit(c) || (c == '-' && i_ + 1 < t_.size() && digit(t_[i_ + 1]))) {
            number();
        } else if (alpha(c)) {
            word();
        } else {
            ++i_;
        }
    }

    // Whether the bracket after a symbol is a function's: not a global's, which has its value there.
    bool parameters() const {
        const size_t i = spaces_end(t_, i_ + 1);
        return i >= t_.size() || !(digit(t_[i]) || std::string_view("-\"#[@").contains(t_[i]) || t_.substr(i).starts_with("dense") || t_.substr(i).starts_with("true") || t_.substr(i).starts_with("false"));
    }

    // Whether what starts here is an operation's results: "%a, %b:2 =".
    bool assigned() const {
        size_t i = i_;
        while (i < t_.size() && (word_char(t_[i]) || space(t_[i]) || t_[i] == '%' || t_[i] == ',' || t_[i] == ':' || t_[i] == '-')) ++i;
        return i < t_.size() && t_[i] == '=';
    }

    void comment() {
        const size_t end = std::min(t_.find('\n', i_), t_.size());
        const std::string_view l = trim(t_.substr(i_, end - i_));
        if (l == "// -----") {
            while (frames_.size() > 1) close_frame(i_, true);
            end_op();
            if (frames_[0].block != kNone) out_.fold(frames_[0].block, last_row_);
            aliases_end(row_);
            frames_.clear();
            chunk();
        }
        out_.ink(i_, end, IrInk::kComment);
        // ("// 2 preds: ^bb0, ^bb2": the blocks that come before one.)
        if (const size_t preds = l.find(" pred"); preds != std::string_view::npos && l.find(": ^", preds) != std::string_view::npos && std::ranges::all_of(l.substr(2, preds - 2), [](char c) { return digit(c) || c == ' '; }))
            for (size_t at = t_.find('^', i_); at < end; at = t_.find('^', at + 1))
                if (const size_t to = sigil_end(t_, at); to > at + 1) marks_[mark(at, to - at, std::string(t_.substr(at, to - at)), Sort::kUse)].said = true;
        last_row_ = row_;
        i_ = end;
    }

    // "^bb1(%a: i32):", and the operations after it are its block's.
    void label() {
        end_op();
        Frame& r = region();
        if (r.block != kNone) out_.fold(r.block, last_row_);
        r.block = last_row_ = row_;
        r.label = true;
        fresh_ = false;
        const size_t from = i_;
        i_ = std::max(sigil_end(t_, i_), i_ + 1);
        out_.ink(from, i_, IrInk::kLabel);
        if (scopes_[r.scope].first == kNone) scopes_[r.scope].first = from;
        if (i_ > from + 1) mark(from, i_ - from, std::string(t_.substr(from, i_ - from)), Sort::kDef);
        last_ = '^';
    }

    // The resources at a file's end, "{-# ... #-}": bytes, mostly.
    void resources() {
        end_op();
        aliases_end(row_);
        const size_t end = std::min(t_.find("#-}", i_), t_.size() - 3) + 3, from = row_;
        out_.ink(i_, end, IrInk::kAttribute);
        row_ += static_cast<size_t>(std::count(t_.begin() + static_cast<std::ptrdiff_t>(i_), t_.begin() + static_cast<std::ptrdiff_t>(end), '\n'));
        last_row_ = row_;
        if (row_ > from + 1) out_.fold(from, row_ - 1);
        i_ = end;
    }

    void symbol() {
        Op& op = region().op;
        const size_t from = i_;
        i_ = std::max(sigil_end(t_, i_), i_ + 1);
        if (i_ == from + 1) return;
        u32 m = mark(from, i_ - from, symbol_key(t_.substr(from, i_ - from)), Sort::kUse);
        const bool nested = t_.substr(i_).starts_with("::@");
        const bool own = op.on && !op.results && !op.alias && op.symbol == kNo && at_region() && !nested;
        if (own) op.symbol = m;
        out_.ink(from, i_, i_ < t_.size() && t_[i_] == '(' ? IrInk::kFunction : IrInk::kGlobal);
        while (t_.substr(i_).starts_with("::@")) {
            const size_t at = i_ + 2, end = sigil_end(t_, at);
            if (end == at + 1) break;
            const u32 n = mark(at, end - at, symbol_key(t_.substr(at, end - at)), Sort::kUse);
            marks_[n].after = m;
            m = n;
            i_ = end;
            out_.ink(at, i_, i_ < t_.size() && t_[i_] == '(' ? IrInk::kFunction : IrInk::kGlobal);
        }
    }

    // #map, !point, or a dialect's own attribute or type (#gpu.address_space, !llvm.ptr), which is no name.
    void alias() {
        const size_t from = i_;
        const bool type = t_[i_] == '!';
        i_ = std::max(sigil_end(t_, i_), i_ + 1);
        if (i_ == from + 1) return;
        out_.ink(from, i_, type ? IrInk::kType : IrInk::kAttribute);
        const std::string_view name = t_.substr(from, i_ - from);
        if (!name.contains('.') && !(i_ < t_.size() && t_[i_] == '<')) mark(from, name.size(), std::string(name), Sort::kUse);
    }

    void number() {
        const size_t from = i_++;
        if (t_[from] == '0' && i_ + 1 < t_.size() && t_[i_] == 'x') {
            size_t end = i_ + 1;
            while (end < t_.size() && (digit(t_[end]) || (t_[end] >= 'a' && t_[end] <= 'f') || (t_[end] >= 'A' && t_[end] <= 'F'))) ++end;
            if (end > i_ + 1 && (end >= t_.size() || !alpha(t_[end]))) i_ = end;  // (else a size: 0x4xf32)
        }
        while (i_ < t_.size() && (digit(t_[i_]) || (t_[i_] == '.' && i_ + 1 < t_.size() && digit(t_[i_ + 1])))) ++i_;
        if (i_ + 2 < t_.size() && (t_[i_] == 'e' || t_[i_] == 'E') && (digit(t_[i_ + 1]) || ((t_[i_ + 1] == '+' || t_[i_ + 1] == '-') && digit(t_[i_ + 2]))))
            for (i_ += 2; i_ < t_.size() && digit(t_[i_]);) ++i_;
        out_.ink(from, i_, IrInk::kNumber);
    }

    void word() {
        const size_t from = i_;
        // (The x between a shape's sizes: 4x8xf32, ?x3xi32.)
        if (t_[i_] == 'x' && i_ > 0 && (digit(t_[i_ - 1]) || t_[i_ - 1] == '?' || t_[i_ - 1] == ']' || t_[i_ - 1] == '*')) {
            ++i_;
            return;
        }
        i_ = word_end(t_, i_);
        const std::string_view w = t_.substr(from, i_ - from);
        if (w == "loc" && i_ < t_.size() && t_[i_] == '(') {
            const size_t end = place_end(t_, from);
            if (end == from) return;
            i_ = end;
            out_.ink(from, end, IrInk::kComment);
            for (size_t at = from; at < end; ++at) {
                if (t_[at] == '"') at = quoted_end(t_, at) - 1;
                if (at >= end || t_[at] != '#') continue;
                const size_t to = sigil_end(t_, at);
                const std::string_view name = t_.substr(at, to - at);
                if (name.size() > 1 && !name.contains('.')) mark(at, name.size(), std::string(name), Sort::kUse);
                at = to - 1;
            }
            return;
        }
        const char next = i_ < t_.size() ? t_[i_] : '\n';
        const bool type = type_word(w);
        const bool constant = w == "true" || w == "false" || w == "dense" || w == "unit";
        const IrInk ink = type ? IrInk::kType : constant ? IrInk::kConstant : frames_.back().kind == '{' ? IrInk::kAttribute : at_region() ? IrInk::kKeyword : IrInk::kPlain;
        if (ink != IrInk::kPlain && next != '<') out_.ink(from, i_, ink);
        else if (type || constant) out_.ink(from, i_, ink);
        // A symbol's name, where an operation is written as every one can be: sym_name = "sum".
        const size_t eq = spaces_end(t_, i_), quote = eq < t_.size() ? spaces_end(t_, eq + 1) : eq;
        if ((w == "sym_name" || w == "function_type") && eq < t_.size() && t_[eq] == '=') {
            Op& op = region().op;
            if (w == "function_type") op.function = true;
            else if (quote < t_.size() && t_[quote] == '"' && op.on && op.symbol == kNo) {
                const size_t end = quoted_end(t_, quote);
                if (end < quote + 3 || t_[end - 1] != '"') return;
                out_.ink(quote, end, IrInk::kGlobal);
                op.symbol = mark(quote + 1, end - quote - 2, symbol_key("@" + std::string(t_.substr(quote, end - quote))), Sort::kDef);
                i_ = end;
            }
        }
    }

    // ---- what each name is of

    // Where a name is defined, from a scope outwards.
    u32 around(u32 scope, const std::string& key) const {
        for (u32 s = scope; s != kNo; s = scopes_[s].parent)
            if (const auto d = scopes_[s].defs.find(key); d != scopes_[s].defs.end()) return d->second;
        return kNo;
    }
    void define(u32 m) {
        Mark& k = marks_[m];
        Scope& s = scopes_[k.scope];
        const auto [d, fresh] = s.defs.try_emplace(k.key, m);
        k.def = fresh;
        k.in = k.scope;
        k.found = d->second;
        if (fresh && k.key[0] == '@' && s.parent != kNo) scopes_[s.parent].members.try_emplace(k.key, m);
    }
    void resolve() {
        for (u32 m = 0; m < marks_.size(); ++m)
            if (marks_[m].sort == Sort::kDef) define(m);
        for (u32 m = 0; m < marks_.size(); ++m) {
            const Mark& k = marks_[m];
            if (k.sort == Sort::kDefUnlessHere || (k.sort == Sort::kDefUnlessAround && around(k.scope, k.key) == kNo)) define(m);
        }
        for (Mark& k : marks_) {
            if (k.in != kNo) continue;
            u32 d = kNo;
            if (k.after != kNo) {  // (in the operation the symbol before it names)
                const u32 up = marks_[k.after].found;
                const u32 inside = up == kNo ? kNo : marks_[up].inside;
                if (inside != kNo)
                    if (const auto at = scopes_[inside].members.find(k.key); at != scopes_[inside].members.end()) d = at->second;
            } else if (k.key[0] == '^') {  // (a block is its own region's)
                u32 s = k.scope;
                while (!scopes_[s].region) s = scopes_[s].parent;
                k.scope = s;
                if (const auto at = scopes_[s].defs.find(k.key); at != scopes_[s].defs.end()) d = at->second;
            } else {
                d = around(k.scope, k.key);
            }
            if (d != kNo) k.found = d, k.in = marks_[d].scope;
        }
    }
    // Each function's blocks, those of its own region: the ways between them
    // are the blocks its operations name, whichever operations they are; and
    // a call is a symbol followed by its arguments' bracket.
    void tell_functions() {
        std::ranges::stable_sort(functions_, {}, &Function::at);
        size_t m = 0;
        size_t past = 0;
        for (const Function& f : functions_) {
            if (f.at < past) continue;  // (in another's code)
            past = f.end;
            out_.function(f.name, f.at, f.name_at);
            u32 body = f.scope + 1;
            while (body < scopes_.size() && !(scopes_[body].parent == f.scope && scopes_[body].region)) ++body;
            while (m < marks_.size() && marks_[m].at < f.name_at + 1) ++m;
            const size_t first = body < scopes_.size() ? scopes_[body].first : kNone;
            bool begun = false;
            for (; m < marks_.size() && marks_[m].at < f.end; ++m) {
                const Mark& k = marks_[m];
                if (first == kNone || k.at < first || k.said) continue;
                const bool block = k.key[0] == '^' && k.in == body;
                if (!std::exchange(begun, true) && !(block && k.def && k.at == first)) out_.block("^bb0", "bb0", first);
                if (block && k.def) out_.block(k.key, std::string_view(k.key).substr(1), k.at);
                else if (block) out_.way(k.key);
                else if (k.key[0] == '@' && k.at + k.len < t_.size() && t_[k.at + k.len] == '(') out_.call(std::string_view(k.key).substr(1), k.at);
            }
            if (!begun && first != kNone) out_.block("^bb0", "bb0", first);
            out_.function_end(f.end);
        }
    }
    // Told to the IrReader, scope by scope: each name in the one it is of.
    void tell() {
        std::vector<std::vector<u32>> of(scopes_.size());
        for (u32 m = 0; m < marks_.size(); ++m) of[marks_[m].in != kNo ? marks_[m].in : marks_[m].scope].push_back(m);
        std::vector<u32> open;
        for (u32 s = 0; s < scopes_.size(); ++s) {
            while (!open.empty() && open.back() != scopes_[s].parent) out_.close(), open.pop_back();
            out_.open();
            open.push_back(s);
            for (const u32 m : of[s]) {
                const Mark& k = marks_[m];
                if (k.def) out_.define(k.key, k.at, k.len);
                else out_.use(k.key, k.at, k.len);
            }
            // (A region's first block need not be labelled, and is ^bb0 to the comments of those after it.)
            if (scopes_[s].region && scopes_[s].first != kNone) out_.define_unwritten("^bb0", scopes_[s].first);
        }
    }

    std::string_view t_;
    IrReader& out_;
    size_t i_ = 0, row_ = 0;
    size_t line_at_ = 0;         // where the line starts
    size_t last_row_ = 0;        // the last row with something in it
    size_t aliases_ = kNone;     // the row the aliases being read started at
    char last_ = '\n';           // the last thing read, by its first letter
    bool line_ = false;          // nothing of the line was read yet
    bool fresh_ = false;         // an operation (or a label) is to start
    bool values_ = false;        // the heading of the region being opened names values
    std::vector<Frame> frames_;
    std::vector<Scope> scopes_;
    std::vector<Mark> marks_;
    struct Function {
        std::string_view name;
        size_t at, end, name_at;
        u32 scope;               // its operation's
    };
    std::vector<Function> functions_;
};

void mlir_read(std::string_view text, IrReader& out) { MlirReader(text, out).read(); }

// ---------------------------------------------------------------- a compiler's output beside the file

using Aliases = std::unordered_map<std::string_view, std::string_view>;  // (#loc3: what it is)

// "#loc3 = ...", "!s32i = ...": its name ("": the line is not one's).
std::string_view alias_of(std::string_view l) {
    if (l.empty() || (l[0] != '#' && l[0] != '!')) return {};
    const size_t end = sigil_end(l, 0);
    return l.substr(end).starts_with(" = ") ? l.substr(0, end) : std::string_view();
}

// The line of the source a place is of: the first in it that is the
// source's own, so that a call's inlined from a header is the line it was
// called at. Every place in it is told to `places`, the innermost first. `seen`: the aliases looked in already, which could name each
// other, wrongly, round and round.
u32 source_line(const Aliases& aliases, std::string_view place, std::string_view source, std::vector<std::string_view>& seen, LinePlaces* places) {
    u32 first = 0;
    for (size_t i = 0; i < place.size() && seen.size() < 64; ++i) {
        if (place[i] == '"') {
            const size_t end = quoted_end(place, i);
            const std::string_view file = end >= i + 2 ? place.substr(i + 1, end - i - 2) : std::string_view();
            if (end + 1 < place.size() && place[end] == ':' && digit(place[end + 1])) {
                u32 line = 0;
                std::from_chars(place.data() + end + 1, place.data() + place.size(), line);
                places->add(places->file(file), line);
                if (!first && same_source(file, source)) first = line;
            }
            i = end - 1;
        } else if (place[i] == '#') {
            const size_t end = sigil_end(place, i);
            if (const auto a = aliases.find(place.substr(i, end - i)); a != aliases.end() && a->second.starts_with("loc(") && !std::ranges::contains(seen, a->first)) {
                seen.push_back(a->first);
                if (const u32 line = source_line(aliases, a->second, source, seen, places); !first) first = line;
            }
            i = end - 1;
        }
    }
    return first;
}

IrShown mlir_show(std::string_view text, std::string_view source, bool debug) {
    std::vector<std::string_view> lines;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        std::string_view l = text.substr(at, nl - at);
        if (l.ends_with('\r')) l.remove_suffix(1);
        lines.push_back(l);
        at = nl + 1;
    }
    Aliases aliases;
    for (const std::string_view l : lines)
        if (const std::string_view name = alias_of(l); !name.empty()) aliases.emplace(name, l.substr(name.size() + 3));

    // An operation's place is at its end: for one with regions, after the
    // last one's brace, and it is of the line it starts on too.
    std::vector<u32> of(lines.size());
    LinePlaces all;  // (each line's as it is read, `had` the line whose they are)
    std::vector<size_t> had(lines.size());
    std::vector<size_t> open;
    std::vector<std::string> bare(lines.size());  // each without its places
    for (size_t k = 0; k < lines.size(); ++k) {
        const std::string_view l = lines[k];
        if (!alias_of(l).empty()) {
            bare[k] = l;
            had[k] = k;
            all.line_done();
            continue;
        }
        std::string_view last;
        size_t kept = 0;
        for (size_t i = 0; i < l.size();) {
            if (l[i] == '"') {
                i = quoted_end(l, i);
            } else if (const size_t end = l[i] == 'l' && (i == 0 || !word_char(l[i - 1])) ? place_end(l, i) : i; end > i) {
                last = l.substr(i, end - i);
                bare[k] += str_trim_right(l.substr(kept, i - kept), " ");
                if (trim(l.substr(end)).empty()) last = l.substr(i, end - i);
                else last = {};  // (a parameter's)
                i = kept = end;
            } else if (l.substr(i).starts_with("//")) {
                break;
            } else {
                ++i;
            }
        }
        bare[k] += l.substr(kept);
        if (!last.empty()) {
            std::vector<std::string_view> seen;
            of[k] = source_line(aliases, last, source, seen, &all);
        }
        had[k] = k;
        all.line_done();
        const std::string_view b = trim(bare[k]);
        size_t start = kNone;
        if ((b.starts_with('}') || b.starts_with("})")) && !open.empty()) {
            start = open.back();
            open.pop_back();
            if (!of[start]) of[start] = of[k];
            if (all.of(start).empty()) had[start] = k;
        }
        if (b.ends_with('{')) open.push_back(start == kNone ? k : start);
    }

    // The aliases that nothing still shown names went with the places.
    std::unordered_set<std::string_view> kept;
    if (!debug) {
        std::vector<std::string_view> todo;
        for (size_t k = 0; k < lines.size(); ++k)
            if (alias_of(lines[k]).empty()) todo.push_back(bare[k]);
        while (!todo.empty()) {
            const std::string_view l = todo.back();
            todo.pop_back();
            for (size_t i = 0; i < l.size(); ++i) {
                if (l[i] == '"') i = quoted_end(l, i) - 1;
                else if (l[i] == '#' || l[i] == '!') {
                    const size_t end = sigil_end(l, i);
                    if (const auto a = aliases.find(l.substr(i, end - i)); a != aliases.end() && kept.insert(a->first).second) todo.push_back(a->second);
                    i = end - 1;
                }
            }
        }
    }
    IrShown v;
    bool blank = true;
    for (size_t k = 0; k < lines.size(); ++k) {
        const std::string_view l = debug ? lines[k] : std::string_view(bare[k]);
        if (const std::string_view name = alias_of(l); !debug && !name.empty() && !kept.contains(name)) continue;
        const bool empty = trim(l).empty();
        if (empty && blank) continue;
        blank = empty;
        v.text += l;
        v.text += '\n';
        v.line.push_back(of[k]);
        for (const LinePlaces::Place& p : all.of(had[k])) v.places.add(v.places.file(all.files[p.file]), p.line);
        v.places.line_done();
    }
    while (!v.text.empty() && v.text.back() == '\n') {
        v.text.pop_back();
        if (!v.text.empty() && v.text.back() == '\n') v.line.pop_back(), v.places.ends.pop_back();
    }
    return v;
}

// Clang's own MLIR, which only one built with it writes (others say so).
std::vector<std::string> mlir_command(std::vector<std::string> command, size_t) {
    const std::vector<std::string> with{"-fclangir", "-emit-cir", "-o", "-"};
    command.insert(command.begin() + 1, with.begin(), with.end());
    return command;
}

}  // namespace

BLIT_IR(mlir, 150, {
    .lang = "mlir",
    .name = "MLIR",
    .forms = {"MLIR (ClangIR)"},
    .maker = "clang",
    .is_file = [](std::string_view name) { return name.ends_with(".mlir"); },
    .read = mlir_read,
    .show = mlir_show,
    // (Apple's has no such option.)
    .makes = [](std::string_view version) { return version.find("clang") != std::string_view::npos && version.find("Apple") == std::string_view::npos; },
    .compilers = clang_compilers,
    .command = mlir_command,
})

}  // namespace blit
