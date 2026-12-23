// VHDL for bitslice.hpp: the slice (data(15 downto 8), r.len(3 downto 0)),
// the element (data(3)) or the concatenation (a & "10") at a place, taken
// apart. Names are given in lower case.
#include <algorithm>
#include <cctype>
#include <set>

#include "bitslice.hpp"

namespace blit {

namespace {

using Tok = HdlTok;
using Op = BitExpr::Op;

struct Reader {
    std::string_view src;
    const std::vector<Tok>& t;
    std::string module;
    const BitSignal& signal;

    bool is(size_t i, std::string_view w) const { return i < t.size() && t[i].low == w; }
    size_t close_of(size_t i) const { return std::min(hdl_skip_group(t, i), t.size() - 1); }
    size_t past(size_t i) const { return is(i, "(") ? close_of(i) + 1 : i + 1; }
    bool name(size_t i) const { return i < t.size() && t[i].ident && !vhdl_reserved(t[i].low); }
    size_t find(size_t i, size_t end, std::initializer_list<std::string_view> words) const {
        for (; i < end; i = past(i))
            for (const std::string_view w : words)
                if (is(i, w)) return i;
        return end;
    }

    // (in lower case, a word's space kept)
    std::string text(size_t from, size_t end) const {
        std::string out;
        for (size_t k = from; k < end; ++k) {
            if (k > from && t[k].off > t[k - 1].end) out += ' ';
            out += t[k].low;
        }
        return out;
    }
    void place(BitExpr* e, size_t from, size_t end) const {
        if (end <= from || end > t.size()) return;
        e->off = t[from].off, e->end = t[end - 1].end, e->line = t[from].line, e->col = t[from].col;
        e->shown.clear();
        for (size_t k = from; k < end; ++k) {
            if (k > from && t[k].off > t[k - 1].end) e->shown += ' ';
            e->shown += t[k].text;
        }
    }

    std::optional<BitExpr> ref(size_t k, size_t* end) const {
        if (!name(k)) return std::nullopt;
        const size_t from = k;
        BitExpr e;
        e.op = Op::kRef, e.text = t[k++].low;
        while (k < t.size()) {
            if (is(k, ".") && k + 1 < t.size() && t[k + 1].ident) {
                e.steps.push_back({BitStep::Kind::kField, t[k + 1].low, {}});
                k += 2;
            } else if (is(k, "(")) {
                const size_t close = close_of(k), cut = find(k + 1, close, {"downto", "to"});
                if (cut < close) {
                    e.steps.push_back({BitStep::Kind::kRange, text(k + 1, cut), text(cut + 1, close)});
                } else {
                    // (m(i, j): an index a dimension; v'range: a range by itself)
                    size_t arg = k + 1;
                    while (arg < close) {
                        const size_t comma = find(arg, close, {","});
                        const std::string s = text(arg, comma);
                        const bool ranged = s.ends_with("'range");
                        e.steps.push_back({ranged ? BitStep::Kind::kRange : BitStep::Kind::kIndex, ranged ? s.substr(0, s.size() - 5) + "left" : s, ranged ? s.substr(0, s.size() - 5) + "right" : std::string()});
                        arg = comma + 1;
                    }
                }
                k = close + 1;
            } else {
                break;
            }
        }
        place(&e, from, k);
        *end = k;
        return e;
    }

