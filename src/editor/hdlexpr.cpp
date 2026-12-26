#include "hdlexpr.hpp"

#include <algorithm>
#include <bit>
#include <cctype>
#include <cstdio>

namespace blit {

struct HdlExpr::Node {
    enum Kind : u8 { kNum, kName, kUnary, kBinary, kCond, kIndex, kClog2 } kind = kNum;
    std::string op;  // kUnary, kBinary: the operator as written
    HdlBits value;   // kNum
    u32 name = 0;    // kName: in names_
    int a = -1, b = -1, c = -1;  // operands (kIndex: the name's node, msb, lsb or -1)
    int deep = 1;    // how many nodes are one under another, from it down
};

HdlExpr::HdlExpr() = default;
HdlExpr::~HdlExpr() = default;
HdlExpr::HdlExpr(HdlExpr&&) noexcept = default;
HdlExpr& HdlExpr::operator=(HdlExpr&&) noexcept = default;

bool HdlExpr::literal(std::string_view t, u64* out) {
    std::string s;
    for (const char c : t)
        if (c != '_') s += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (s.empty()) return false;
    int base = 10;
    std::string digits = s;
    if (const size_t q = s.find('\''); q != std::string::npos) {
        std::string rest = s.substr(q + 1);
        if (!rest.empty() && rest[0] == 's') rest.erase(0, 1);
        if (rest.empty()) return false;
        base = rest[0] == 'h' ? 16 : rest[0] == 'b' ? 2 : rest[0] == 'o' ? 8 : rest[0] == 'd' ? 10 : 0;
        if (!base) return false;
        digits = rest.substr(1);
    } else if (s.starts_with("0x")) {
        base = 16, digits = s.substr(2);
    } else if (s.starts_with("0b")) {
        base = 2, digits = s.substr(2);
    }
    if (digits.empty()) return false;
    u64 v = 0;
    for (const char c : digits) {
        const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : 99;
        if (d >= base) return false;  // (x, z, ?, or not a digit of the base)
        v = v * static_cast<u64>(base) + static_cast<u64>(d);
    }
    *out = v;
    return true;
}

// The words that hold so many bits.
static size_t words_for(u64 bits) { return static_cast<size_t>((bits + 63) / 64); }

void HdlBits::set_word(size_t i, u64 v) {
    if (i == 0) {
        low = v;
        return;
    }
    if (i > more.size()) {
        if (!v) return;
        more.resize(i);
    }
    more[i - 1] = v;
    while (!more.empty() && !more.back()) more.pop_back();
}

void HdlBits::keep(u64 bits) {
    const size_t n = words_for(bits);
    if (!n) low = 0;
    if (words() > n) more.resize(n ? n - 1 : 0);
    if (n && bits % 64 && words() == n) set_word(n - 1, word(n - 1) & ((u64{1} << (bits % 64)) - 1));
    while (!more.empty() && !more.back()) more.pop_back();
}

bool HdlBits::any() const { return low || std::ranges::any_of(more, [](u64 w) { return w != 0; }); }

std::string HdlBits::text() const {
    if (more.empty()) return std::to_string(low);
    std::string out = "0x";
    char b[24];
    for (size_t i = words(); i-- > 0;) std::snprintf(b, sizeof b, i + 1 == words() ? "%llx" : "%016llx", static_cast<unsigned long long>(word(i))), out += b;
    return out;
}

bool HdlBits::read(std::string_view binary) {
    *this = {};
    width = static_cast<u32>(binary.size());
    if (binary.empty() || binary.find_first_not_of("01") != std::string_view::npos) return false;
    for (size_t end = binary.size(), i = 0; end > 0; ++i) {
        const size_t from = end > 64 ? end - 64 : 0;
        u64 w = 0;
        for (size_t k = from; k < end; ++k) w = (w << 1) | (binary[k] == '1' ? 1u : 0u);
        if (w) set_word(i, w);
        end = from;
    }
    return true;
}

namespace {

int compare(const HdlBits& a, const HdlBits& b) {
    for (size_t i = std::max(a.words(), b.words()); i-- > 0;)
        if (a.word(i) != b.word(i)) return a.word(i) < b.word(i) ? -1 : 1;
    return 0;
}

HdlBits sum(const HdlBits& a, const HdlBits& b, u64 bits) {
    HdlBits out;
    u64 carry = 0;
    for (size_t i = 0; i < words_for(bits); ++i) {
        const u64 s = a.word(i) + b.word(i), t = s + carry;
        carry = (s < a.word(i)) || (t < s);
        out.set_word(i, t);
    }
    out.keep(bits);
    return out;
}

HdlBits flipped(const HdlBits& a, u64 bits) {
    HdlBits out;
    for (size_t i = words_for(bits); i-- > 0;) out.set_word(i, ~a.word(i));
    out.keep(bits);
    return out;
}

HdlBits negated(const HdlBits& a, u64 bits) {
    HdlBits one;
    one.low = 1;
    return sum(flipped(a, bits), one, bits);
}

HdlBits shifted(const HdlBits& a, u64 by, bool left, u64 bits) {
    HdlBits out;
    const size_t w = static_cast<size_t>(by / 64), n = std::max(words_for(bits), a.words());
    const u64 b = by % 64;
    for (size_t i = n; i-- > 0;) {
        if (left) out.set_word(i, i < w ? 0 : (a.word(i - w) << b) | (b && i > w ? a.word(i - w - 1) >> (64 - b) : 0));
        else out.set_word(i, (a.word(i + w) >> b) | (b ? a.word(i + w + 1) << (64 - b) : 0));
    }
    out.keep(bits);
    return out;
}

u64 length(const HdlBits& a) {
    for (size_t i = a.words(); i-- > 0;)
        if (a.word(i)) return i * 64 + static_cast<u64>(std::bit_width(a.word(i)));
    return 0;
}

HdlBits product(const HdlBits& a, const HdlBits& b, u64 bits) {
    HdlBits out;
    if (bits <= 64) {
        out.low = a.low * b.low;
        out.keep(bits);
        return out;
    }
    for (u64 k = 0, n = std::min(length(b), bits); k < n; ++k)
        if ((b.word(static_cast<size_t>(k / 64)) >> (k % 64)) & 1) out = sum(out, shifted(a, k, true, bits), bits);
    return out;
}

// a / b and a % b, b not 0.
void divided(const HdlBits& a, const HdlBits& b, HdlBits* q, HdlBits* r) {
    *q = *r = {};
    if (a.more.empty() && b.more.empty()) {
        q->low = a.low / b.low, r->low = a.low % b.low;
        return;
    }
    const u64 bits = a.words() * 64 + 64;
    for (u64 k = length(a); k-- > 0;) {
        *r = shifted(*r, 1, true, bits);
        r->low |= (a.word(static_cast<size_t>(k / 64)) >> (k % 64)) & 1;
        if (compare(*r, b) < 0) continue;
        *r = sum(*r, negated(b, bits), bits);
        q->set_word(static_cast<size_t>(k / 64), q->word(static_cast<size_t>(k / 64)) | (u64{1} << (k % 64)));
    }
}

// A literal with all its bits, and its width (8'hff: 8).
bool literal_bits(std::string_view text, HdlBits* out) {
    if (u64 v = 0; !HdlExpr::literal(text, &v)) return false;
    std::string s;
    for (const char c : text)
        if (c != '_') s += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    *out = {};
    u64 base = 10;
    u64 width = 0;
    size_t at = 0;
    if (const size_t q = s.find('\''); q != std::string::npos) {
        for (size_t i = 0; i < q && width <= 1u << 20; ++i) width = width * 10 + static_cast<u64>(s[i] >= '0' && s[i] <= '9' ? s[i] - '0' : 0);
        at = q + 1;
        if (s[at] == 's') ++at;
        base = s[at] == 'h' ? 16 : s[at] == 'b' ? 2 : s[at] == 'o' ? 8 : 10;
        ++at;
    } else if (s.starts_with("0x") || s.starts_with("0b")) {
        base = s[1] == 'x' ? 16 : 2, at = 2;
    }
    if (width > 1u << 20) return false;
    HdlBits digit, ten;
    ten.low = base;
    for (; at < s.size(); ++at) {
        digit.low = static_cast<u64>(s[at] <= '9' ? s[at] - '0' : s[at] - 'a' + 10);
        const u64 bits = out->words() * 64 + 64;
        *out = sum(out->more.empty() && out->low < (u64{1} << 59) ? product(*out, ten, 64) : product(*out, ten, bits), digit, bits);
    }
    if (width) out->keep(width), out->width = static_cast<u32>(width);
    return true;
}

struct Lexer {
    std::string_view s;
    size_t i = 0;
    std::string tok;  // the token at hand ("" at the end)
    bool word = false, number = false;

