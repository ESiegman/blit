#include "calcpage.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <numbers>
#include <optional>

#include "calc.hpp"
#include "calcparts.hpp"
#include "units.hpp"

namespace blit {

namespace {

// A value: in SI's units, a floating-point one if it has any.
struct Quantity {
    CalcValue n;
    UnitDim dim;
    std::optional<UnitSaid> in;  // the unit it was given in, to show it in
    // A temperature on a scale with a zero of its own (25 °C, not 25 K more),
    // and the difference of two such.
    enum Heat : u8 { kOther, kPoint, kDifference } heat = kOther;
    double real() const { return n.is_float ? n.f : static_cast<double>(n.i); }
    static Quantity of(double v, const UnitDim& d = {}) { return {{true, 0, v}, d, {}, kOther}; }
};

struct Constant {
    std::string_view name;
    double value;
    std::string_view unit;
};
constexpr Constant kConstants[] = {
    {"pi", std::numbers::pi, ""},
    {"\xCF\x80", std::numbers::pi, ""},
    {"tau", 2 * std::numbers::pi, ""},
    {"e", std::numbers::e, ""},
    {"c0", 299792458, "m/s"},
    {"eps0", 8.8541878128e-12, "F/m"},
    {"mu0", 1.25663706212e-6, "H/m"},
    {"kB", 1.380649e-23, "J/K"},
    {"qe", 1.602176634e-19, "C"},
    {"g0", 9.80665, "m/s^2"},
};

struct Series {
    std::string_view name;
    int steps;
};
constexpr Series kSeries[] = {{"e6", 6}, {"e12", 12}, {"e24", 24}, {"e48", 48}, {"e96", 96}, {"e192", 192}};

// Ratios in decibels, of voltages (20 log) and of powers (10 log), and back.
struct Decibels {
    std::string_view name;
    double by;
    bool back;
};
constexpr Decibels kDecibels[] = {{"db20", 20, false}, {"db10", 10, false}, {"undb20", 20, true}, {"undb10", 10, true}};

bool number(char c) { return c >= '0' && c <= '9'; }
bool blank(char c) { return c == ' ' || c == '\t'; }

std::string trimmed(double v, int digits) {
    char b[48];
    std::snprintf(b, sizeof b, "%.*g", digits, v == 0 ? 0 : v);  // (no "-0")
    return b;
}

std::string with_unit(const std::string& n, const std::string& unit) {
    return unit.empty() ? n : n + (unit == "\xC2\xB0" ? "" : " ") + unit;
}

struct Named {
    std::optional<Quantity> value;  // none: its line is wrong
    size_t line = 0;
};
using Names = std::map<std::string, Named, std::less<>>;

// Two values worked out as the calculator does, but a whole number too large
// for 64 bits is a floating-point one, not what is left of it.
bool worked(char op, const CalcValue& a, const CalcValue& b, CalcValue* out, std::string* why) {
    if (!a.is_float && !b.is_float && std::strchr("+-*p", op)) {
        const double x = static_cast<double>(a.i), y = static_cast<double>(b.i);
        const double all = op == '+' ? x + y : op == '-' ? x - y : op == '*' ? x * y : std::pow(x, y);
        if (std::fabs(all) >= 0x1p64) return *out = {true, 0, all}, true;
    }
    return calc_op(op, a, b, true, out, why);
}

// One line's expression, read and worked out.
struct Reader {
    std::string_view s;
    const Names& names;
    const std::map<std::string, size_t, std::less<>>& given;  // each name's first line, those below too
    const std::optional<Quantity>& last;
    size_t i = 0;
    int depth = 0;
    bool xored = false;  // ^ was between two plain numbers
    std::string why;     // what is wrong, and where
    size_t from = 0, to = 0;

    Quantity wrong(std::string text, size_t a, size_t b) {
        if (why.empty()) why = std::move(text), from = a, to = std::max(b, a + 1);
        return {};
    }
    bool ok() const { return why.empty(); }
    void blanks() {
        while (i < s.size() && blank(s[i])) ++i;
    }
    bool at(std::string_view what) const { return s.substr(i).starts_with(what); }
    // The word at `k`, if it is that one.
    bool word(size_t k, std::string_view w) const { return unit_name_at(s, k) == w; }
    static bool name_taken(std::string_view n, const void* of) { return static_cast<const Names*>(of)->contains(n); }
    std::optional<UnitSaid> unit_at(size_t at, size_t* end) const { return unit_read(s, at, end, &name_taken, &names); }
    std::string shown(std::string_view w) const { return "\"" + std::string(w) + "\""; }

