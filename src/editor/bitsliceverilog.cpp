// Verilog and SystemVerilog for bitslice.hpp: the slice (data[15:8],
// data[i*8 +: 8], req.len), the concatenation ({a, 2'b10}) or the
// replication ({4{x}}) at a place, taken apart.
#include <algorithm>
#include <cctype>

#include "bitslice.hpp"

namespace blit {

namespace {

using Tok = HdlTok;
using Op = BitExpr::Op;

struct Reader {
    std::string_view src;
    const std::vector<Tok>& t;

    bool is(size_t i, std::string_view w) const { return i < t.size() && t[i].text == w; }
    bool opens(size_t i) const { return is(i, "(") || is(i, "[") || is(i, "{"); }
    size_t close_of(size_t i) const { return std::min(hdl_skip_group(t, i), t.size() - 1); }
    size_t past(size_t i) const { return opens(i) ? close_of(i) + 1 : i + 1; }
    bool name(size_t i) const { return i < t.size() && t[i].ident && !verilog_keyword(t[i].text); }

    std::string text(size_t from, size_t end) const { return end > from ? hdl_text_of(src, t, from, end - 1) : std::string(); }
    // (what it is written as, on one line)
    void place(BitExpr* e, size_t from, size_t end) const {
        if (end <= from || end > t.size()) return;
        e->off = t[from].off, e->end = t[end - 1].end, e->line = t[from].line, e->col = t[from].col;
        e->shown.clear();
        for (const char c : text(from, end)) {
            const bool blank = std::isspace(static_cast<unsigned char>(c)) != 0;
            if (!blank) e->shown += c;
            else if (!e->shown.empty() && e->shown.back() != ' ') e->shown += ' ';
        }
    }