    void next() {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        tok.clear();
        word = number = false;
        if (i >= s.size()) return;
        const char c = s[i];
        auto ident = [](char x) { return std::isalnum(static_cast<unsigned char>(x)) || x == '_' || x == '$'; };
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '\'') {
            const size_t from = i++;
            while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_' || s[i] == '\'' || s[i] == '?')) ++i;
            tok = s.substr(from, i - from), number = true;
            return;
        }
        if (std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '$' || c == '\\') {
            // (a name, dotted: u_rx.state; an escaped one to the next space)
            const size_t from = i++;
            if (c == '\\')
                while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i]))) ++i;
            while (i < s.size() && (ident(s[i]) || (s[i] == '.' && i + 1 < s.size() && ident(s[i + 1])))) ++i;
            tok = s.substr(from, i - from), word = true;
            return;
        }
        for (const std::string_view op : {"===", "!==", "**", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||"})
            if (s.substr(i).starts_with(op)) {
                tok = op, i += op.size();
                return;
            }
        tok = std::string(1, c), ++i;
    }
};

int precedence(std::string_view op) {
    if (op == "||") return 1;
    if (op == "&&") return 2;
    if (op == "|") return 3;
    if (op == "^") return 4;
    if (op == "&") return 5;
    if (op == "==" || op == "!=" || op == "===" || op == "!==") return 6;
    if (op == "<" || op == "<=" || op == ">" || op == ">=") return 7;
    if (op == "<<" || op == ">>") return 8;
    if (op == "+" || op == "-") return 9;
    if (op == "*" || op == "/" || op == "%") return 10;
    if (op == "**") return 11;
    return 0;
}

