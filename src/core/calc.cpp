#include "calc.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <numbers>

namespace blit {

int number_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 99;
}

namespace {

bool word_char(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '\''; }

// What may stand between digits: ' and _ with a digit after it, one of
// them alone (C's '), or as many _ as wanted after the first (Verilog's).
enum class Between : u8 { kEither, kC, kVerilog };

// Digits of a base from `i`: their value, how many and how they are
// written, into *n; where they end.
size_t digits(std::string_view s, size_t i, int base, Between between, NumberLit* n) {
    n->value = 0;
    n->first = i, n->count = 0;
    n->too_large = n->upper = n->grouped = false;
    for (; i < s.size(); ++i) {
        const char c = s[i];
        const bool sep = between == Between::kVerilog ? c == '_' : (c == '\'' || (c == '_' && between == Between::kEither)) && i + 1 < s.size() && number_digit(s[i + 1]) < base;
        if (sep && n->count) {
            n->grouped = true;
            continue;
        }
        const int d = number_digit(c);
        if (d >= base) break;
        const bool more = __builtin_mul_overflow(n->value, static_cast<u64>(base), &n->value);
        n->too_large = __builtin_add_overflow(n->value, static_cast<u64>(d), &n->value) || more || n->too_large;
        n->upper = n->upper || (c >= 'A' && c <= 'F');
        ++n->count;
    }
    return i;
}

// A literal that starts at s[i] (a digit, or Verilog's ' after a width).
bool read_literal(std::string_view s, size_t i, NumberLit* n, bool c_octal, Between between = Between::kEither) {
    const size_t start = i;
    n->start = start;
    n->suffix.clear();
    n->width.clear();
    n->verilog = n->is_float = false;
    // Verilog: [width]'[s]{h,d,b,o}digits.
    size_t w = i;
    while (w < s.size() && s[w] >= '0' && s[w] <= '9') ++w;
    if (w < s.size() && s[w] == '\'') {
        size_t k = w + 1;
        if (k < s.size() && (s[k] == 's' || s[k] == 'S')) ++k;
        if (k < s.size()) {
            const char b = static_cast<char>(s[k] | 0x20);
            const int base = b == 'h' ? 16 : b == 'd' ? 10 : b == 'b' ? 2 : b == 'o' ? 8 : 0;
            if (base) {
                const size_t e = digits(s, k + 1, base, between, n);
                if (n->count) {
                    n->width = std::string(s.substr(i, w - i));
                    n->verilog = true;
                    n->base = base;
                    n->end = e;
                    n->suffix = std::string(s.substr(w, k + 1 - w));  // ('h, 'sh: the marks between width and digits)
                    return true;
                }
            }
        }
    }
    if (i >= s.size() || s[i] < '0' || s[i] > '9') return false;
    int base = 10;
    size_t from = i;
    if (s[i] == '0' && i + 1 < s.size()) {
        const char x = static_cast<char>(s[i + 1] | 0x20);
        if (x == 'x') base = 16, from = i + 2;
        else if (x == 'b' && i + 2 < s.size() && number_digit(s[i + 2]) < 2) base = 2, from = i + 2;
        else if (x == 'o') base = 8, from = i + 2;
        else if (c_octal && s[i + 1] >= '0' && s[i + 1] <= '7') base = 8, from = i + 1;
    }
    size_t e = digits(s, from, base, between, n);
    if (!n->count) return false;
    // A point or an exponent: a floating-point number (decimal only).
    if (base == 10 || (base == 8 && from == i + 1)) {
        size_t f = i;
        while (f < s.size() && ((s[f] >= '0' && s[f] <= '9') || s[f] == '\'' || s[f] == '_')) ++f;
        const bool point = f < s.size() && s[f] == '.' && !(f + 1 < s.size() && s[f + 1] == '.');
        const bool exp = f < s.size() && (s[f] == 'e' || s[f] == 'E') && f + 1 < s.size() && ((s[f + 1] >= '0' && s[f + 1] <= '9') || s[f + 1] == '-' || s[f + 1] == '+');
        if (point || exp) {
            std::string clean;
            for (size_t k = i; k < s.size(); ++k) {
                const char c = s[k];
                if (c == '\'' || c == '_') continue;
                if ((c >= '0' && c <= '9') || c == '.' || ((c == 'e' || c == 'E') && k > i) || ((c == '-' || c == '+') && (s[k - 1] == 'e' || s[k - 1] == 'E'))) {
                    clean += c;
                    e = k + 1;
                } else {
                    break;
                }
            }
            n->is_float = true;
            n->too_large = false;
            n->fvalue = std::strtod(clean.c_str(), nullptr);
            base = 10;
        }
    }
    n->base = base;
    // C's suffixes.
    size_t k = e;
    while (k < s.size() && std::strchr(n->is_float ? "fFlL" : "uUlLzZ", s[k])) ++k;
    if (k < s.size() && word_char(s[k])) return false;  // (part of a name: x2y)
    n->suffix = std::string(s.substr(e, k - e));
    n->end = k;
    return true;
}

std::string in_base(u64 v, int base) {
    if (v == 0) return "0";
    std::string out;
    while (v) {
        const int d = static_cast<int>(v % static_cast<u64>(base));
        out.insert(out.begin(), static_cast<char>(d < 10 ? '0' + d : 'a' + d - 10));
        v /= static_cast<u64>(base);
    }
    return out;
}

// Digits in groups (of 4 in binary and hex, 3 in decimal), for reading.
std::string grouped(const std::string& d, size_t every, char sep) {
    std::string out;
    for (size_t i = 0; i < d.size(); ++i) {
        if (i && (d.size() - i) % every == 0) out += sep;
        out += d[i];
    }
    return out;
}

}  // namespace