    // An operator of level `l` at `i`, passed: 0 for none.
    char operation(int l) {
        blanks();
        const char c = i < s.size() ? s[i] : '\0', next = i + 1 < s.size() ? s[i + 1] : '\0';
        const auto take = [this](size_t n, char op) { return i += n, op; };
        switch (l) {
            case 0: return c == '|' && next != '|' ? take(1, '|') : '\0';
            case 1: return c == '^' ? take(1, '^') : '\0';
            case 2: return c == '&' ? take(1, '&') : '\0';
            case 3: return c == '<' && next == '<' ? take(2, '<') : c == '>' && next == '>' ? take(2, '>') : '\0';
            case 4: return c == '+' ? take(1, '+') : c == '-' && next != '>' ? take(1, '-') : at("\xE2\x88\x92") ? take(3, '-') : '\0';
            case 5:
                return c == '*' && next != '*' ? take(1, '*') : c == '/' ? take(1, '/') : c == '%' ? take(1, '%') : at("\xC3\x97") || at("\xC2\xB7") ? take(2, '*') : at("\xC3\xB7") ? take(2, '/') : '\0';
            default: return '\0';
        }
    }

    Quantity expression(int l = 0) {
        if (l == 6) return beside();
        blanks();
        const size_t start = i;
        Quantity a = expression(l + 1);
        while (ok()) {
            const size_t op_at = i;
            const char op = operation(l);
            if (!op) return a;
            const Quantity b = expression(l + 1);
            if (!ok()) return a;
            a = apply(op, a, b, start, op_at);
        }
        return a;
    }

    // ||: resistors side by side, before * and /.
    Quantity beside() {
        blanks();
        const size_t start = i;
        Quantity a = signed_value();
        for (blanks(); ok() && at("||"); blanks()) {
            i += 2;
            const Quantity b = signed_value();
            if (!ok()) return a;
            if (a.dim != b.dim) return unlike("go side by side", a, b, start);
            const double x = a.real(), y = b.real();
            if (x + y == 0) return wrong("division by zero", start, i);
            a = keep(Quantity::of(x * y / (x + y), a.dim), a);
        }
        return a;
    }

    Quantity signed_value() {
        blanks();
        const bool minus = at("-") || at("\xE2\x88\x92");
        if (!minus && !at("+") && !at("~")) return power();
        if (++depth > 200) return wrong("too many signs", i, i + 1);
        const size_t start = i;
        const bool flip = at("~");
        i += at("\xE2\x88\x92") ? 3 : 1;
        Quantity v = signed_value();
        --depth;
        if (!ok()) return v;
        if (flip) {
            if (v.n.is_float) return wrong("~ is for whole numbers", start, i);
            v.n.i = ~v.n.i;
        } else if (minus && v.n.is_float) {
            v.n.f = v.heat == Quantity::kPoint && v.in ? v.in->value(-v.in->shown(v.n.f)) : -v.n.f;  // (-40 °C)
        } else if (minus) {
            v.n.i = static_cast<i64>(0 - static_cast<u64>(v.n.i));
        }
        return v;
    }

    Quantity power() {
        blanks();
        const size_t start = i;
        Quantity a = value();
        blanks();
        if (!ok()) return a;
        for (const auto& [mark, p] : {std::pair{std::string_view("\xC2\xB2"), 2}, {std::string_view("\xC2\xB3"), 3}})
            if (at(mark)) return i += 2, raise(a, {{false, p, 0}, {}, {}, Quantity::kOther}, start);
        if (!at("**")) return a;
        i += 2;
        if (++depth > 200) return wrong("too many powers", start, i);
        const Quantity b = signed_value();  // (right to left: 2**3**2 is 2**9)
        --depth;
        return ok() ? raise(a, b, start) : a;
    }

    Quantity raise(const Quantity& a, const Quantity& b, size_t start) {
        if (!b.dim.plain()) return wrong("a power is a plain number, not " + unit_what(b.dim), start, i);
        const std::optional<UnitDim> d = unit_power(a.dim, b.real());
        if (!d) return wrong(unit_what(a.dim) + " has no such power", start, i);
        Quantity out;
        if (std::string no; !worked('p', a.n, b.n, &out.n, &no)) return wrong(no, start, i);
        out.dim = *d;
        return finite(out, start);
    }