constexpr int kDeepest = 400;

}  // namespace

bool HdlExpr::parse(std::string_view text, std::string* why) {
    nodes_.clear();
    names_.clear();
    root_ = -1;
    Lexer lx;
    lx.s = text;
    lx.next();
    std::string err;
    auto node = [](Node::Kind k, const std::string& op = {}) {
        Node n;
        n.kind = k, n.op = op;
        return n;
    };
    // (Reading it and working it out both go down it by calls: an expression too deep for a thread's stack is not read.)
    int open = 0;
    bool deep = false;
    struct Level {
        int& n;
        explicit Level(int& of) : n(of) { ++n; }
        ~Level() { --n; }
    };
    auto add = [&](Node n) {
        for (const int k : {n.a, n.b, n.c})
            if (k >= 0) n.deep = std::max(n.deep, nodes_[static_cast<size_t>(k)].deep + 1);
        if (n.deep > kDeepest) deep = true, err = "it is nested too deeply";
        nodes_.push_back(std::move(n));
        return static_cast<int>(nodes_.size() - 1);
    };
    std::function<int(int)> binary;
    std::function<int()> unary = [&]() -> int {
        if (!err.empty()) return -1;
        const Level level(open);
        if (open > kDeepest) return deep = true, err = "it is nested too deeply", -1;
        if (lx.tok == "!" || lx.tok == "~" || lx.tok == "-" || lx.tok == "+") {
            Node n = node(Node::kUnary, lx.tok);
            lx.next();
            n.a = unary();
            return add(std::move(n));
        }
        if (lx.tok == "(") {
            lx.next();
            const int in = binary(0);
            if (lx.tok != ")") return err = "a ( with no )", -1;
            lx.next();
            return in;
        }
        if (lx.number) {
            Node n = node(Node::kNum);
            if (!literal_bits(lx.tok, &n.value)) return err = "not a number: " + lx.tok, -1;
            lx.next();
            return add(std::move(n));
        }
        if (lx.word) {
            if (lx.tok == "$clog2") {
                lx.next();
                if (lx.tok != "(") return err = "$clog2 without (", -1;
                lx.next();
                Node n = node(Node::kClog2);
                n.a = binary(0);
                if (lx.tok != ")") return err = "$clog2( with no )", -1;
                lx.next();
                return add(std::move(n));
            }
            Node n = node(Node::kName);
            const auto it = std::ranges::find(names_, lx.tok);
            n.name = static_cast<u32>(it - names_.begin());
            if (it == names_.end()) names_.push_back(lx.tok);
            lx.next();
            int at = add(std::move(n));
            if (lx.tok == "[") {  // (a bit, or bits msb:lsb)
                lx.next();
                Node ix = node(Node::kIndex);
                ix.a = at;
                ix.b = binary(0);
                if (lx.tok == ":") {
                    lx.next();
                    ix.c = binary(0);
                }
                if (lx.tok != "]") return err = "a [ with no ]", -1;
                lx.next();
                at = add(std::move(ix));
            }
            return at;
        }
        return err = lx.tok.empty() ? "it ends too soon" : "not expected: " + lx.tok, -1;
    };
    binary = [&](int least) -> int {
        const Level level(open);
        int left = unary();
        while (err.empty()) {
            if (lx.tok == "?" && least == 0) {
                lx.next();
                Node n = node(Node::kCond);
                n.a = left;
                n.b = binary(0);
                if (lx.tok != ":") return err = "a ? with no :", -1;
                lx.next();
                n.c = binary(0);
                left = add(std::move(n));
                continue;
            }
            const int p = precedence(lx.tok);
            if (!p || p < least) break;
            Node n = node(Node::kBinary, lx.tok);
            lx.next();
            n.a = left;
            n.b = binary(p + 1);
            left = add(std::move(n));
        }
        return left;
    };
    root_ = binary(0);
    if (err.empty() && !lx.tok.empty()) err = "not expected: " + lx.tok;
    if (deep) err = "it is nested too deeply";  // (not what was then found missing after it)
    if (!err.empty()) {
        if (why) *why = err;
        nodes_.clear(), names_.clear(), root_ = -1;
        return false;
    }
    return true;
}