    // "0101", x"A5", 8x"A5", o"17", d"10" as bits ("" it is none: text, a base of no fixed width).
    static std::string bits_of(const std::string& low) {
        const size_t q = low.find('"');
        if (q == std::string::npos || low.size() < q + 2) return {};
        size_t n = 0;
        u64 size = 0;
        while (n < q && std::isdigit(static_cast<unsigned char>(low[n]))) size = std::min<u64>(size * 10 + static_cast<u64>(low[n++] - '0'), 4097);
        const std::string base = low.substr(n, q - n);
        const int each = base.empty() || base.ends_with("b") ? 1 : base.ends_with("x") ? 4 : base.ends_with("o") ? 3 : 0;
        if (!each || size > 4096) return {};
        std::string bits;
        for (const char c : std::string_view(low).substr(q + 1, low.size() - q - 2)) {
            if (c == '_') continue;
            const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
            const bool other = c == 'x' || c == 'z' || c == 'u' || c == '-' || c == 'w' || c == 'l' || c == 'h';
            if ((v < 0 || v >= 1 << each) && !(other && v < 0)) return {};
            for (int b = each; b-- > 0;) bits += v >= 0 ? static_cast<char>('0' + (v >> b & 1)) : c == 'l' ? '0' : c == 'h' ? '1' : c == 'z' ? 'z' : 'x';
        }
        const size_t want = static_cast<size_t>(size);
        if (want) bits = bits.size() >= want ? bits.substr(bits.size() - want) : std::string(want - bits.size(), '0') + bits;
        return bits;
    }

    BitExpr whole(size_t from, size_t end) const {
        size_t k = from;
        BitExpr e = expr(k, end, 0);
        if (k != end || from >= end) e = {};
        place(&e, from, end);
        return e;
    }

    // How strongly an operator binds, & with the sums.
    int operator_at(size_t k) const {
        static constexpr std::string_view kLogic[] = {"and", "or", "nand", "nor", "xor", "xnor"}, kCompare[] = {"=", "/=", "<", "<=", ">", ">=", "?="},
                                          kShift[] = {"sll", "srl", "sla", "sra", "rol", "ror"};
        const std::string& w = t[k].low;
        auto among = [&](const auto& all) { return std::ranges::find(all, w) != std::end(all); };
        return among(kLogic) ? 1 : among(kCompare) ? 2 : among(kShift) ? 3 : w == "+" || w == "-" || w == "&" ? 4 : w == "*" || w == "/" || w == "mod" || w == "rem" ? 5 : w == "**" ? 6 : 0;
    }

    BitExpr expr(size_t& k, size_t end, int least) const {
        const size_t from = k;
        BitExpr a = unary(k, end);
        while (k < end) {
            const int p = operator_at(k);
            if (!p || p <= least) break;
            const std::string& op = t[k++].low;
            const bool join = op == "&";
            BitExpr b = expr(k, end, p), e;
            if (join && a.op == Op::kJoin && !is(from, "(")) {
                a.kids.push_back(std::move(b));
                place(&a, from, k);
                continue;
            }
            // (A product is as wide as both together, and the rest no width known.)
            e.op = join ? Op::kJoin : p == 1 || p == 4 ? Op::kWidest : p == 2 ? Op::kOne : p == 3 ? Op::kSame : Op::kUnknown;
            if (join || p == 1 || p == 4 || p == 3) e.kids.push_back(std::move(a));
            if (join || p == 1 || p == 4) e.kids.push_back(std::move(b));
            place(&e, from, k);
            a = std::move(e);
        }
        return a;
    }

    BitExpr unary(size_t& k, size_t end) const {
        if (k >= end) return {};
        if (is(k, "not") || is(k, "-") || is(k, "+") || is(k, "abs")) {
            BitExpr e;
            e.op = Op::kSame;
            e.kids.push_back(unary(++k, end));
            return e;
        }
        if (operator_at(k) == 1) {  // (and v: all its bits)
            unary(++k, end);
            BitExpr e;
            e.op = Op::kOne;
            return e;
        }
        return primary(k, end);
    }