    Quantity finite(Quantity v, size_t start) {
        if (!v.dim.plain() && !v.n.is_float) v.n = {true, 0, static_cast<double>(v.n.i)};
        if (v.n.is_float && std::isnan(v.n.f)) return wrong("there is no such number", start, i);
        if (v.n.is_float && std::isinf(v.n.f)) return wrong("too large a number", start, i);
        return v;
    }

    // `v` shown as `like` was.
    static Quantity keep(Quantity v, const Quantity& like) {
        v.in = like.in;
        return v;
    }

    Quantity unlike(const std::string& verb, const Quantity& a, const Quantity& b, size_t start) {
        return wrong(unit_what(a.dim) + " and " + unit_what(b.dim) + " do not " + verb, start, i);
    }

    Quantity apply(char op, const Quantity& a, const Quantity& b, size_t start, size_t op_at) {
        const bool plain = a.dim.plain() && b.dim.plain();
        Quantity out;
        std::string no;
        if (op == '*' || op == '/') {
            if (op == '/' && b.real() == 0) return wrong("division by zero", op_at, i);
            if (!worked(op, a.n, b.n, &out.n, &no)) return wrong(no, start, i);
            out.dim = unit_times(a.dim, b.dim, op == '/' ? -1 : 1);
            if (b.dim.plain()) out.in = a.in;
            else if (a.dim.plain() && op == '*') out.in = b.in;
            if (a.heat != Quantity::kOther || b.heat != Quantity::kOther) out.in.reset();  // (twice 25 °C is not 50 °C)
            return finite(out, start);
        }
        if (op == '+' || op == '-' || op == '%') {
            if (a.dim != b.dim) return unlike(op == '+' ? "add" : op == '-' ? "subtract" : "divide so", a, b, start);
            if (op == '%' && !plain) {
                if (b.real() == 0) return wrong("division by zero", op_at, i);
                return keep(Quantity::of(std::fmod(a.real(), b.real()), a.dim), a);
            }
            if (op == '%' && (a.n.is_float || b.n.is_float)) {
                if (b.real() == 0) return wrong("division by zero", op_at, i);
                return Quantity::of(std::fmod(a.real(), b.real()));
            }
            if (!worked(op, a.n, b.n, &out.n, &no)) return wrong(no, start, i);
            out.dim = a.dim;
            const bool ta = a.heat == Quantity::kPoint, tb = b.heat == Quantity::kPoint;
            if (op == '+' && ta && tb) return wrong("two temperatures cannot be added: a rise in one is in K", start, i);
            if (op == '-' && tb && !ta) return wrong("a temperature cannot be taken from a rise in one", start, i);
            if (ta && tb) {
                out.heat = Quantity::kDifference;
            } else if (ta || tb) {
                out.heat = Quantity::kPoint, out.in = ta ? a.in : b.in;
            } else {
                out.heat = a.heat, out.in = a.in ? a.in : b.in;
            }
            return finite(out, start);
        }
        if (!plain) {
            if (op == '^') return wrong("^ is xor here: a power is **, as in x**2", op_at, op_at + 1);
            return wrong("bits are a plain number's, not " + unit_what(a.dim.plain() ? b.dim : a.dim) + "'s", start, i);
        }
        if (!worked(op, a.n, b.n, &out.n, &no)) return wrong(op == '^' ? "^ is xor, for whole numbers: a power is **" : no, op_at, op_at + 1);
        if (op == '^') xored = true;
        return out;
    }

    // A value and what may follow one: a % sign.
    Quantity value() {
        blanks();
        const size_t start = i;
        Quantity v = atom();
        if (!ok()) return v;
        size_t k = i;
        while (k < s.size() && blank(s[k])) ++k;
        if (k >= s.size() || s[k] != '%' || !v.dim.plain()) return v;
        // (10 % 3 and 10%3 are what is left over; 5%, 5% * x and 5 % are a part.)
        size_t after = k + 1;
        while (after < s.size() && blank(s[after])) ++after;
        const char c = after < s.size() ? s[after] : '\0';
        const bool ends = after >= s.size() || word(after, "in") || word(after, "to") || std::strchr(")*/,|&^<>%", c) || ((c == '+' || c == '-') && k == i);
        if (!ends) return v;
        i = k + 1;
        return finite(Quantity::of(v.real() / 100), start);
    }