bool number_at(std::string_view line, size_t at, NumberLit* out, bool c_octal) {
    if (line.empty()) return false;
    at = std::min(at, line.size() - 1);
    // Back to the start of the word (a Verilog literal's width and ' with it).
    size_t a = at;
    while (a > 0 && (word_char(line[a - 1]) || line[a - 1] == '.')) --a;
    if (!word_char(line[at]) && line[at] != '.') {
        if (at == 0 || !word_char(line[at - 1])) return false;
    }
    // Each literal that starts in the word, the one around `at`.
    for (size_t i = a; i <= at && i < line.size(); ++i) {
        if (i > a && word_char(line[i - 1]) && line[i - 1] != '\'' && !(line[i] == '\'')) continue;  // (inside a word: not a start)
        NumberLit n;
        if ((line[i] >= '0' && line[i] <= '9') || line[i] == '\'') {
            if (!read_literal(line, i, &n, c_octal)) continue;  // (from a ': Verilog with no width, 'hFF)
            if (n.start <= at && at < std::max(n.end, n.start + 1)) {
                *out = n;
                return true;
            }
        }
    }
    return false;
}

bool number_whole(std::string_view word, NumberWay way, NumberLit* out) {
    const bool verilog = way == NumberWay::kVerilog;
    NumberLit n;
    if (!read_literal(word, 0, &n, !verilog, verilog ? Between::kVerilog : Between::kC) || n.is_float || n.end != word.size()) return false;
    if (n.verilog && !verilog) return false;
    if (verilog && !n.verilog && !n.suffix.empty()) return false;  // (10u is C's)
    if (!n.verilog && n.base == 8 && n.first == 2) return false;   // (0o17 is neither's)
    *out = std::move(n);
    return true;
}

std::string number_next_base(const NumberLit& n, bool c_octal) {
    if (n.is_float || n.too_large) return {};
    const int next = n.base == 16 ? 10 : n.base == 10 ? 2 : n.base == 2 ? 8 : 16;
    if (n.verilog) {
        const char b = next == 16 ? 'h' : next == 10 ? 'd' : next == 2 ? 'b' : 'o';
        std::string marks = n.suffix;  // ('h or 'sh)
        marks.back() = static_cast<char>(std::isupper(static_cast<u8>(marks.back())) ? std::toupper(b) : b);
        return n.width + marks + in_base(n.value, next);
    }
    std::string out = next == 16 ? "0x" + in_base(n.value, 16) : next == 10 ? in_base(n.value, 10) : next == 2 ? "0b" + in_base(n.value, 2) : (c_octal ? "0" : "0o") + in_base(n.value, 8);
    if (next == 8 && c_octal && n.value == 0) out = "00";
    return out + n.suffix;
}