    BitExpr primary(size_t& k, size_t end) const {
        BitExpr e;
        const size_t from = k;
        const std::string& w = t[k].low;
        if (w[0] == '\'' && w.size() == 3) {
            const char c = w[1];
            e.op = Op::kBits, e.text = c == '0' || c == 'l' ? "0" : c == '1' || c == 'h' ? "1" : c == 'z' ? "z" : "x";
            ++k;
        } else if (w.back() == '"') {
            if (e.text = bits_of(w); !e.text.empty()) e.op = Op::kBits;
            ++k;
        } else if (std::isdigit(static_cast<unsigned char>(w[0]))) {
            e.op = Op::kNumber, e.text = w;
            ++k;
        } else if (is(k, "(")) {
            const size_t close = close_of(k);
            if (is(k + 1, "others") && is(k + 2, "=>") && close == k + 4 && t[k + 3].low.size() == 3) e.op = Op::kFill, e.text = t[k + 3].low.substr(1, 1);
            else if (find(k + 1, close, {"=>", ","}) == close) e = whole(k + 1, close);
            k = close + 1;
        } else if (name(k)) {
            static const std::set<std::string_view> kSame = {"std_logic_vector", "std_ulogic_vector", "unsigned", "signed", "u_unsigned", "u_signed", "bit_vector", "to_stdlogicvector",
                                                             "to_stdulogicvector", "to_01", "to_x01", "to_bitvector", "shift_left", "shift_right", "rotate_left", "rotate_right", "std_logic", "to_slv"};
            static const std::set<std::string_view> kSized = {"resize", "to_unsigned", "to_signed", "conv_std_logic_vector", "conv_unsigned", "conv_signed"};
            const bool call = is(k + 1, "(") && !signal(module, w);
            if (call && (kSame.contains(w) || kSized.contains(w))) {
                const size_t close = close_of(k + 1), comma = find(k + 2, close, {","});
                if (kSame.contains(w)) e.op = Op::kSame, e.kids.push_back(whole(k + 2, comma));
                else if (comma < close) e.op = Op::kSized, e.text = text(comma + 1, close);
                k = close + 1;
            } else if (is(k + 1, "'") && is(k + 2, "(")) {  // (a qualified expression)
                if (kSame.contains(w)) e = whole(k + 3, close_of(k + 2));
                else e.op = Op::kSized, e.text = w;
                k = past(k + 2);
            } else if (call && !ranged(k)) {
                k = past(k + 1);
            } else if (std::optional<BitExpr> r = ref(k, &k)) {
                e = std::move(*r);
                if (is(k, "'")) e = {}, k += 2;
            }
        } else {
            ++k;
        }
        place(&e, from, std::min(k, end));
        return e;
    }

