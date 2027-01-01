#include "commonregex.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#include "fuzzy.hpp"
#include "regex.hpp"
#include "utf8.hpp"

namespace blit {

namespace {

constexpr u32 kMostRepeats = 1000;  // the highest number in {n,m}
constexpr int kDeepest = 200;       // groups in one another
constexpr u32 kLastChar = 0x10FFFF;

bool is_digit(char c) { return c >= '0' && c <= '9'; }

// A [set], or a class by letter (\d): which characters, as ranges.
struct CharSet {
    std::vector<std::pair<u32, u32>> ranges;
    bool negate = false;

    void add(u32 a, u32 b) { ranges.push_back({a, b}); }

    // \d \w \s and, with a capital, all but those; false for another letter.
    bool add_class(char e) {
        std::vector<std::pair<u32, u32>> of;  // (in order)
        switch (std::tolower(static_cast<unsigned char>(e))) {
            case 'd': of = {{'0', '9'}}; break;
            case 'w': of = {{'0', '9'}, {'A', 'Z'}, {'_', '_'}, {'a', 'z'}}; break;
            case 's': of = {{'\t', '\r'}, {' ', ' '}}; break;
            default: return false;
        }
        if (std::islower(static_cast<unsigned char>(e))) {
            ranges.insert(ranges.end(), of.begin(), of.end());
            return true;
        }
        u32 from = 0;
        for (const auto& [a, b] : of) {
            add(from, a - 1);
            from = b + 1;
        }
        add(from, kLastChar);
        return true;
    }

    // As Vim's collection. A line break is in one of those only by "\_[",
    // whether it is negated or not, so it is told apart from the rest.
    std::string vim() const {
        const bool has_break = std::ranges::any_of(ranges, [](const auto& r) { return r.first <= '\n' && '\n' <= r.second; });
        std::string in;
        const auto put = [&](u32 a, u32 b) {
            if (a > b) return;
            char one[32];
            std::snprintf(one, sizeof one, "\\U%08x-\\U%08x", a, b);
            in += one;
        };
        for (const auto& [a, b] : ranges) {
            if (a <= '\n' && '\n' <= b) {
                if (a < '\n') put(a, '\n' - 1);
                put('\n' + 1, b);
            } else {
                put(a, b);
            }
        }
        if (in.empty()) return negate ? "." : "\\n";  // (of a line break alone)
        return std::string(has_break != negate ? "\\_[" : "[") + (negate ? "^" : "") + in + "]";
    }
};

// Reads a pattern and writes the same one as Vim has it, "very magic".
class Writer {
public:
    Writer(std::string_view pattern, bool filter) : pat_(pattern), filter_(filter) {}

    // False: it is no pattern, or asks what Regex has not got.
    bool write(std::string* out) {
        *out = "\\v" + alternation();
        return !bad_ && at_ == pat_.size();
    }

private:
    std::string_view pat_;
    bool filter_;
    size_t at_ = 0;
    int depth_ = 0;
    bool bad_ = false;

    bool more() const { return at_ < pat_.size(); }
    std::string fail() { return bad_ = true, std::string(); }

    // The character an escape stands for (\n, \x41, or the mark after the
    // \ itself); with a letter or digit it knows no meaning for, the
    // pattern is bad: it would not match what it says.
    u32 escaped(char e) {
        switch (e) {
            case 'n': return '\n';
            case 't': return '\t';
            case 'r': return '\r';
            case 'f': return '\f';
            case 'x': {
                u32 v = 0;
                for (int k = 0; k < 2; ++k, ++at_) {
                    const char h = more() ? pat_[at_] : ' ';
                    if (!std::isxdigit(static_cast<unsigned char>(h))) return bad_ = true, 0;
                    v = v * 16 + static_cast<u32>(is_digit(h) ? h - '0' : (h | 0x20) - 'a' + 10);
                }
                return v;
            }
            default: break;
        }
        if (std::isalnum(static_cast<unsigned char>(e))) bad_ = true;
        return static_cast<unsigned char>(e);
    }

    // One character as itself.
    static std::string literal(u32 c) {
        if (c == '\n') return "\\n";
        std::string s;
        append_utf8(&s, c);
        return c < 0x80 && std::ispunct(static_cast<int>(c)) && c != '_' ? "\\" + s : s;
    }

    // "{n}", "{n,}" or "{n,m}" here, passed; false, and nothing is, for a { that is only itself.
    bool counts(std::string* out) {
        size_t k = at_ + 1;
        const auto number = [&](u32* v) {
            const size_t from = k;
            for (*v = 0; k < pat_.size() && is_digit(pat_[k]); ++k) *v = std::min(*v * 10 + static_cast<u32>(pat_[k] - '0'), kMostRepeats + 1);
            return k > from;
        };
        u32 min = 0, max = 0;
        if (!number(&min)) return false;
        *out = "{" + std::to_string(min);
        if (k < pat_.size() && pat_[k] == ',') {
            ++k;
            *out += ",";
            if (number(&max)) *out += std::to_string(max), bad_ = bad_ || max < min;
        }
        if (k >= pat_.size() || pat_[k] != '}') return false;
        *out += "}";
        at_ = k + 1;
        bad_ = bad_ || min > kMostRepeats || max > kMostRepeats;
        return true;
    }