std::vector<std::string> number_views(const NumberLit& n) {
    std::vector<std::string> out;
    char b[96];
    if (n.is_float) {
        std::snprintf(b, sizeof b, "%.17g", n.fvalue);
        out.push_back(std::string("double ") + b);
        const float f = static_cast<float>(n.fvalue);
        u32 bits32;
        std::memcpy(&bits32, &f, 4);
        u64 bits64;
        std::memcpy(&bits64, &n.fvalue, 8);
        std::snprintf(b, sizeof b, "bits: f32 0x%08x  f64 0x%016llx", bits32, static_cast<unsigned long long>(bits64));
        out.push_back(b);
        return out;
    }
    const u64 v = n.value;
    out.push_back("hex 0x" + grouped(in_base(v, 16), 4, '_') + "   dec " + grouped(in_base(v, 10), 3, ',') + "   oct 0o" + in_base(v, 8));
    out.push_back("bin 0b" + grouped(in_base(v, 2), 4, '_') + "   (" + std::to_string(v == 0 ? 0 : 64 - __builtin_clzll(v)) + " bits)");
    // Signed, at the widths it fits in with its top bit set.
    std::string sig;
    for (const int w : {8, 16, 32}) {
        if (v >> w) continue;
        const u64 top = 1ull << (w - 1);
        if (v & top) sig += (sig.empty() ? "" : "   ") + std::string("i") + std::to_string(w) + " " + std::to_string(static_cast<i64>(v) - static_cast<i64>(1ull << w));
    }
    if (v >> 63) sig += (sig.empty() ? "" : "   ") + std::string("i64 ") + std::to_string(static_cast<i64>(v));
    if (!sig.empty()) out.push_back("signed: " + sig);
    if (v >= 32 && v < 127) {
        std::snprintf(b, sizeof b, "char '%c'", static_cast<char>(v));
        out.push_back(b);
    } else if (v < 32 || v == 127) {
        static const char* const names[] = {"NUL", "SOH", "STX", "ETX", "EOT", "ENQ", "ACK", "BEL", "BS", "TAB", "LF", "VT", "FF", "CR", "SO", "SI", "DLE", "DC1", "DC2", "DC3", "DC4", "NAK", "SYN", "ETB", "CAN", "EM", "SUB", "ESC", "FS", "GS", "RS", "US"};
        out.push_back(std::string("char ") + (v == 127 ? "DEL" : names[v]));
    } else if (v <= 0x10FFFF && !(v >= 0xD800 && v <= 0xDFFF)) {
        std::snprintf(b, sizeof b, "U+%04llX", static_cast<unsigned long long>(v));
        out.push_back(b);
    }
    return out;
}

// ---------------------------------------------------------------- the calculator

namespace {

// A double that is a whole number, as an integer where one can hold it.
CalcValue whole(double f) {
    if (f >= -0x1p63 && f < 0x1p63) return {false, static_cast<i64>(f), 0};
    return {true, 0, f};
}

double real_of(const CalcValue& v) { return v.is_float ? v.f : static_cast<double>(v.i); }

// The functions of real numbers: one argument, or two.
struct CalcFunction {
    std::string_view name;
    double (*one)(double);
    double (*two)(double, double);
};
constexpr CalcFunction kFunctions[] = {
    {"sin", [](double x) { return std::sin(x); }, nullptr},
    {"cos", [](double x) { return std::cos(x); }, nullptr},
    {"tan", [](double x) { return std::tan(x); }, nullptr},
    {"asin", [](double x) { return std::asin(x); }, nullptr},
    {"acos", [](double x) { return std::acos(x); }, nullptr},
    {"atan", [](double x) { return std::atan(x); }, nullptr},
    {"sinh", [](double x) { return std::sinh(x); }, nullptr},
    {"cosh", [](double x) { return std::cosh(x); }, nullptr},
    {"tanh", [](double x) { return std::tanh(x); }, nullptr},
    {"exp", [](double x) { return std::exp(x); }, nullptr},
    {"ln", [](double x) { return std::log(x); }, nullptr},
    {"log", [](double x) { return std::log(x); }, nullptr},
    {"log2", [](double x) { return std::log2(x); }, nullptr},
    {"log10", [](double x) { return std::log10(x); }, nullptr},
    {"sqrt", [](double x) { return std::sqrt(x); }, nullptr},
    {"cbrt", [](double x) { return std::cbrt(x); }, nullptr},
    {"atan2", nullptr, [](double y, double x) { return std::atan2(y, x); }},
    {"hypot", nullptr, [](double x, double y) { return std::hypot(x, y); }},
};

struct Calc {
    std::string_view s;
    size_t i = 0;
    std::string why;
    const CalcScope* scope = nullptr;