    // A signal's name and the parts chosen of it, from t[k]; *end: past it.
    std::optional<BitExpr> ref(size_t k, size_t* end) const {
        if (!name(k)) return std::nullopt;
        const size_t from = k;
        while (is(k + 1, ":") && is(k + 2, ":") && name(k + 3)) k += 3;  // (pkg::NAME)
        BitExpr e;
        e.op = Op::kRef, e.text = t[k++].text;
        while (k < t.size()) {
            if (is(k, ".") && name(k + 1)) {
                e.steps.push_back({BitStep::Kind::kField, t[k + 1].text, {}});
                k += 2;
            } else if (is(k, "[")) {
                const size_t close = close_of(k);
                size_t cut = k + 1;
                int asked = 0;
                for (; cut < close; cut = past(cut)) {
                    if (is(cut, "?")) ++asked;
                    if (is(cut, ":") && !is(cut + 1, ":") && !is(cut - 1, ":") && asked-- == 0) break;
                }
                if (cut >= close) {
                    e.steps.push_back({BitStep::Kind::kIndex, text(k + 1, close), {}});
                } else {
                    const bool up = is(cut - 1, "+"), down = is(cut - 1, "-");
                    e.steps.push_back({up ? BitStep::Kind::kUp : down ? BitStep::Kind::kDown : BitStep::Kind::kRange, text(k + 1, up || down ? cut - 1 : cut), text(cut + 1, close)});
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

    static BitExpr number(const std::string& s) {
        BitExpr e;
        const size_t q = s.find('\'');
        std::string digits;
        for (size_t i = q == std::string::npos ? 0 : q + 1; i < s.size(); ++i)
            if (s[i] != '_' && s[i] != ' ') digits += static_cast<char>(std::tolower(static_cast<unsigned char>(s[i])));
        if (q == std::string::npos) {
            e.op = Op::kNumber, e.text = digits;
            return e;
        }
        if (digits.starts_with("s")) digits.erase(0, 1);
        if (q == 0 && digits.size() == 1) {  // ('0, '1, 'x)
            e.op = Op::kFill, e.text = digits;
            return e;
        }
        u64 size = 0;
        if (digits.size() < 2 || q == 0 || !HdlExpr::literal(std::string_view(s).substr(0, q), &size) || size == 0 || size > 4096) return e;
        const int each = digits[0] == 'h' ? 4 : digits[0] == 'o' ? 3 : digits[0] == 'b' ? 1 : 0;
        std::string bits;
        if (each) {
            for (const char c : std::string_view(digits).substr(1)) {
                const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
                for (int b = each; b-- > 0;) bits += v >= 0 ? static_cast<char>('0' + (v >> b & 1)) : c == 'x' ? 'x' : 'z';
            }
        } else {
            u64 v = 0;
            if (!HdlExpr::literal("'" + digits, &v)) return e;
            for (int b = 64; b-- > 0;) bits += static_cast<char>('0' + (v >> b & 1));
        }
        const char fill = bits[0] == 'x' || bits[0] == 'z' ? bits[0] : '0';
        const size_t n = static_cast<size_t>(size);
        bits = bits.size() >= n ? bits.substr(bits.size() - n) : std::string(n - bits.size(), fill) + bits;
        e.op = Op::kBits, e.text = std::move(bits);
        return e;
    }

    // The tokens [from, end) as one expression.
    BitExpr whole(size_t from, size_t end) const {
        size_t k = from;
        BitExpr e = choice(k, end);
        if (k != end || from >= end) e = {};
        place(&e, from, end);
        return e;
    }

    BitExpr choice(size_t& k, size_t end) const {
        BitExpr c = binary(k, end, 0);
        if (k >= end || !is(k, "?")) return c;
        BitExpr e;
        e.op = Op::kWidest;
        e.kids.push_back(choice(++k, end));
        if (k >= end || !is(k, ":")) return {};
        e.kids.push_back(choice(++k, end));
        return e;
    }

    BitExpr binary(size_t& k, size_t end, int least) const {
        BitExpr a = unary(k, end);
        while (k < end) {
            size_t len = 1;
            const int p = verilog_operator(t, k, end, &len);
            if (!p || p <= least) break;
            const bool power = is(k, "*") && len == 2;
            k += len;
            BitExpr b = binary(k, end, p), e;
            const bool one = p == 1 || p == 2 || p == 6 || p == 7;
            e.op = one ? Op::kOne : p == 8 || power ? Op::kSame : Op::kWidest;
            if (!one) e.kids.push_back(std::move(a));
            if (e.op == Op::kWidest) e.kids.push_back(std::move(b));
            a = std::move(e);
        }
        return a;
    }

    BitExpr unary(size_t& k, size_t end) const {
        if (k >= end) return {};
        const bool inverts = is(k, "~") && !is(k + 1, "&") && !is(k + 1, "|") && !is(k + 1, "^");
        if (inverts || is(k, "-") || is(k, "+")) {
            BitExpr e;
            e.op = Op::kSame;
            e.kids.push_back(unary(++k, end));
            return e;
        }
        if (is(k, "!") || is(k, "~") || is(k, "&") || is(k, "|") || is(k, "^")) {
            k += is(k, "~") || ((is(k, "^") && is(k + 1, "~"))) ? 2 : 1;
            unary(k, end);
            BitExpr e;
            e.op = Op::kOne;
            return e;
        }
        return primary(k, end);
    }

    std::vector<BitExpr> items(size_t open) const {
        std::vector<BitExpr> out;
        const size_t close = close_of(open);
        size_t from = open + 1;
        for (size_t k = open + 1; k <= close; k = k == close ? k + 1 : past(k)) {
            if (k != close && !is(k, ",")) continue;
            out.push_back(whole(from, k));
            from = k + 1;
        }
        return out;
    }

    // { ... } from its brace: side by side, or so many times over.
    BitExpr join(size_t open) const {
        BitExpr e;
        const size_t close = close_of(open);
        size_t inner = open + 1;
        while (inner < close && !is(inner, "{") && !is(inner, ",")) inner = past(inner);
        if (inner > open + 1 && is(inner, "{") && close_of(inner) + 1 == close) {
            e.op = Op::kRepeat, e.text = text(open + 1, inner);
            e.kids = items(inner);
        } else {
            e.op = Op::kJoin, e.kids = items(open);
        }
        place(&e, open, close + 1);
        return e;
    }

    BitExpr primary(size_t& k, size_t end) const {
        BitExpr e;
        const size_t from = k;
        const char c = t[k].text[0];
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '\'') {
            std::string n = t[k++].text;
            while (k < end && (t[k].text[0] == '\'' || (is(k, "?") && t[k].off == t[k - 1].end))) n += t[k++].text;  // (8 'hff, 2'b1?)
            if (n.back() == '\'' && opens(k)) {  // (4'(x); an assignment pattern '{...} says no width)
                if (is(k, "(") && n.size() > 1) {
                    e.op = Op::kSized, e.text = n.substr(0, n.size() - 1);
                    e.kids = items(k);
                }
                k = past(k);
            } else {
                e = number(n);
            }
        } else if (is(k, "(")) {
            const size_t close = close_of(k);
            BitExpr in = whole(k + 1, close);
            k = close + 1;
            if (is(k, "'") && opens(k + 1)) {  // ((W+1)'(x))
                e.op = Op::kSized, e.text = text(from, close + 1);
                k = past(k + 1);
            } else {
                e = std::move(in);
            }
        } else if (is(k, "{")) {
            e = join(k);
            k = past(k);
            if (is(k, "[")) e = {}, k = past(k);
        } else if (c == '$') {
            const std::string& f = t[k++].text;
            if (!is(k, "(")) return e;
            if (f == "$signed" || f == "$unsigned") e.op = Op::kSame, e.kids = items(k);
            k = past(k);
        } else if (std::optional<BitExpr> r = ref(k, &k)) {
            e = std::move(*r);
            if (is(k, "'") && is(k + 1, "(")) {  // (state_t'(x), W'(x))
                BitExpr sized;
                sized.op = Op::kSized, sized.text = e.text;
                e = std::move(sized);
                k = past(k + 1);
            } else if (is(k, "(")) {  // (a call)
                e = {};
                k = past(k);
            }
        } else {
            ++k;
        }
        place(&e, from, std::min(k, t.size()));
        return e;
    }
};

// A word before a name that makes it one declared here, not used.
bool declares(const std::vector<Tok>& t, size_t i) {
    if (i == 0) return true;
    const Tok& p = t[i - 1];
    static constexpr std::string_view kTypes[] = {"logic", "reg", "wire", "bit", "byte", "int", "integer", "shortint", "longint", "time", "real", "signed", "unsigned",
                                                  "tri", "var", "input", "output", "inout", "parameter", "localparam", "genvar", "module", "typedef", "import"};
    if (p.text == "]") return true;
    return p.ident && (!verilog_keyword(p.text) || std::ranges::find(kTypes, p.text) != std::end(kTypes));
}

std::optional<BitsAt> at(std::string_view src, u32 off, const BitSignal&) {
    const std::vector<Tok> t = verilog_tokens(src);
    const Reader r{src, t};
    const auto it = std::ranges::upper_bound(t, off, {}, &Tok::off);
    if (it == t.begin()) return std::nullopt;
    const size_t c = static_cast<size_t>(it - t.begin()) - 1;
    if (off >= t[c].end) return std::nullopt;
    BitsAt out;
    for (size_t i = c + 1; i-- > 0;) {
        if (r.is(i, "endmodule")) break;
        if (!r.is(i, "module") && !r.is(i, "macromodule")) continue;
        const size_t name = r.is(i + 1, "automatic") || r.is(i + 1, "static") ? i + 2 : i + 1;
        if (name < t.size()) out.module = t[name].text;
        break;
    }
    const size_t least = c > 4000 ? c - 4000 : 0;  // (no slice or concatenation is longer)

    // The braces around it, the nearest first, that are a concatenation's.
    size_t brace = t.size();
    int in = 0;
    for (size_t i = c + 1; i-- > least;) {
        const std::string& w = t[i].text;
        if (w == ";" || w == "begin" || w == "end") break;
        if (i != c && (w == ")" || w == "]" || w == "}")) ++in;
        if (w != "(" && w != "[" && w != "{") continue;
        if (in > 0) {
            --in;
            continue;
        }
        if (w != "{") continue;
        // (An enumeration's, a set's, a pattern's '{ }, a constraint's: not one.)
        const std::string before = i ? t[i - 1].text : ";";
        const bool after_name = i && (t[i - 1].ident && before != "return" && before != "else" && before != "case");
        size_t outer = i;  // (a replication's inner braces: all of it)
        for (size_t k = i; k-- > least && !r.is(k, ";");)
            if (r.is(k, "{") && r.close_of(k) > i) {
                size_t inner = k + 1;
                while (inner < i && !r.is(inner, ",") && !r.is(inner, "{")) inner = r.past(inner);
                if (inner == i && i > k + 1 && r.close_of(i) + 1 == r.close_of(k)) outer = k;
                break;
            }
        if (outer != i) {
            brace = outer;
            break;
        }
        if (before == "]" || before == "'" || before.ends_with("'") || before == ")" || before == ";" || after_name) continue;
        bool set = false;
        for (size_t k = i + 1; k < r.close_of(i); k = r.past(k)) set |= r.is(k, ";");
        if (set || r.is(i + 1, "[") || r.is(i + 1, "}")) continue;
        brace = i;
        break;
    }

    // The innermost part of a signal around it, unless the braces are nearer.
    for (size_t i = c + 1; i-- > std::max(least, brace < t.size() ? brace : least);) {
        if (r.is(i, ";")) break;
        if (!r.name(i) || (i && (r.is(i - 1, ".") || (r.is(i - 1, ":") && i > 1 && r.is(i - 2, ":"))))) continue;
        size_t end = i;
        std::optional<BitExpr> e = r.ref(i, &end);
        if (!e || e->steps.empty() || end <= c || r.is(end, "(") || declares(t, i)) continue;
        out.what = std::move(*e);
        // (What it is compared with or given, where that is a constant.)
        size_t len = 1;
        const bool given = r.is(end, "=") && !r.is(end + 1, "="), later = r.is(end, "<") && r.is(end + 1, "=");
        if (given || later || (end < t.size() && verilog_operator(t, end, t.size(), &len) == 6)) {
            size_t k = end + (given ? 1 : later ? 2 : len);
            if (k < t.size()) {
                const size_t from = k;
                BitExpr v = r.primary(k, t.size());
                size_t skip = 1;
                const int next = k < t.size() ? verilog_operator(t, k, t.size(), &skip) : 0;
                const bool constant = v.op == Op::kBits || v.op == Op::kFill || v.op == Op::kNumber || (v.op == Op::kRef && v.steps.empty());
                if (constant && k > from && !((given || later) && r.is(k, "?")) && (!next || next < 3)) out.other = std::move(v);
            }
        }
        return out;
    }
    if (brace >= t.size()) return std::nullopt;
    out.what = r.join(brace);
    // (What all of it is given to.)
    const size_t end = r.close_of(brace) + 1;
    if (brace > 1 && r.is(brace - 1, "=") && (r.is(end, ";") || r.is(end, ","))) {
        const size_t op = r.is(brace - 2, "<") ? brace - 2 : brace - 1;
        for (size_t i = op; i-- > least && !r.is(i, ";");) {
            if (!r.name(i) || (i && r.is(i - 1, "."))) continue;
            size_t k = i;
            if (std::optional<BitExpr> to = r.ref(i, &k); to && k == op) out.other = std::move(to);
        }
    }
    return out;
}

std::string range(i64 left, i64 right, bool) { return std::to_string(left) + ":" + std::to_string(right); }

}  // namespace

const BitLanguage& bits_verilog() {
    static const BitLanguage k{at, range, false};
    return k;
}

}  // namespace blit