// One working out: the names' values, each asked for once, and how wide what is worked out is.
struct HdlExpr::Work {
    const std::vector<Node>& nodes;
    struct Known {
        HdlBits value;
        bool known = false;
    };
    std::vector<Known> names;

    // How wide operands are together: as the widest that has a width; or, with
    // one that has none among them, 64 bits and more, as + and * need.
    struct Size {
        u32 sized = 0, need = 0;
        bool loose = false;
        u64 bits() const { return loose ? std::max<u64>(64, words_for(std::max(sized, need)) * 64) : sized; }
        Size with(const Size& o) const { return {std::max(sized, o.sized), std::max(need, o.need), loose || o.loose}; }
    };
    static Size size_of(const HdlBits& v) { return v.width ? Size{v.width, 0, false} : Size{0, static_cast<u32>(v.words() * 64), true}; }

    const Node* node(int at) const { return at < 0 || static_cast<size_t>(at) >= nodes.size() ? nullptr : &nodes[static_cast<size_t>(at)]; }

    static bool one_bit(const std::string& op) {
        return op == "&&" || op == "||" || op == "==" || op == "!=" || op == "===" || op == "!==" || op == "<" || op == "<=" || op == ">" || op == ">=";
    }

    // The bits a select takes, from its signal's lowest: false where they are not known.
    bool select(const Node& n, const HdlBits& of, u64* low, u64* count) {
        HdlBits b, c;
        if (!self(n.b, &b) || (n.c >= 0 && !self(n.c, &c)) || !b.more.empty() || !c.more.empty() || b.low > INT32_MAX || c.low > INT32_MAX) return false;
        const i64 hi = static_cast<i64>(b.low), lo = n.c < 0 ? hi : static_cast<i64>(c.low);
        const auto place = [&](i64 i) { return !of.ranged ? i : of.left >= of.right ? i - of.right : of.right - i; };
        if (place(lo) < 0 || place(hi) < place(lo)) return false;
        *low = static_cast<u64>(place(lo)), *count = static_cast<u64>(place(hi) - place(lo)) + 1;
        if (of.width) return *low + *count <= of.width;
        *count = std::min<u64>(*count, 64);  // (a number with no width: 0 above what it has)
        return *low < of.words() * 64;
    }