    Quantity atom() {
        const size_t start = i;
        if (i >= s.size()) return wrong(s.empty() ? "nothing here" : "the line ends too soon", s.size() ? s.size() - 1 : 0, s.size());
        if (s[i] == '(') {
            if (++depth > 200) return wrong("too many brackets", i, i + 1);
            ++i;
            Quantity v = expression();
            --depth;
            blanks();
            if (!ok()) return v;
            if (!at(")")) return wrong("a ) is missing", start, i);
            ++i;
            return v;
        }
        if (number(s[i]) || s[i] == '\'' || (s[i] == '.' && i + 1 < s.size() && number(s[i + 1]))) return literal();
        const std::string_view w = unit_name_at(s, i);
        if (w.empty()) return wrong(shown(s.substr(i, 1)) + " is not understood", i, i + 1);
        i += w.size();
        if (i < s.size() && s[i] == '(') return function(std::string(w), start);
        if (const auto it = names.find(w); it != names.end())
            return it->second.value ? *it->second.value : wrong(std::string(w) + " has no value: line " + std::to_string(it->second.line + 1) + " is wrong", start, i);
        if (w == "ans") return last ? *last : wrong("there is no answer above", start, i);
        for (const Constant& c : kConstants)
            if (c.name == w) {
                size_t end = 0;
                const std::optional<UnitSaid> u = unit_read(c.unit, 0, &end);
                return Quantity::of(c.value, u ? u->dim : UnitDim{});
            }
        if (const auto it = given.find(w); it != given.end()) return wrong(std::string(w) + " is given a value further down, on line " + std::to_string(it->second + 1), start, i);
        if (calc_function(w)) return wrong(std::string(w) + " is a function: " + std::string(w) + "(...)", start, i);
        if (unit_word(w)) return wrong(std::string(w) + " has no value here (as a unit it goes after a number: 1 " + std::string(w) + ")", start, i);
        return wrong(std::string(w) + " has no value", start, i);
    }

    // A number, and the unit after it.
    Quantity literal() {
        const size_t start = i;
        Quantity v;
        const char next = i + 1 < s.size() ? static_cast<char>(s[i + 1] | 0x20) : '\0';
        size_t e = i;
        while (e < s.size() && number(s[e])) ++e;
        const bool verilog = e < s.size() && s[e] == '\'' && e + 1 < s.size() && std::strchr("sShHdDbBoO", s[e + 1]);
        if (verilog || (s[i] == '0' && (next == 'x' || next == 'o' || (next == 'b' && i + 2 < s.size() && (s[i + 2] == '0' || s[i + 2] == '1'))))) {
            NumberLit n;
            if (!number_at(s.substr(i), 0, &n, false) || n.start != 0) return wrong("not a number", i, i + std::max<size_t>(1, unit_name_at(s, i + 1).size() + 1));
            i += n.end;
            if (n.too_large) return wrong("larger than 64 bits", start, i);
            v.n.i = static_cast<i64>(n.value);
        } else {
            // Decimal: 1000, 1'000, 1_000, 1.5, .5, 1e-3 (1e3 V, but 1 eV, and 3em is no number).
            std::string text;
            bool real = false;
            for (; i < s.size(); ++i) {
                if (number(s[i])) text += s[i];
                else if (s[i] == '.' && !real) text += '.', real = true;
                else if (!((s[i] == '\'' || s[i] == '_') && i > start && i + 1 < s.size() && number(s[i + 1]))) break;
            }
            if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
                size_t k = i + 1;
                if (k < s.size() && (s[k] == '-' || s[k] == '+')) ++k;
                if (k < s.size() && number(s[k])) {
                    real = true;
                    while (k < s.size() && number(s[k])) ++k;
                    text += s.substr(i, k - i);
                    i = k;
                }
            }
            char* end = nullptr;
            const double f = std::strtod(text.c_str(), &end);
            if (*end) return wrong("not a number", start, i);
            if (!real && f < 0x1p64) {
                u64 whole = 0;
                for (const char c : text) whole = whole * 10 + static_cast<u64>(c - '0');
                v.n.i = static_cast<i64>(whole);
            } else {
                v.n = {true, 0, f};
            }
            if (!std::isfinite(f)) return wrong("too large a number", start, i);
            prefix(&v, start);
            if (!ok()) return v;
        }
        return unit_after(v, start);
    }

