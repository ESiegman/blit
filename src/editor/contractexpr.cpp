#include "contractexpr.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace blit {

namespace {

struct Value {
    enum Kind : u8 { kUnknown, kInt, kReal, kNotNull, kText } kind = kUnknown;  // (kNotNull: some address)
    i64 n = 0;
    double d = 0;
    std::string text;

    std::optional<bool> truth() const {
        switch (kind) {
            case kInt: return n != 0;
            case kReal: return d != 0;
            case kNotNull:
            case kText: return true;
            default: return std::nullopt;
        }
    }
    bool number() const { return kind == kInt || kind == kReal; }
    double real() const { return kind == kInt ? static_cast<double>(n) : d; }
};
Value whole(i64 n) { return {Value::kInt, n, 0, {}}; }
Value truth(std::optional<bool> b) { return b ? whole(*b) : Value{}; }

struct Tok {
    enum Kind : u8 { kName, kNumber, kChar, kText, kMark, kEnd } kind = kEnd;
    std::string s;
};

std::vector<Tok> lex(std::string_view t) {
    std::vector<Tok> out;
    const auto name = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; };
    for (size_t i = 0; i < t.size();) {
        const char c = t[i];
        if (std::isspace(static_cast<unsigned char>(c))) {
            ++i;
        } else if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && i + 1 < t.size() && std::isdigit(static_cast<unsigned char>(t[i + 1])))) {
            size_t e = i;
            const bool hex = t.substr(i).starts_with("0x") || t.substr(i).starts_with("0X");
            while (e < t.size() && (name(t[e]) || t[e] == '.' || t[e] == '\'' || ((t[e] == '+' || t[e] == '-') && !hex && (t[e - 1] == 'e' || t[e - 1] == 'E')))) ++e;
            std::string s(t.substr(i, e - i));
            std::erase(s, '\'');
            out.push_back({Tok::kNumber, std::move(s)});
            i = e;
        } else if (name(c)) {
            size_t e = i;
            while (e < t.size() && (name(t[e]) || (t.substr(e).starts_with("::") && e + 2 < t.size() && name(t[e + 2])))) e += t[e] == ':' ? 2 : 1;
            out.push_back({Tok::kName, std::string(t.substr(i, e - i))});
            i = e;
        } else if (c == '"' || c == '\'') {
            std::string s;
            size_t e = i + 1;
            for (; e < t.size() && t[e] != c; ++e) {
                if (t[e] == '\\' && e + 1 < t.size()) {
                    ++e;
                    s += t[e] == 'n' ? '\n' : t[e] == 't' ? '\t' : t[e] == '0' ? '\0' : t[e];
                } else {
                    s += t[e];
                }
            }
            out.push_back({c == '"' ? Tok::kText : Tok::kChar, std::move(s)});
            i = e + 1;
        } else {
            size_t n = 1;
            for (const std::string_view m : {"&&", "||", "==", "!=", "<=", ">=", "<<", ">>", "->"})
                if (t.substr(i).starts_with(m)) n = 2;
            out.push_back({Tok::kMark, std::string(t.substr(i, n))});
            i += n;
        }
    }
    out.push_back({});
    return out;
}

class Eval {
public:
    Eval(std::string_view text, const ContractNames& names, const ContractNames& constants, int deep = 0) : toks_(lex(text)), names_(names), constants_(constants), deep_(deep) {}
    // (`whole`: it was an expression to its end.)
    Value run(bool* ended) {
        const Value v = choice();
        *ended = !bad_ && toks_[i_].kind == Tok::kEnd && i_ > 0;
        return v;
    }
    bool compared = false;  // a comparison or a logical operator was seen

private:
    const std::string& s() const { return toks_[i_].s; }
    bool mark(std::string_view m) const { return toks_[i_].kind == Tok::kMark && toks_[i_].s == m; }
    bool take(std::string_view m) {
        if (!mark(m)) return false;
        ++i_;
        return true;
    }
    void past(char open, char close) {  // (at the token after the one that opened)
        int depth = 1;
        for (; toks_[i_].kind != Tok::kEnd; ++i_) {
            if (toks_[i_].kind != Tok::kMark) continue;
            if (s()[0] == open) ++depth;
            else if (s()[0] == close && --depth == 0) return void(++i_);
        }
        bad_ = true;
    }