    Size size(int at) {
        const Node* n = node(at);
        if (!n) return {};
        switch (n->kind) {
            case Node::kNum: return size_of(n->value);
            case Node::kName: return size_of(names[n->name].value);
            case Node::kClog2: return {0, 64, true};
            case Node::kIndex: {
                u64 low = 0, count = 1;
                const Node* of = node(n->a);
                if (n->c < 0 || !of || !select(*n, names[of->name].value, &low, &count)) return {1, 0, false};
                return {static_cast<u32>(count), 0, false};
            }
            case Node::kUnary: return n->op == "!" ? Size{1, 0, false} : size(n->a);
            case Node::kCond: return size(n->b).with(size(n->c));
            case Node::kBinary: return one_bit(n->op) ? Size{1, 0, false} : n->op == "<<" || n->op == ">>" || n->op == "**" ? size(n->a) : size(n->a).with(size(n->b));
        }
        return {};
    }

    // Of its own width; and as wide as what it is an operand of.
    bool self(int at, HdlBits* v) { return go(at, size(at), v); }

    bool go(int at, const Size& s, HdlBits* v) {
        const Node* n = node(at);
        if (!n) return false;
        *v = {};
        switch (n->kind) {
            case Node::kNum: *v = n->value; return true;
            case Node::kName: *v = names[n->name].value; return names[n->name].known;
            case Node::kClog2: {
                HdlBits a;
                if (!self(n->a, &a)) return false;
                if (!a.any()) return true;
                HdlBits one;
                one.low = 1;
                const u64 bits = a.words() * 64;
                v->low = length(sum(a, negated(one, bits), bits));
                return true;
            }
            case Node::kIndex: {
                const Node* of = node(n->a);
                u64 low = 0, count = 0;
                if (!of || !names[of->name].known || !select(*n, names[of->name].value, &low, &count)) return false;
                *v = shifted(names[of->name].value, low, false, count);
                return true;
            }
            case Node::kUnary: {
                HdlBits a;
                if (n->op == "!") {
                    if (!self(n->a, &a)) return false;
                    v->low = !a.any();
                    return true;
                }
                if (!go(n->a, s, &a)) return false;
                *v = n->op == "~" ? flipped(a, s.sized ? s.sized : s.bits()) : n->op == "-" ? negated(a, s.bits()) : std::move(a);
                return true;
            }
            case Node::kCond: {
                HdlBits a;
                return self(n->a, &a) && go(a.any() ? n->b : n->c, s, v);
            }
            case Node::kBinary: return binary(*n, s, v);
        }
        return false;
    }