    // 10k and 4k7 as they are printed on parts: a prefix with no unit, or in
    // the point's place (R for ohms there).
    void prefix(Quantity* v, size_t start) {
        static constexpr struct {
            std::string_view name;
            double by;
        } kPrefixes[] = {{"k", 1e3}, {"M", 1e6}, {"G", 1e9}, {"u", 1e-6}, {"\xC2\xB5", 1e-6}, {"\xCE\xBC", 1e-6}, {"n", 1e-9}, {"p", 1e-12}, {"R", 1}};
        const std::string_view w = unit_name_at(s, i);
        for (const auto& p : kPrefixes) {
            if (!w.starts_with(p.name)) continue;
            const std::string_view after = w.substr(p.name.size());
            if (!std::ranges::all_of(after, number) || (after.empty() && (i == start || unit_word(w)))) continue;
            const double whole = v->real(), part = after.empty() ? 0 : std::strtod(("0." + std::string(after)).c_str(), nullptr);
            if (!after.empty() && v->n.is_float) return;
            i += w.size();
            const double all = (whole + part) * p.by;
            if (all == std::floor(all) && all < 0x1p53 && !v->n.is_float) v->n.i = static_cast<i64>(all);
            else v->n = {true, 0, all};
            if (p.name == "R") {
                const UnitSaid ohm = *unit_word("ohm");
                *v = Quantity::of(all, ohm.dim);
                v->in = ohm;
            }
            return;
        }
    }

    Quantity unit_after(Quantity v, size_t start) {
        size_t k = i;
        while (k < s.size() && blank(s[k])) ++k;
        const std::string_view w = unit_name_at(s, k);
        if (w.empty() || w == "to" || !v.dim.plain()) return v;
        if (w == "in") {  // "5 in" is a length, "5 in mm" is asking for one
            size_t past = k + 2, end = 0;
            while (past < s.size() && blank(s[past])) ++past;
            if (past < s.size() && s[past] == '%') return v;
            if (const std::string_view then = unit_name_at(s, past); !then.empty() && then != "in" && then != "to" && past != k + 2 && (unit_read(s, past, &end) || base(then))) return v;
        }
        size_t end = k;
        const std::optional<UnitSaid> u = unit_at(k, &end);
        if (!u && w.starts_with("dB")) return wrong("decibels are plain numbers here: db20(ratio), and undb20(3) back", k, k + w.size());
        if (!u) return wrong(calc_function(w) || given.contains(w) ? "a * is missing before " + std::string(w) : shown(w) + " is not a unit blit knows", k, k + w.size());
        i = end;
        if (const std::string_view more = unit_name_at(s, i); !more.empty()) return wrong(shown(s.substr(k, i + more.size() - k)) + " is not a unit blit knows", k, i + more.size());
        Quantity out = Quantity::of(u->value(v.real()), u->dim);
        if (!u->dim.plain()) out.in = u;
        if (u->offset != 0) out.heat = Quantity::kPoint;
        return finite(out, start);
    }

    static int base(std::string_view w) { return w == "hex" ? 16 : w == "bin" ? 2 : w == "oct" ? 8 : w == "dec" ? 10 : 0; }

    Quantity function(const std::string& w, size_t start) {
        const size_t name_end = i;
        if (++depth > 200) return wrong("too many brackets", start, i);
        ++i;
        std::vector<Quantity> a;
        std::vector<std::pair<size_t, size_t>> where;
        blanks();
        if (at(")")) {
            ++i;
        } else {
            for (;;) {
                blanks();
                const size_t one = i;
                a.push_back(expression());
                if (!ok()) return {};
                where.emplace_back(one, i);
                blanks();
                if (at(",")) {
                    ++i;
                    continue;
                }
                if (!at(")")) return wrong("a ) is missing", start, i);
                ++i;
                break;
            }
        }
        --depth;
        return call(w, a, where, start, name_end);
    }