    void blanks() {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) ++i;
    }
    bool eat(std::string_view op) {
        blanks();
        if (s.substr(i).starts_with(op)) {
            // (not the start of a longer one: < of <<, * of **)
            if (op.size() == 1 && i + 1 < s.size() && s[i + 1] == op[0] && (op[0] == '<' || op[0] == '>' || op[0] == '*')) return false;
            i += op.size();
            return true;
        }
        return false;
    }
    static CalcValue as_float(CalcValue v) {
        if (!v.is_float) v.f = static_cast<double>(v.i), v.is_float = true;
        return v;
    }
    CalcValue bin(char op, CalcValue a, CalcValue b) {
        if (a.is_float || b.is_float) {
            if (std::strchr("%&|^<>", op)) {
                why = std::string("'") + op + "' is for integers";
                return a;
            }
            a = as_float(a), b = as_float(b);
            switch (op) {
                case '+': a.f += b.f; break;
                case '-': a.f -= b.f; break;
                case '*': a.f *= b.f; break;
                case '/': a.f /= b.f; break;
                case 'p': a.f = std::pow(a.f, b.f); break;
                default: break;
            }
            return a;
        }
        if (op == '/' && scope && scope->exact_divide && b.i != 0 && b.i != -1 && a.i % b.i != 0) return bin('/', as_float(a), b);
        const u64 x = static_cast<u64>(a.i), y = static_cast<u64>(b.i);
        u64 r = 0;
        switch (op) {
            case '+': r = x + y; break;
            case '-': r = x - y; break;
            case '*': r = x * y; break;
            case '/':
            case '%':
                if (b.i == 0) {
                    why = "division by zero";
                    return a;
                }
                if (a.i == INT64_MIN && b.i == -1) r = op == '/' ? x : 0;
                else r = static_cast<u64>(op == '/' ? a.i / b.i : a.i % b.i);
                break;
            case '&': r = x & y; break;
            case '|': r = x | y; break;
            case '^': r = x ^ y; break;
            case '<': r = y >= 64 ? 0 : x << y; break;
            case '>': r = y >= 64 ? (a.i < 0 ? ~0ull : 0) : static_cast<u64>(a.i >> y); break;  // (arithmetic, as for a signed value)
            case 'p': {
                if (b.i < 0) return bin('p', as_float(a), b);
                r = 1;
                for (u64 k = y, base = x; k; k >>= 1, base *= base)
                    if (k & 1) r *= base;
                break;
            }
            default: break;
        }
        a.i = static_cast<i64>(r);
        return a;
    }
    // or: | ; xor: ^ ; and: & ; shift: << >> ; sum: + - ; product: * / % ; unary; power: ** ; atom
    CalcValue expr() { return level(0); }
    CalcValue level(int l) {
        static const char* const ops[] = {"|", "^", "&", "<< >>", "+ -", "* / %"};
        if (l == 6) return unary();
        CalcValue a = level(l + 1);
        for (;;) {
            if (!why.empty()) return a;
            bool hit = false;
            std::string_view list = ops[l];
            for (size_t k = 0; k < list.size() && !hit;) {
                size_t e = list.find(' ', k);
                if (e == std::string_view::npos) e = list.size();
                const std::string_view op = list.substr(k, e - k);
                if (eat(op)) {
                    hit = true;
                    a = bin(op == "<<" ? '<' : op == ">>" ? '>' : op[0], a, level(l + 1));
                }
                k = e + 1;
            }
            if (!hit) return a;
        }
    }
    CalcValue unary() {
        if (eat("-")) {
            CalcValue v = unary();
            if (v.is_float) v.f = -v.f;
            else v.i = static_cast<i64>(0 - static_cast<u64>(v.i));
            return v;
        }
        if (eat("+")) return unary();
        if (eat("~")) {
            CalcValue v = unary();
            if (v.is_float) why = "'~' is for integers";
            else v.i = ~v.i;
            return v;
        }
        CalcValue a = atom();
        if (why.empty() && eat("**")) return bin('p', a, unary());  // (right to left: 2**3**2 is 2**9)
        return a;
    }
    CalcValue atom() {
        blanks();
        CalcValue v;
        if (eat("(")) {
            v = expr();
            if (why.empty() && !eat(")")) why = "a ')' is missing";
            return v;
        }
        if (i < s.size() && ((s[i] >= '0' && s[i] <= '9') || s[i] == '.' || s[i] == '\'')) {
            NumberLit n;
            std::string text(s.substr(i));
            if (text[0] == '.') text.insert(text.begin(), '0');
            if (!number_at(text, 0, &n, false) || n.start != 0) {
                why = "no number at \"" + std::string(s.substr(i, 12)) + "\"";
                return v;
            }
            i += n.end - (s[i] == '.' ? 1 : 0);
            if (n.too_large) {
                why = "a number in it is larger than 64 bits";
                return v;
            }
            if (n.is_float) v.is_float = true, v.f = n.fvalue;
            else v.i = static_cast<i64>(n.value);
            return v;
        }
        if (i < s.size() && word_char(s[i])) return name();
        why = i < s.size() ? "\"" + std::string(s.substr(i, 12)) + "\" is not understood" : "the expression ends too soon";
        return v;
    }
    // A name: one given to it, a constant, or a function and its arguments.
    CalcValue name() {
        const size_t from = i;
        while (i < s.size() && word_char(s[i])) ++i;
        const std::string_view w = s.substr(from, i - from);
        if (scope)
            for (const auto& [n, v] : scope->names)
                if (n == w) return v;
        if (!eat("(")) {
            if (w == "pi") return {true, 0, std::numbers::pi};
            if (w == "tau") return {true, 0, 2 * std::numbers::pi};
            if (w == "e") return {true, 0, std::numbers::e};
            why = "\"" + std::string(w) + "\" is not understood";
            return {};
        }
        std::vector<CalcValue> args;
        if (!eat(")")) {
            do args.push_back(expr());
            while (why.empty() && eat(","));
            if (why.empty() && !eat(")")) why = "a ')' is missing";
        }
        if (!why.empty()) return {};
        return call(std::string(w), args);
    }
    CalcValue call(const std::string& w, const std::vector<CalcValue>& a) {
        auto takes = [&](size_t count) {
            if (a.size() == count) return true;
            why = w + "() takes " + std::to_string(count) + (count == 1 ? " argument" : " arguments");
            return false;
        };
        for (const CalcFunction& f : kFunctions) {
            if (f.name != w) continue;
            if (!takes(f.one ? 1 : 2)) return {};
            return {true, 0, f.one ? f.one(real_of(a[0])) : f.two(real_of(a[0]), real_of(a[1]))};
        }
        if (w == "pow") return takes(2) ? bin('p', a[0], a[1]) : CalcValue{};
        if (w == "min" || w == "max") {
            if (a.empty()) return why = w + "() takes one argument or more", CalcValue{};
            CalcValue best = a[0];
            for (const CalcValue& v : a) {
                const bool less = v.is_float || best.is_float ? real_of(v) < real_of(best) : v.i < best.i;
                const bool more = v.is_float || best.is_float ? real_of(v) > real_of(best) : v.i > best.i;
                if (w == "min" ? less : more) best = v;
            }
            return best;
        }
        // These keep an integer one, and make one of a real number where they can.
        const bool rounds = w == "floor" || w == "ceil" || w == "round" || w == "trunc";
        if (rounds || w == "abs" || w == "sign") {
            if (!takes(1)) return {};
            const CalcValue v = a[0];
            if (w == "sign") return {false, real_of(v) > 0 ? 1 : real_of(v) < 0 ? -1 : 0, 0};
            if (w == "abs") return v.is_float ? CalcValue{true, 0, std::fabs(v.f)} : CalcValue{false, v.i < 0 ? static_cast<i64>(0 - static_cast<u64>(v.i)) : v.i, 0};
            if (!v.is_float) return v;
            return whole(w == "floor" ? std::floor(v.f) : w == "ceil" ? std::ceil(v.f) : w == "round" ? std::round(v.f) : std::trunc(v.f));
        }
        if (w == "popcount" || w == "bitrev") {
            if (!takes(w == "popcount" ? 1 : 2)) return {};
            for (const CalcValue& v : a)
                if (v.is_float) return why = w + "() is for integers", CalcValue{};
            const u64 x = static_cast<u64>(a[0].i);
            if (w == "popcount") return {false, std::popcount(x), 0};
            if (a[1].i < 1 || a[1].i > 64) return why = "bitrev(x, bits) takes 1 to 64 bits", CalcValue{};
            u64 r = 0;
            for (i64 k = 0; k < a[1].i; ++k) r |= (x >> k & 1) << (a[1].i - 1 - k);
            return {false, static_cast<i64>(r), 0};
        }
        why = "there is no function " + w + "()";
        return {};
    }
};

}  // namespace

