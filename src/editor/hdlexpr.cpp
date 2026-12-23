#include "hdlexpr.hpp"

#include <algorithm>
#include <cctype>

namespace blit {

struct HdlExpr::Node {
    enum Kind : u8 { kNum, kName, kUnary, kBinary, kCond, kIndex, kClog2 } kind = kNum;
    std::string op;  // kUnary, kBinary: the operator as written
    u64 value = 0;   // kNum
    u32 name = 0;    // kName: in names_
    int a = -1, b = -1, c = -1;  // operands (kIndex: the name's node, msb, lsb or -1)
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

namespace {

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
    auto add = [&](Node n) {
        nodes_.push_back(std::move(n));
        return static_cast<int>(nodes_.size() - 1);
    };
    std::function<int(int)> binary;
    std::function<int()> unary = [&]() -> int {
        if (!err.empty()) return -1;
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
            if (!literal(lx.tok, &n.value)) return err = "not a number: " + lx.tok, -1;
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
    if (!err.empty()) {
        if (why) *why = err;
        nodes_.clear(), names_.clear(), root_ = -1;
        return false;
    }
    return true;
}

bool HdlExpr::eval(const Lookup& lookup, u64* out) const {
    std::function<bool(int, u64*)> go = [&](int at, u64* v) -> bool {
        if (at < 0 || static_cast<size_t>(at) >= nodes_.size()) return false;
        const Node& n = nodes_[static_cast<size_t>(at)];
        u64 a = 0, b = 0, c = 0;
        switch (n.kind) {
            case Node::kNum: *v = n.value; return true;
            case Node::kName: return lookup(names_[n.name], v);
            case Node::kClog2: {
                if (!go(n.a, &a)) return false;
                u64 r = 0;
                while ((u64{1} << r) < a && r < 64) ++r;
                *v = r;
                return true;
            }
            case Node::kIndex: {
                if (!go(n.a, &a) || !go(n.b, &b)) return false;
                if (n.c < 0) c = b;
                else if (!go(n.c, &c)) return false;
                if (b < c || c >= 64) return false;
                const u64 bits = std::min<u64>(b - c + 1, 64);
                *v = (a >> c) & (bits == 64 ? ~0ull : (u64{1} << bits) - 1);
                return true;
            }
            case Node::kUnary: {
                if (!go(n.a, &a)) return false;
                *v = n.op == "!" ? !a : n.op == "~" ? ~a : n.op == "-" ? 0 - a : a;
                return true;
            }
            case Node::kCond: {
                if (!go(n.a, &a)) return false;
                return go(a ? n.b : n.c, v);
            }
            case Node::kBinary: {
                const std::string& op = n.op;
                // (|| and && known where one side settles it: x || 1 is 1)
                if (op == "||" || op == "&&") {
                    const bool ka = go(n.a, &a), kb = go(n.b, &b);
                    if (op == "||" && ((ka && a) || (kb && b))) return *v = 1, true;
                    if (op == "&&" && ((ka && !a) || (kb && !b))) return *v = 0, true;
                    if (!ka || !kb) return false;
                    *v = op == "||" ? (a || b) : (a && b);
                    return true;
                }
                if (!go(n.a, &a) || !go(n.b, &b)) return false;
                if (op == "+") *v = a + b;
                else if (op == "-") *v = a - b;
                else if (op == "*") *v = a * b;
                else if (op == "**") {
                    *v = 1;
                    for (u64 i = 0; i < b && *v && i < 64; ++i) *v *= a;  // (2 ** 64 and more: 0, as 64 bits hold it)
                    if (b > 64 && a % 2) return a == 1;
                } else if (op == "/" || op == "%") {
                    if (!b) return false;
                    *v = op == "/" ? a / b : a % b;
                } else if (op == "<<") *v = b >= 64 ? 0 : a << b;
                else if (op == ">>") *v = b >= 64 ? 0 : a >> b;
                else if (op == "<") *v = a < b;
                else if (op == "<=") *v = a <= b;
                else if (op == ">") *v = a > b;
                else if (op == ">=") *v = a >= b;
                else if (op == "==" || op == "===") *v = a == b;
                else if (op == "!=" || op == "!==") *v = a != b;
                else if (op == "&") *v = a & b;
                else if (op == "|") *v = a | b;
                else if (op == "^") *v = a ^ b;
                else return false;
                return true;
            }
        }
        return false;
    };
    return go(root_, out);
}

}  // namespace blit