    Quantity call(const std::string& w, const std::vector<Quantity>& a, const std::vector<std::pair<size_t, size_t>>& where, size_t start, size_t name_end) {
        const auto takes = [&](size_t n, std::string_view what) {
            if (a.size() == n) return true;
            wrong(w + "(" + std::string(what) + ") takes " + std::to_string(n) + (n == 1 ? " value, not " : " values, not ") + std::to_string(a.size()), start, i);
            return false;
        };
        const auto plain = [&] {
            for (size_t k = 0; k < a.size(); ++k)
                if (!a[k].dim.plain()) {
                    wrong(w + "() takes a plain number, not " + unit_what(a[k].dim), where[k].first, where[k].second);
                    return false;
                }
            return true;
        };
        const auto alike = [&] {
            if (a.empty()) return wrong(w + "() takes a value or more", start, i), false;
            for (const Quantity& q : a)
                if (q.dim != a[0].dim) return unlike("compare", a[0], q, start), false;
            return true;
        };
        if (w == "sqrt" || w == "cbrt") return takes(1, "x") ? a[0].dim.plain() ? through(w, a, start) : raise(a[0], Quantity::of(w == "sqrt" ? 0.5 : 1.0 / 3), start) : Quantity{};
        if (w == "pow") return takes(2, "x, power") ? raise(a[0], a[1], start) : Quantity{};
        if (w == "par") {  // as || is
            if (!alike()) return {};
            double under = 0;
            for (const Quantity& q : a) under += 1 / q.real();
            return finite(keep(Quantity::of(1 / under, a[0].dim), a[0]), start);
        }
        if (w == "min" || w == "max") {
            if (!alike()) return {};
            if (a[0].dim.plain()) return through(w, a, start);
            return *(w == "min" ? std::ranges::min_element(a, {}, &Quantity::real) : std::ranges::max_element(a, {}, &Quantity::real));
        }
        if (w == "abs" && a.size() == 1 && !a[0].dim.plain()) return keep(Quantity::of(std::fabs(a[0].real()), a[0].dim), a[0]);
        if (w == "sign" && a.size() == 1) return through(w, {Quantity::of(a[0].real())}, start);
        if ((w == "hypot" || w == "atan2") && a.size() == 2) {
            if (!alike()) return {};
            Quantity out = through(w, {Quantity::of(a[0].real()), Quantity::of(a[1].real())}, start);
            if (w == "hypot") out.dim = a[0].dim, out.in = a[0].in;
            return out;
        }
        for (const Series& one : kSeries)
            if (one.name == w) {
                if (!takes(1, "x")) return {};
                if (!(a[0].real() > 0)) return wrong(w + "() takes a value more than 0", where[0].first, where[0].second);
                return keep(Quantity::of(series_nearest(one.steps, a[0].real()), a[0].dim), a[0]);
            }
        for (const Decibels& d : kDecibels)
            if (d.name == w) {
                if (!takes(1, d.back ? "dB" : "ratio") || !plain()) return {};
                const double x = a[0].real();
                if (!d.back && !(x > 0)) return wrong(w + "() takes a ratio more than 0", where[0].first, where[0].second);
                return finite(Quantity::of(d.back ? std::pow(10, x / d.by) : d.by * std::log10(x)), start);
            }
        if (w == "undbm") {
            if (!takes(1, "dBm") || !plain()) return {};
            return finite(Quantity::of(1e-3 * std::pow(10, a[0].real() / 10), unit_word("W")->dim), start);
        }
        for (const PartFunction& f : part_functions())
            if (f.name == w) return part(f, a, where, start);
        if (!calc_function(w)) return wrong(names.contains(w) ? "a * is missing after " + w : "there is no function " + w + "()", start, name_end);
        return plain() ? through(w, a, start) : Quantity{};
    }

    // The calculator's own functions, of plain numbers.
    Quantity through(const std::string& w, const std::vector<Quantity>& a, size_t start) {
        std::vector<CalcValue> n;
        for (const Quantity& q : a) n.push_back(q.n);
        Quantity out;
        std::string no;
        if (!calc_call(w, n, &out.n, &no)) return wrong(no, start, i);
        return finite(out, start);
    }

    Quantity part(const PartFunction& f, const std::vector<Quantity>& a, const std::vector<std::pair<size_t, size_t>>& where, size_t start) {
        const auto each = [](std::string_view list) {
            std::vector<std::string_view> out;
            for (size_t k = 0; k < list.size();) {
                const size_t e = std::min(list.find(' ', k), list.size());
                out.push_back(list.substr(k, e - k));
                k = e + 1;
            }
            return out;
        };
        const std::vector<std::string_view> called = each(f.args), units = each(f.units);
        if (a.size() != called.size()) {
            std::string all;
            for (const std::string_view c : called) all += (all.empty() ? "" : ", ") + std::string(c);
            return wrong(std::string(f.name) + "(" + all + ") takes " + std::to_string(called.size()) + (called.size() == 1 ? " value, not " : " values, not ") + std::to_string(a.size()), start, i);
        }
        std::vector<double> x;
        for (size_t k = 0; k < a.size(); ++k) {
            std::string_view u = units[k];
            const bool zero = u.ends_with('0');
            if (zero) u.remove_suffix(1);
            const UnitDim want = u == "1" ? UnitDim{} : unit_word(u)->dim;
            const std::string which(called[k]);
            if (a[k].dim != want) return wrong(which + " is " + unit_what(want) + ", not " + unit_what(a[k].dim), where[k].first, where[k].second);
            const double v = a[k].real(), least = u == "1" ? 1 : 0;  // (a permittivity is 1 or more)
            if (v < least || (v == 0 && !zero)) return wrong(which + " has to be " + (least > 0 ? "1 or more" : zero ? "0 or more" : "more than 0"), where[k].first, where[k].second);
            x.push_back(v);
        }
        Quantity out = Quantity::of(f.work(x.data()));
        if (!std::isfinite(out.n.f)) return wrong("those sizes do not go together", start, i);
        if (!f.gives.empty()) out.dim = unit_word(f.gives)->dim;
        return out;
    }