    // A name with a range chosen of it: no call, whatever the name.
    bool ranged(size_t k) const { return is(k + 1, "(") && find(k + 2, close_of(k + 1), {"downto", "to"}) < close_of(k + 1); }
};

std::optional<BitsAt> at(std::string_view src, u32 off, const BitSignal& signal) {
    const std::vector<Tok> t = vhdl_tokens(src);
    Reader r{src, t, {}, signal};
    const auto it = std::ranges::upper_bound(t, off, {}, &Tok::off);
    if (it == t.begin()) return std::nullopt;
    const size_t c = static_cast<size_t>(it - t.begin()) - 1;
    if (off >= t[c].end) return std::nullopt;
    BitsAt out;
    for (size_t i = c + 1; i-- > 0;) {
        if (r.is(i, "architecture") && r.is(i + 2, "of") && i + 3 < t.size()) out.module = t[i + 3].low;
        else if (r.is(i, "entity") && r.is(i + 2, "is")) out.module = t[i + 1].low;
        else continue;
        break;
    }
    r.module = out.module;
    const size_t least = c > 4000 ? c - 4000 : 0;

    // The innermost part of a signal around it.
    size_t part = t.size(), part_end = 0;
    std::optional<BitExpr> found;
    for (size_t i = c + 1; i-- > least && !r.is(i, ";");) {
        if (!r.name(i) || (i && (r.is(i - 1, ".") || r.is(i - 1, "'")))) continue;
        size_t end = i;
        std::optional<BitExpr> e = r.ref(i, &end);
        if (!e || e->steps.empty() || end <= c || r.is(end, "=>")) continue;
        const bool declared = signal(out.module, e->text);
        // (A type with its range, a call, a package's name: no part of a signal.)
        const bool type = i && (r.is(i - 1, ":") || r.is(i - 1, "of") || r.is(i - 1, "in") || r.is(i - 1, "out") || r.is(i - 1, "inout") || r.is(i - 1, "buffer") || r.is(i - 1, "return") || r.is(i - 1, "is"));
        if (!declared && (type || !r.ranged(i))) continue;
        part = i, part_end = end, found = std::move(e);
        break;
    }

    // The & chain it is an operand of, the nearest around it.
    static const std::set<std::string_view> kEnds = {";", "<=", ":=", "=>", ",", "=", "/=", "<", ">", ">=", "?=", "when", "else", "return", "is", "then", "if", "elsif", "until", "while", "case", "select",
                                                     "and", "or", "xor", "nand", "nor", "xnor", "report", "severity", "begin", "process", "with", "loop", "assert", "after", "generate", "downto", "to", "port", "map"};
    size_t from = t.size(), to = t.size();
    for (size_t at = c;;) {
        size_t a = at, b = at;
        bool chain = false, sum = false, words = false;
        size_t opened = t.size();
        while (a > least) {
            const size_t k = a - 1;
            if (r.is(k, ")")) {  // (back over the group)
                int in = 1;
                size_t q = k;
                while (q > least && in > 0) {
                    --q;
                    in += r.is(q, ")") - r.is(q, "(");
                }
                a = q;
                continue;
            }
            if (r.is(k, "(")) {
                opened = k;
                break;
            }
            if (kEnds.contains(t[k].low)) {
                words = r.is(k, "report");
                break;
            }
            chain |= r.is(k, "&"), sum |= r.is(k, "+") || r.is(k, "-");
            a = k;
        }
        for (b = at; b < t.size() && !r.is(b, ")") && !kEnds.contains(t[b].low); b = r.past(b)) chain |= r.is(b, "&"), sum |= r.is(b, "+") || r.is(b, "-");
        for (size_t k = a; k < b; k = r.past(k)) words |= t[k].low.back() == '"' && t[k].low.size() > 2 && Reader::bits_of(t[k].low).empty();
        if (chain && !sum && !words) {
            from = a, to = b;
            break;
        }
        if (words) break;
        if (opened >= t.size()) {  // (to the ( this is in, if it is in one)
            int in = 0;
            for (size_t k = a; k-- > least && !r.is(k, ";") && opened >= t.size();) {
                if (r.is(k, ")")) ++in;
                else if (r.is(k, "(") && in-- == 0) opened = k;
            }
            if (opened >= t.size()) break;
        }
        at = opened;
    }
    if (found && (from >= t.size() || part >= from)) {
        out.what = std::move(*found);
        if (r.is(part_end, "=") || r.is(part_end, "/=") || r.is(part_end, "<=") || r.is(part_end, ":=")) {
            size_t k = part_end + 1;
            if (k < t.size()) {
                BitExpr v = r.primary(k, t.size());
                const bool constant = v.op == Op::kBits || v.op == Op::kFill || v.op == Op::kNumber || (v.op == Op::kRef && v.steps.empty());
                if (constant && (k >= t.size() || r.operator_at(k) < 2)) out.other = std::move(v);
            }
        }
        return out;
    }
    if (from >= t.size()) return std::nullopt;
    out.what = r.whole(from, to);
    if (out.what.op != Op::kJoin) return std::nullopt;
    if (from > 1 && (r.is(from - 1, "<=") || r.is(from - 1, ":=")) && r.is(to, ";"))
        for (size_t i = from - 1; i-- > least && !r.is(i, ";");) {
            size_t k = i;
            if (!r.name(i) || (i && r.is(i - 1, "."))) continue;
            std::optional<BitExpr> e = r.ref(i, &k);
            if (e && k == from - 1) out.other = std::move(e);
        }
    return out;
}

std::string range(i64 left, i64 right, bool down) { return std::to_string(left) + (down ? " downto " : " to ") + std::to_string(right); }

}  // namespace

const BitLanguage& bits_vhdl() {
    static const BitLanguage k{at, range, true};
    return k;
}

}  // namespace blit