    Value choice() {
        const Value c = either();
        if (!take("?")) return c;
        const Value a = choice();
        if (!take(":")) bad_ = true;
        const Value b = choice();
        const auto t = c.truth();
        return !t ? Value{} : *t ? a : b;
    }
    bool word(std::string_view w) {
        if (toks_[i_].kind != Tok::kName || s() != w) return false;
        ++i_;
        return true;
    }
    Value either() {
        Value a = both();
        while (take("||") || word("or")) {
            compared = true;
            const auto x = a.truth(), y = both().truth();
            a = (x && *x) || (y && *y) ? whole(1) : x && y ? whole(0) : Value{};
        }
        return a;
    }
    Value both() {
        Value a = binary(0);
        while (take("&&") || word("and")) {
            compared = true;
            const auto x = a.truth(), y = binary(0).truth();
            a = (x && !*x) || (y && !*y) ? whole(0) : x && y ? whole(1) : Value{};
        }
        return a;
    }
    // The other operators, loosest first.
    Value binary(size_t level) {
        static constexpr std::string_view kLevels[][4] = {{"|"}, {"^"}, {"&"}, {"==", "!="}, {"<", ">", "<=", ">="}, {"<<", ">>"}, {"+", "-"}, {"*", "/", "%"}};
        if (level == std::size(kLevels)) return unary();
        Value a = binary(level + 1);
        for (;;) {
            std::string_view op;
            for (const std::string_view o : kLevels[level])
                if (!o.empty() && mark(o)) op = o;
            if (op.empty() || bad_) return a;
            ++i_;
            if (level == 3 || level == 4) compared = true;
            a = apply(op, a, binary(level + 1));
        }
    }
    static Value apply(std::string_view op, const Value& a, const Value& b) {
        const bool address = a.kind == Value::kNotNull || a.kind == Value::kText || b.kind == Value::kNotNull || b.kind == Value::kText;
        if (address) {  // (an address is not null; nothing else is known of it)
            const Value& other = a.kind == Value::kNotNull || a.kind == Value::kText ? b : a;
            if ((op == "==" || op == "!=") && other.kind == Value::kInt && other.n == 0) return whole(op == "!=");
            return {};
        }
        if (!a.number() || !b.number()) return {};
        const bool ints = a.kind == Value::kInt && b.kind == Value::kInt;
        if (op == "==") return whole(ints ? a.n == b.n : !(a.real() < b.real() || a.real() > b.real()));
        if (op == "!=") return whole(ints ? a.n != b.n : a.real() < b.real() || a.real() > b.real());
        if (op == "<") return whole(ints ? a.n < b.n : a.real() < b.real());
        if (op == ">") return whole(ints ? a.n > b.n : a.real() > b.real());
        if (op == "<=") return whole(ints ? a.n <= b.n : a.real() <= b.real());
        if (op == ">=") return whole(ints ? a.n >= b.n : a.real() >= b.real());
        if (!ints) {
            if (op == "+") return {Value::kReal, 0, a.real() + b.real(), {}};
            if (op == "-") return {Value::kReal, 0, a.real() - b.real(), {}};
            if (op == "*") return {Value::kReal, 0, a.real() * b.real(), {}};
            if (op == "/" && b.truth().value_or(false)) return {Value::kReal, 0, a.real() / b.real(), {}};
            return {};
        }
        i64 r = 0;
        if (op == "+") return __builtin_add_overflow(a.n, b.n, &r) ? Value{} : whole(r);
        if (op == "-") return __builtin_sub_overflow(a.n, b.n, &r) ? Value{} : whole(r);
        if (op == "*") return __builtin_mul_overflow(a.n, b.n, &r) ? Value{} : whole(r);
        if (op == "|") return whole(a.n | b.n);
        if (op == "^") return whole(a.n ^ b.n);
        if (op == "&") return whole(a.n & b.n);
        if (op == "/" || op == "%") return b.n == 0 || b.n == -1 ? Value{} : whole(op == "/" ? a.n / b.n : a.n % b.n);
        if (b.n < 0 || b.n > 62 || a.n < 0) return {};
        if (op == ">>") return whole(a.n >> b.n);
        return a.n > (INT64_MAX >> b.n) ? Value{} : whole(a.n << b.n);
    }
    Value unary() {
        if (++depth_ > 200) return bad_ = true, Value{};
        Value v = unary_();
        --depth_;
        return v;
    }
    Value unary_() {
        if (take("!") || word("not")) {
            compared = true;
            const auto t = unary().truth();
            return truth(t ? std::optional(!*t) : t);
        }
        if (take("-")) {
            const Value v = unary();
            return v.kind == Value::kInt && v.n != INT64_MIN ? whole(-v.n) : v.kind == Value::kReal ? Value{Value::kReal, 0, -v.d, {}} : Value{};
        }
        if (take("+")) return unary();
        if (take("~")) {
            const Value v = unary();
            return v.kind == Value::kInt ? whole(~v.n) : Value{};
        }
        if (take("*")) return unary(), Value{};
        if (take("&")) return unary(), Value{Value::kNotNull, 0, 0, {}};
        return after(first());
    }
    // `.member`, `[i]`, `(...)` after a value: unknown, but for what a string literal says of itself.
    Value after(Value v) {
        for (;;) {
            if (take("(")) {
                past('(', ')');
                v = {};
            } else if (take("[")) {
                past('[', ']');
                v = {};
            } else if (mark(".") || mark("->")) {
                ++i_;
                if (toks_[i_].kind != Tok::kName) return bad_ = true, Value{};
                const std::string m = s();
                ++i_;
                if (v.kind == Value::kText && mark("(") && toks_[i_ + 1].kind == Tok::kMark && toks_[i_ + 1].s == ")" && (m == "empty" || m == "size" || m == "length")) {
                    i_ += 2;
                    v = whole(m == "empty" ? v.text.empty() : static_cast<i64>(v.text.size()));
                } else {
                    v = {};
                }
            } else {
                return v;
            }
        }
    }
    Value first() {
        const Tok t = toks_[i_];
        switch (t.kind) {
            case Tok::kEnd: return bad_ = true, Value{};
            case Tok::kNumber: return ++i_, number(t.s);
            case Tok::kChar: return ++i_, t.s.size() == 1 ? whole(t.s[0]) : Value{};
            case Tok::kText: return ++i_, Value{Value::kText, 0, 0, t.s};
            case Tok::kName: break;
            case Tok::kMark: {
                if (!take("(")) return bad_ = true, Value{};
                const Value v = choice();
                if (!take(")")) bad_ = true;
                // ((T*)0: a cast. What it is of is what counts.)
                if ((toks_[i_].kind == Tok::kName && s() != "and" && s() != "or") || toks_[i_].kind == Tok::kNumber) return unary();
                return v;
            }
        }
        ++i_;
        if (t.s == "true") return whole(1);
        if (t.s == "false" || t.s == "nullptr" || t.s == "NULL") return whole(0);
        if (t.s == "sizeof" && take("(")) return past('(', ')'), Value{};
        std::optional<std::string> given = names_ ? names_(t.s) : std::nullopt;
        if (!given && constants_) given = constants_(t.s);
        if (!given || given->empty() || deep_ > 4) return {};
        bool ended = false;
        Value v = Eval(*given, constants_, {}, deep_ + 1).run(&ended);
        return ended ? v : Value{};
    }
    static Value number(const std::string& s) {
        const bool hex = s.starts_with("0x") || s.starts_with("0X"), bin = s.starts_with("0b") || s.starts_with("0B");
        if (!hex && s.find_first_of(".eE") != std::string::npos) return {Value::kReal, 0, std::strtod(s.c_str(), nullptr), {}};
        char* end = nullptr;
        const unsigned long long n = std::strtoull(s.c_str() + (bin ? 2 : 0), &end, bin ? 2 : 0);
        const std::string_view rest = end;
        if (rest.find_first_not_of("uUlLzZ") != std::string_view::npos || n > static_cast<unsigned long long>(INT64_MAX)) return {};
        return whole(static_cast<i64>(n));
    }

    std::vector<Tok> toks_;
    const ContractNames names_, constants_;
    int deep_ = 0, depth_ = 0;
    size_t i_ = 0;
    bool bad_ = false;
};

}  // namespace

std::optional<bool> contract_holds(std::string_view condition, const ContractNames& names, const ContractNames& constants) {
    bool ended = false;
    const Value v = Eval(condition, names, constants).run(&ended);
    return ended ? v.truth() : std::nullopt;
}

bool contract_condition(std::string_view text, const std::function<bool(std::string_view)>& known) {
    bool all = true, ended = false;
    const ContractNames ask = [&](std::string_view n) -> std::optional<std::string> {
        all = all && known(n);
        return std::nullopt;
    };
    Eval e(text, ask, {});
    (void)e.run(&ended);
    return ended && all && e.compared;
}

}  // namespace blit