    // The whole line; `*asked`: the unit it is to be shown in, `*base`: the
    // base.
    Quantity all(std::optional<UnitSaid>* asked, int* in_base) {
        Quantity v = expression();
        blanks();
        if (!ok()) return v;
        if (word(i, "in") || word(i, "to") || at("->")) {
            const size_t start = i;
            i += 2;
            blanks();
            const size_t u_at = i;
            const std::string_view w = unit_name_at(s, i);
            if (at("%")) {
                *asked = UnitSaid{{}, 0.01, 0, "%", true};
                ++i;
            } else if (const int b = base(w)) {
                if (!v.dim.plain() || v.n.is_float) return wrong("only a whole number is written in " + std::string(w), start, i + w.size());
                *in_base = b;
                i += w.size();
            } else {
                // (Read as one more bracket would be, for 1/m.)
                size_t end = 0;
                const std::string wrapped = std::string(s.substr(i));
                std::optional<UnitSaid> u = unit_read(wrapped, 0, &end);
                if (!u && wrapped.starts_with("1/")) {
                    if ((u = unit_read(wrapped, 2, &end))) {
                        u->dim = unit_times({}, u->dim, -1);
                        u->scale = 1 / u->scale, u->offset = 0;
                        u->text = "1/" + u->text;
                    }
                }
                if (!u) return wrong(w.empty() ? "a unit is missing after \"" + std::string(s.substr(start, 2)) + "\"" : shown(w) + " is not a unit blit knows", w.empty() ? start : i, w.empty() ? start + 2 : i + w.size());
                i += end;
                if (u->dim != v.dim) return wrong(unit_what(v.dim) + " is not in " + u->text, u_at, i);
                if (u->offset != 0 && v.heat == Quantity::kDifference) return wrong("a rise in temperature is in K, not " + u->text, u_at, i);
                *asked = std::move(u);
            }
            blanks();
        }
        if (at("=") && i + 1 == s.size()) ++i;  // ("2 + 2 =", as on a calculator)
        if (i >= s.size()) return v;
        const std::string_view w = unit_name_at(s, i);
        if (at(")")) return wrong("a ( is missing for this )", i, i + 1);
        if (at("=")) return wrong("a value is given to a name: x = ...", i, i + 1);
        if (!w.empty() || number(s[i]) || s[i] == '(') return wrong("an operator is missing here", i, i + std::max<size_t>(1, w.size()));
        return wrong(shown(s.substr(i, 1)) + " is not understood", i, i + 1);
    }
};

// A value and the unit chosen for it, as the page shows it.
UnitSaid best(const Quantity& v) {
    if (v.dim.plain()) return {};
    if (v.in && v.in->dim == v.dim && (v.in->offset == 0 || v.heat == Quantity::kPoint)) {
        // (As it was given, unless it has grown or shrunk out of it.)
        const double x = std::fabs(v.in->shown(v.real()));
        if (!v.in->si || x == 0 || (x >= 0.1 && x < 9999.9995)) return *v.in;
    }
    return unit_for(v.dim, v.real());
}

std::string integer(i64 v, int base) {
    const u64 u = static_cast<u64>(v);
    std::string digits;
    for (u64 k = u; k || digits.empty(); k /= static_cast<u64>(base)) digits.insert(digits.begin(), "0123456789abcdef"[k % static_cast<u64>(base)]);
    return (base == 16 ? "0x" : base == 2 ? "0b" : base == 8 ? "0o" : "") + digits;
}

void answer(const Quantity& v, const std::optional<UnitSaid>& asked, int base, bool xored, CalcLine* out) {
    out->kind = CalcLine::kAnswer;
    if (v.dim.plain() && !asked) {
        if (v.n.is_float) {
            out->text = trimmed(v.n.f, 10);
            out->forms.push_back({calc_rows(v.n)[0], ""});
            return;
        }
        const std::string dec = std::to_string(v.n.i);
        out->text = base && base != 10 ? integer(v.n.i, base) : dec;
        out->forms.push_back({out->text, ""});
        if (out->text != dec) out->forms.push_back({dec, "decimal"});
        if (v.n.i < 0) out->forms.push_back({std::to_string(static_cast<u64>(v.n.i)), "unsigned"});
        for (const auto& [b, name] : {std::pair{16, "hex"}, {2, "binary"}})
            if (base != b) out->forms.push_back({integer(v.n.i, b), name});
        if (!base && (v.n.i > 9 || v.n.i < 0)) out->note = integer(v.n.i, 16);
        if (xored) out->note += (out->note.empty() ? "" : "  ") + std::string("^ is xor: a power is **");
        return;
    }
    const UnitSaid u = asked ? *asked : best(v);
    const double x = u.shown(v.real());
    out->text = with_unit(trimmed(x, 6), u.text);
    out->forms.push_back({out->text, ""});
    out->forms.push_back({trimmed(x, 10), u.text.empty() ? "" : "in " + u.text});
    if (const std::string plain = unit_plain(v.dim); !v.dim.plain() && plain != u.text) {
        size_t end = 0;
        const std::optional<UnitSaid> p = unit_read(plain, 0, &end);
        out->forms.push_back({trimmed(p && end == plain.size() ? p->shown(v.real()) : v.real(), 10), "in " + plain});
    } else if (v.dim.plain()) {
        out->forms.push_back({trimmed(v.real(), 10), "as a plain number"});
    }
}

// "R1 = ..." : its name, and where its expression starts.
bool names_one(std::string_view line, std::string_view* name, size_t* rest) {
    size_t i = 0;
    while (i < line.size() && blank(line[i])) ++i;
    *name = unit_name_at(line, i);
    if (name->empty()) return false;
    i += name->size();
    while (i < line.size() && blank(line[i])) ++i;
    if (i >= line.size() || line[i] != '=') return false;
    *rest = i + 1;
    return true;
}

}  // namespace