    // alternation := sequence ('|' sequence)*
    std::string alternation() {
        std::string out = sequence();
        while (!bad_ && more() && pat_[at_] == '|') {
            ++at_;
            out += "|" + sequence();
        }
        return out;
    }
    std::string sequence() {
        std::string out;
        while (!bad_ && more() && pat_[at_] != '|' && pat_[at_] != ')') {
            const std::string item = atom();
            out += item;
            while (!bad_ && more()) {
                const char q = pat_[at_];
                std::string times;
                if (q == '*' || q == '+' || q == '?') ++at_, times = q;
                else if (q != '{' || !counts(&times)) break;
                if (item.empty()) return fail();  // (nothing to repeat)
                out += times;
                if (more() && pat_[at_] == '?') ++at_;  // (as few as may be: whether it matches is the same)
            }
        }
        return out;
    }

    std::string set() {
        CharSet set;
        if (more() && pat_[at_] == '^') set.negate = true, ++at_;
        const auto one = [&] {
            const Decoded d = decode_utf8(reinterpret_cast<const u8*>(pat_.data()) + at_, pat_.size() - at_);
            at_ += d.len;
            return d.cp;
        };
        for (bool first = true; more() && (pat_[at_] != ']' || first); first = false) {
            u32 lo = one();
            if (lo == '[' && more() && pat_[at_] == ':' && pat_.find(":]", at_ + 1) != std::string_view::npos) return fail();  // ([:alpha:])
            if (lo == '\\' && more()) {
                const char e = pat_[at_++];
                if (set.add_class(e)) continue;
                lo = e == 'b' ? '\b' : escaped(e);
            }
            u32 hi = lo;
            if (at_ + 1 < pat_.size() && pat_[at_] == '-' && pat_[at_ + 1] != ']') {
                ++at_;
                hi = one();
                if (hi == '\\' && more()) {
                    const char e = pat_[at_++];
                    hi = escaped(e);
                }
                if (hi < lo) return fail();
            }
            set.add(lo, hi);
        }
        if (!more()) return fail();
        ++at_;
        return set.vim();
    }

    std::string atom() {
        const char c = pat_[at_++];
        switch (c) {
            case '(': {
                if (at_ + 1 < pat_.size() && pat_[at_] == '?' && pat_[at_ + 1] == ':') at_ += 2;
                if (++depth_ > kDeepest) return fail();
                const std::string inner = alternation();
                --depth_;
                if (!more() || pat_[at_] != ')') return fail();
                ++at_;
                return "%(" + inner + ")";
            }
            case '[': return set();
            case '.': return "\\_.";
            case '^': return "%^";
            case '$': return "%$";
            case '*':
            case '+':
            case '?': return fail();  // nothing to repeat
            case '\\': {
                if (!more()) return literal('\\');
                const char e = pat_[at_++];
                if (e == 'c') return "\\c";                    // (Vim's: the whole pattern ignores case)
                if (filter_ && e == 'C') return "\\C";
                if (filter_ && (e == '<' || e == '>')) return std::string(1, e);
                if (e == 'v' || e == 'm') return {};           // (Vim's "magic" markers)
                if (e == 'b') return "%(<|>)";
                if (e == 'B') return "%(<|>)@!";
                if (CharSet s; s.add_class(e)) return s.vim();
                if (static_cast<unsigned char>(e) >= 0x80) return std::string(1, e);  // (a letter past ASCII: its other bytes come next)
                return literal(escaped(e));
            }
            default: return static_cast<unsigned char>(c) >= 0x80 ? std::string(1, c) : literal(static_cast<unsigned char>(c));
        }
    }
};

// Whether a filter's pattern takes either case: \c or \C says, else a
// capital in it (not an escape's letter, \S) makes case count.
bool either_case(std::string_view pattern) {
    std::string rest;
    for (size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] != '\\') {
            rest += pattern[i];
            continue;
        }
        if (++i < pattern.size() && (pattern[i] == 'c' || pattern[i] == 'C')) return pattern[i] == 'c';
    }
    return !has_capital(rest);
}

}  // namespace

struct Regex::Impl {
    std::shared_ptr<const VimRegex> re;
    // What a search works with, kept for the next one (null: another
    // thread has it, and one is made for this search): a highlight query
    // asks of every name in a file.
    mutable std::atomic<VimRegex::Searcher*> idle{nullptr};
    ~Impl() { delete idle.load(); }
};

Regex::Regex(std::string_view pattern, For what) : impl_(std::make_unique<Impl>()) {
    std::string vim, error;
    VimRegex::Options o;
    o.ignore_case = what == kFilter && either_case(pattern);
    if (Writer(pattern, what == kFilter).write(&vim)) impl_->re = VimRegex::compile(vim, o, &error);
}
Regex::Regex(Regex&&) noexcept = default;
Regex::~Regex() = default;

bool Regex::ok() const { return impl_->re != nullptr; }

bool Regex::search(std::string_view text) const {
    if (!impl_->re) return false;
    if (impl_->re->plain()) return impl_->re->found_in(text);
    std::unique_ptr<VimRegex::Searcher> with(impl_->idle.exchange(nullptr));
    if (!with) with = std::make_unique<VimRegex::Searcher>(*impl_->re);
    RegexMatch m;
    const bool found = with->next(text, 0, text.size() + 1, &m);  // (one that takes nothing may be at the very end)
    with.reset(impl_->idle.exchange(with.release()));
    return found;
}

std::string regex_filter_elsewhere(std::string_view pattern) {
    std::string out = either_case(pattern) ? "(?is)" : "(?s)";
    for (size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] != '\\' || i + 1 == pattern.size()) {
            out += pattern[i];
            continue;
        }
        const char e = pattern[++i];
        if (e == '<' || e == '>') out += "\\b";
        else if (std::string_view("cCvm").find(e) == std::string_view::npos) out += '\\', out += e;
    }
    return out;
}

bool regex_match(std::string_view text, std::string_view pattern) { return Regex(pattern).search(text); }

}  // namespace blit