    bool binary(const Node& n, const Size& s, HdlBits* v) {
        const std::string& op = n.op;
        HdlBits a, b;
        // (|| and && known where one side settles it: x || 1 is 1)
        if (op == "||" || op == "&&") {
            const bool ka = self(n.a, &a), kb = self(n.b, &b), either = op == "||";
            const bool settled = (ka && a.any() == either) || (kb && b.any() == either);
            v->low = settled ? either : !either;
            return settled || (ka && kb);
        }
        if (one_bit(op)) {
            const Size both = size(n.a).with(size(n.b));
            if (!go(n.a, both, &a) || !go(n.b, both, &b)) return false;
            const int c = compare(a, b);
            v->low = op == "<" ? c < 0 : op == "<=" ? c <= 0 : op == ">" ? c > 0 : op == ">=" ? c >= 0 : op == "==" || op == "===" ? c == 0 : c != 0;
            return true;
        }
        const u64 bits = s.bits();
        if (op == "<<" || op == ">>" || op == "**") {
            if (!go(n.a, s, &a) || !self(n.b, &b)) return false;
            const bool far = !b.more.empty() || b.low >= bits;
            if (op != "**") {
                if (!far) *v = shifted(a, b.low, op == "<<", bits);
                return true;
            }
            // (2 ** 64 and more: 0, as 64 bits hold it; an odd number's, not worked out)
            v->low = 1;
            if ((!b.more.empty() || b.low > bits) && (a.low & 1)) return a.low == 1 && a.more.empty();
            for (u64 i = 0; i < std::min(b.more.empty() ? b.low : bits, bits) && v->any(); ++i) *v = product(*v, a, bits);
            return true;
        }
        if (!go(n.a, s, &a) || !go(n.b, s, &b)) return false;
        if (op == "+") *v = sum(a, b, bits);
        else if (op == "-") *v = sum(a, negated(b, bits), bits);
        else if (op == "*") *v = product(a, b, bits);
        else if (op == "/" || op == "%") {
            if (!b.any()) return false;
            HdlBits q, r;
            divided(a, b, &q, &r);
            *v = op == "/" ? std::move(q) : std::move(r);
        } else {
            for (size_t i = std::max(a.words(), b.words()); i-- > 0;) v->set_word(i, op == "&" ? a.word(i) & b.word(i) : op == "|" ? a.word(i) | b.word(i) : a.word(i) ^ b.word(i));
            return op == "&" || op == "|" || op == "^";
        }
        return true;
    }
};

bool HdlExpr::eval_bits(const BitsLookup& lookup, HdlBits* out, u32 into) const {
    Work w{nodes_, std::vector<Work::Known>(names_.size())};
    for (size_t i = 0; i < names_.size(); ++i) w.names[i].known = lookup(names_[i], &w.names[i].value);
    Work::Size s = w.size(root_);
    s.sized = std::max(s.sized, into);
    const bool known = w.go(root_, s, out);
    out->width = s.sized, out->ranged = false;
    return known;
}

bool HdlExpr::eval(const Lookup& lookup, u64* out) const {
    Work w{nodes_, std::vector<Work::Known>(names_.size())};
    for (size_t i = 0; i < names_.size(); ++i) w.names[i].known = lookup(names_[i], &w.names[i].value.low);
    // (A constant, which goes into 64 bits: 8'd255 + 8'd1 is 256.)
    Work::Size s = w.size(root_);
    s.loose = true;
    HdlBits v;
    if (!w.go(root_, s, &v)) return false;
    *out = v.low;
    return true;
}

bool HdlExpr::selects_there(const BitsLookup& lookup, std::string* why) const {
    Work w{nodes_, std::vector<Work::Known>(names_.size())};
    for (size_t i = 0; i < names_.size(); ++i) lookup(names_[i], &w.names[i].value);  // (their widths: none of them is known here)
    for (const Node& n : nodes_) {
        if (n.kind != Node::kIndex) continue;
        const std::string& name = names_[nodes_[static_cast<size_t>(n.a)].name];
        const HdlBits& of = w.names[nodes_[static_cast<size_t>(n.a)].name].value;
        HdlBits b, c;
        u64 low = 0, count = 0;
        if (!of.width || !w.self(n.b, &b) || (n.c >= 0 && !w.self(n.c, &c)) || w.select(n, of, &low, &count)) continue;
        const i64 left = of.ranged ? of.left : static_cast<i64>(of.width) - 1, right = of.ranged ? of.right : 0;
        return *why = name + " has no [" + std::to_string(b.low) + (n.c < 0 ? std::string() : ":" + std::to_string(c.low)) + "]: it is [" + std::to_string(left) + ":" + std::to_string(right) + "]", false;
    }
    return true;
}

}  // namespace blit