bool calc_eval(std::string_view expr, CalcValue* out, std::string* why, const CalcScope* scope) {
    Calc c{expr, 0, {}, scope};
    const CalcValue v = c.expr();
    c.blanks();
    if (c.why.empty() && c.i < expr.size()) c.why = "\"" + std::string(expr.substr(c.i, 12)) + "\" is not understood";
    if (!c.why.empty()) {
        if (why) *why = c.why;
        return false;
    }
    *out = v;
    return true;
}

bool calc_op(char op, const CalcValue& a, const CalcValue& b, bool exact, CalcValue* out, std::string* why) {
    const CalcScope scope{{}, exact};
    Calc c{{}, 0, {}, &scope};
    const CalcValue v = c.bin(op, a, b);
    if (!c.why.empty()) return *why = c.why, false;
    *out = v;
    return true;
}

bool calc_call(const std::string& name, const std::vector<CalcValue>& args, CalcValue* out, std::string* why) {
    Calc c;
    const CalcValue v = c.call(name, args);
    if (!c.why.empty()) return *why = c.why, false;
    *out = v;
    return true;
}

bool calc_function(std::string_view name) {
    static constexpr std::string_view kOthers[] = {"pow", "min", "max", "floor", "ceil", "round", "trunc", "abs", "sign", "popcount", "bitrev"};  // (Calc::call's own)
    return std::ranges::contains(kFunctions, name, &CalcFunction::name) || std::ranges::contains(kOthers, name);
}

std::vector<std::string> calc_rows(const CalcValue& v) {
    std::vector<std::string> out;
    if (v.is_float) {
        char b[64];
        std::snprintf(b, sizeof b, "%.17g", v.f);
        // (the shortest that reads back the same)
        for (int p = 1; p <= 17; ++p) {
            char t[64];
            std::snprintf(t, sizeof t, "%.*g", p, v.f);
            if (std::strtod(t, nullptr) == v.f) {
                std::snprintf(b, sizeof b, "%s", t);
                break;
            }
        }
        out.push_back(b);
        return out;
    }
    out.push_back(std::to_string(v.i));
    if (v.i < 0) out.push_back(std::to_string(static_cast<u64>(v.i)));
    out.push_back("0x" + in_base(static_cast<u64>(v.i), 16));
    out.push_back("0b" + in_base(static_cast<u64>(v.i), 2));
    return out;
}

}  // namespace blit