bool calc_file(std::string_view path) { return path.ends_with(".calc"); }

size_t calc_comment(std::string_view line) { return std::min({line.find('#'), line.find("//"), line.size()}); }

std::vector<CalcLine> calc_page(std::string_view text) {
    std::vector<std::string_view> lines;
    for (size_t at = 0;;) {
        const size_t e = std::min(text.find('\n', at), text.size());
        std::string_view l = text.substr(at, e - at);
        l = l.substr(0, calc_comment(l));
        while (!l.empty() && (blank(l.back()) || l.back() == '\r')) l.remove_suffix(1);
        lines.push_back(l);
        if (e == text.size()) break;
        at = e + 1;
    }
    std::map<std::string, size_t, std::less<>> given;
    for (size_t k = 0; k < lines.size(); ++k) {
        std::string_view name;
        size_t rest = 0;
        if (names_one(lines[k], &name, &rest) && rest < lines[k].size()) given.emplace(name, k);
    }
    Names names;
    std::optional<Quantity> last;
    std::vector<CalcLine> out(lines.size());
    for (size_t k = 0; k < lines.size(); ++k) {
        const std::string_view line = lines[k];
        if (line.find_first_not_of(" \t") == std::string_view::npos) continue;
        std::string_view name;
        size_t rest = 0;
        const bool one = names_one(line, &name, &rest), named = one && rest < line.size();
        if (one && !named && !names.contains(name)) continue;  // ("R1 =", still being typed)
        if (!named) rest = 0;
        Reader r{.s = line, .names = names, .given = given, .last = last, .why = {}};
        r.i = rest;
        std::optional<UnitSaid> asked;
        int base = 0;
        Quantity v;
        if (named && (name == "in" || name == "to" || name == "ans")) r.wrong(std::string(name) + " cannot be a name here", static_cast<size_t>(name.data() - line.data()), static_cast<size_t>(name.data() - line.data()) + name.size());
        else v = r.all(&asked, &base);
        if (!r.ok()) {
            out[k].kind = CalcLine::kWrong;
            out[k].text = r.why;
            out[k].from = static_cast<u32>(std::min(r.from, line.size() - 1));
            out[k].to = static_cast<u32>(std::clamp(r.to, r.from + 1, std::max(line.size(), r.from + 1)));
            if (named) names[std::string(name)] = {std::nullopt, k};
            continue;
        }
        if (asked && !v.dim.plain()) v.in = asked;
        answer(v, asked, base, r.xored, &out[k]);
        if (named) names[std::string(name)] = {v, k};
        last = std::move(v);
    }
    return out;
}

}  // namespace blit
