#include "numformat.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>

#include "strutil.hpp"

namespace blit {

namespace {

// The floating-point formats: a row each. The mantissa's bits are those kept.
struct FloatFormat {
    std::string_view name;
    u32 bits, mantissa;
    NumFormat::Special special;
    std::string_view also, also2;  // (PyTorch's name, NumPy's or ml_dtypes')
};
constexpr FloatFormat kFloats[] = {
    {"f16", 16, 10, NumFormat::kIeee, "float16", "half"},
    {"bf16", 16, 7, NumFormat::kIeee, "bfloat16", "bfloat"},
    {"e4m3", 8, 3, NumFormat::kNanLast, "float8_e4m3fn", "fp8"},
    {"e5m2", 8, 2, NumFormat::kIeee, "float8_e5m2", "fp8_e5m2"},
    {"e4m3fnuz", 8, 3, NumFormat::kNanMinusZero, "float8_e4m3fnuz", "fp8_e4m3fnuz"},
    {"e5m2fnuz", 8, 2, NumFormat::kNanMinusZero, "float8_e5m2fnuz", "fp8_e5m2fnuz"},
    {"f32", 32, 23, NumFormat::kIeee, "float32", "float"},
    {"f64", 64, 52, NumFormat::kIeee, "float64", "double"},
};

bool whole_number(std::string_view s, u32* v) {
    const auto r = std::from_chars(s.data(), s.data() + s.size(), *v);
    return !s.empty() && r.ec == std::errc() && r.ptr == s.data() + s.size();
}

i32 float_bias(const NumFormat& f) { return (1 << (f.bits - f.frac - 2)) - (f.special == NumFormat::kNanMinusZero ? 0 : 1); }

// The bits of its largest number.
u64 float_last(const NumFormat& f) {
    const u64 all = f.mask() >> 1;
    return f.special == NumFormat::kNanMinusZero ? all : f.special == NumFormat::kNanLast ? all - 1 : (all >> f.frac << f.frac) - 1;
}

// Rounded once, from the double itself, a half to even.
u64 float_bits(double v, const NumFormat& f, bool* fits) {
    if (f.bits == 64) return std::bit_cast<u64>(v);
    const u64 sign = std::signbit(v) ? 1ull << (f.bits - 1) : 0, last = float_last(f);
    const double a = std::fabs(v);
    if (a == 0) return f.special == NumFormat::kNanMinusZero ? 0 : sign;
    const i32 bias = float_bias(f), least = 1 - bias;
    const i32 e = std::max(std::ilogb(a), least);  // (below `least`: a subnormal, on its scale)
    if (e > static_cast<i32>(last >> f.frac) - bias) return *fits = false, sign | last;
    // (The mantissa's leading 1, added in, makes the exponent one more.)
    const u64 made = (static_cast<u64>(e + bias - 1) << f.frac) + static_cast<u64>(std::nearbyint(std::ldexp(a, static_cast<i32>(f.frac) - e)));
    if (made > last) return *fits = false, sign | last;
    return made || f.special != NumFormat::kNanMinusZero ? sign | made : 0;
}

}  // namespace

std::string NumFormat::text() const {
    if (kind == kFloat) {
        for (const FloatFormat& k : kFloats)
            if (k.bits == bits && k.mantissa == frac && k.special == special) return std::string(k.name);
    }
    if (frac) return (kind == kSigned ? "Q" : "UQ") + std::to_string(bits - frac) + "." + std::to_string(frac);
    return (kind == kSigned ? "i" : "u") + std::to_string(bits);
}

bool num_format_parse(std::string_view s, NumFormat* out, std::string* why) {
    const std::string low = str_lower(s);
    std::string_view t = low;
    for (const FloatFormat& k : kFloats)
        if (t == k.name || t == k.also || t == k.also2) return *out = {NumFormat::kFloat, k.bits, k.mantissa, k.special}, true;
    const bool fixed = t.starts_with("q") || t.starts_with("uq");
    const bool is_signed = !t.starts_with("u");
    if (fixed) {
        t.remove_prefix(is_signed ? 1 : 2);
        const size_t dot = t.find('.');
        u32 m = 0, n = 0;
        if (dot != std::string_view::npos && whole_number(t.substr(0, dot), &m) && whole_number(t.substr(dot + 1), &n)) {
            if (is_signed && m == 0) return *why = "a signed Qm.n counts the sign in m: Q1." + std::to_string(n), false;
            if (m > 64 || n > 64 || m + n < 1 || m + n > 64) return *why = "a number has 1 to 64 bits", false;
            return *out = {is_signed ? NumFormat::kSigned : NumFormat::kUnsigned, m + n, n}, true;
        }
    } else {
        if (t.ends_with("_t")) t.remove_suffix(2);
        for (const std::string_view p : {"uint", "int", "u", "i", "s"}) {
            u32 bits = 0;
            if (!t.starts_with(p) || !whole_number(t.substr(p.size()), &bits)) continue;
            if (bits < 1 || bits > 64) return *why = "a number has 1 to 64 bits", false;
            return *out = {is_signed ? NumFormat::kSigned : NumFormat::kUnsigned, bits, 0}, true;
        }
    }
    *why = "\"" + std::string(s) + "\" is no format: u8, i16, Q1.15, UQ0.16, f16, bf16, e4m3, e5m2, f32, f64";
    return false;
}

bool num_encode(const CalcValue& v, const NumFormat& f, NumRound round, bool wrap, u64* raw, bool* fits) {
    *fits = true;
    if (v.is_float && !std::isfinite(v.f)) return false;
    if (f.kind == NumFormat::kFloat) return *raw = float_bits(v.is_float ? v.f : static_cast<double>(v.i), f, fits), true;
    const bool is_signed = f.kind == NumFormat::kSigned;
    const u64 most = is_signed ? f.mask() >> 1 : f.mask(), least = is_signed ? most + 1 : 0;  // (their bits)
    if (!v.is_float && f.frac == 0) {
        *raw = static_cast<u64>(v.i) & f.mask();
        if (f.bits == 64) return true;
        const i64 hi = static_cast<i64>(most), lo = is_signed ? -hi - 1 : 0;
        *fits = v.i >= lo && v.i <= hi;
        if (!*fits && !wrap) *raw = v.i < lo ? least : most;
        return true;
    }
    double x = std::ldexp(v.is_float ? v.f : static_cast<double>(v.i), static_cast<i32>(f.frac));
    if (!std::isfinite(x)) return *fits = false, *raw = x < 0 ? least : most, true;
    x = round == NumRound::kFloor ? std::floor(x) : round == NumRound::kZero ? std::trunc(x) : std::round(x);
    const double end = std::ldexp(1.0, static_cast<i32>(f.bits) - (is_signed ? 1 : 0));  // (the first too large)
    if (x < (is_signed ? -end : 0) || x >= end) {
        *fits = false;
        if (!wrap) return *raw = x < 0 ? least : most, true;
        const double turn = std::ldexp(1.0, static_cast<i32>(f.bits));
        x = std::fmod(x, turn);
        if (x < 0) x += turn;
        *raw = x >= turn ? 0 : static_cast<u64>(x);
        return true;
    }
    *raw = (x < 0 ? static_cast<u64>(static_cast<i64>(x)) : static_cast<u64>(x)) & f.mask();
    return true;
}

i64 num_signed(u64 raw, const NumFormat& f) {
    if (f.kind == NumFormat::kSigned && f.bits < 64 && raw >> (f.bits - 1) & 1) raw |= ~f.mask();
    return static_cast<i64>(raw);
}

double num_value(u64 raw, const NumFormat& f) {
    if (f.kind != NumFormat::kFloat) return std::ldexp(f.kind == NumFormat::kSigned ? static_cast<double>(num_signed(raw, f)) : static_cast<double>(raw), -static_cast<i32>(f.frac));
    if (f.bits == 64) return std::bit_cast<double>(raw);
    const u64 mantissa = raw & ((1ull << f.frac) - 1), size = raw & (f.mask() >> 1);
    if (f.special == NumFormat::kNanMinusZero ? raw == 1ull << (f.bits - 1) : size > float_last(f)) {
        const bool infinite = f.special == NumFormat::kIeee && !mantissa;
        return !infinite ? std::numeric_limits<double>::quiet_NaN() : raw >> (f.bits - 1) & 1 ? -HUGE_VAL : HUGE_VAL;
    }
    const i32 e = static_cast<i32>(size >> f.frac), bias = float_bias(f);
    const double a = e ? std::ldexp(static_cast<double>(mantissa | 1ull << f.frac), e - bias - static_cast<i32>(f.frac)) : std::ldexp(static_cast<double>(mantissa), 1 - bias - static_cast<i32>(f.frac));
    return raw >> (f.bits - 1) & 1 ? -a : a;
}

double num_float_max(const NumFormat& f) { return f.bits == 64 ? std::numeric_limits<double>::max() : num_value(float_last(f), f); }

double num_float_normal(const NumFormat& f) { return std::ldexp(1.0, 1 - float_bias(f)); }

double num_float_step(double v, const NumFormat& f) {
    const i32 least = 1 - float_bias(f), most = static_cast<i32>(float_last(f) >> f.frac) - float_bias(f);
    const i32 e = v == 0 || !std::isfinite(v) ? least : std::clamp(std::ilogb(v), least, most);
    return std::ldexp(1.0, e - static_cast<i32>(f.frac));
}

FloatClass num_float_class(u64 raw, const NumFormat& f) {
    const u64 size = raw & (f.mask() >> 1), last = float_last(f);
    if (f.special == NumFormat::kNanMinusZero && (raw & f.mask()) == 1ull << (f.bits - 1)) return FloatClass::kNan;
    if (size > last) {
        if (f.special != NumFormat::kIeee) return FloatClass::kNan;
        return size == last + 1 ? FloatClass::kInfinite : size >> (f.frac - 1) & 1 ? FloatClass::kQuietNan : FloatClass::kSignalNan;
    }
    return !size ? FloatClass::kZero : size >> f.frac ? FloatClass::kNormal : FloatClass::kSubnormal;
}

namespace {

bool is_nan(FloatClass c) { return c == FloatClass::kQuietNan || c == FloatClass::kSignalNan || c == FloatClass::kNan; }

// A decimal number's digits, with no zeros before or after them, and where
// its point is: 0.DIGITS * 10^point. ("" for 0.) False: it is not one.
bool decimal_read(std::string_view s, std::string* digits, i64* point) {
    digits->clear();
    *point = 0;
    bool any = false, after = false;
    size_t i = 0;
    for (; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '.' && !after) after = true;
        else if (c < '0' || c > '9') break;
        else {
            any = true;
            if (c != '0' || !digits->empty()) *digits += c, *point += !after;
            else if (after) --*point;
        }
    }
    if (!any) return false;
    if (i < s.size()) {
        if (s[i] != 'e' && s[i] != 'E') return false;
        ++i;
        const bool less = i < s.size() && s[i] == '-';
        if (i < s.size() && (s[i] == '-' || s[i] == '+')) ++i;
        if (i == s.size()) return false;
        i64 e = 0;
        for (; i < s.size(); ++i) {
            if (s[i] < '0' || s[i] > '9') return false;
            e = std::min<i64>(e * 10 + (s[i] - '0'), 1'000'000'000);
        }
        *point += less ? -e : e;
    }
    while (digits->ends_with('0')) digits->pop_back();
    return true;
}

}  // namespace

bool num_float_next(u64 raw, const NumFormat& f, bool up, u64* out) {
    if (is_nan(num_float_class(raw, f))) return false;
    const u64 sign = 1ull << (f.bits - 1), size = raw & (f.mask() >> 1), end = float_last(f) + (f.special == NumFormat::kIeee);
    if (!size) return *out = (up ? 0 : sign) | 1, true;
    if (((raw & sign) != 0) != up) return size < end && (*out = (raw & sign) | (size + 1), true);
    return *out = (size == 1 && f.special == NumFormat::kNanMinusZero ? 0 : raw & sign) | (size - 1), true;
}

bool num_float_apart(u64 a, u64 b, const NumFormat& f, u64* steps) {
    if (is_nan(num_float_class(a, f)) || is_nan(num_float_class(b, f))) return false;
    const u64 sign = 1ull << (f.bits - 1), x = a & (f.mask() >> 1), y = b & (f.mask() >> 1);
    return *steps = (a & sign) != (b & sign) ? x + y : x > y ? x - y : y - x, true;
}

FloatMade num_float_make(bool negative, u64 sig, i32 exp, const NumFormat& f, FloatRound round) {
    FloatMade out;
    const u64 sign = negative ? 1ull << (f.bits - 1) : 0, last = float_last(f);
    if (!sig) return out.raw = sign, out;
    const i32 bias = float_bias(f), frac = static_cast<i32>(f.frac);
    const i32 top = 63 - std::countl_zero(sig) + exp, e = std::max(top, 1 - bias);  // (the exponent; below the least: a subnormal's)
    const i32 drop = e - frac - exp;                                                 // (sig's bits below the last one kept)
    u64 kept = 0, rest = 0;
    if (drop <= 0) kept = sig << -drop;
    else if (drop < 64) kept = sig >> drop, rest = sig & ((1ull << drop) - 1);
    else rest = sig;
    if (rest) {
        const u64 half = drop < 64 ? 1ull << (drop - 1) : ~0ull;
        out.left = rest < half ? FloatMade::kLess : rest == half ? FloatMade::kTie : FloatMade::kMore;
        const bool nearest = round == FloatRound::kEven || round == FloatRound::kAway;
        const bool more = nearest ? out.left == FloatMade::kMore || (out.left == FloatMade::kTie && (round == FloatRound::kAway || kept & 1)) : round == (negative ? FloatRound::kDown : FloatRound::kUp);
        const double part = std::ldexp(static_cast<double>(rest), -drop);
        kept += more;
        out.off = more ? 1 - part : part;
        out.moved = more != negative ? 1 : -1;
    }
    // (The mantissa's leading 1, added in, makes the exponent one more.)
    if (e <= bias + 1) out.raw = (static_cast<u64>(e + bias - 1) << f.frac) + kept;
    if (e <= bias + 1 && out.raw <= last) return out.raw |= sign, out;
    const bool held = round == FloatRound::kZero || round == (negative ? FloatRound::kUp : FloatRound::kDown);
    out.too_large = true, out.off = 0;
    out.raw = sign | (held ? last : last + 1);
    out.moved = held != negative ? -1 : 1;
    return out;
}

bool num_float_open(u64 raw, const NumFormat& f, bool* negative, u64* sig, i32* exp) {
    const FloatClass c = num_float_class(raw, f);
    if (c == FloatClass::kInfinite || is_nan(c)) return false;
    const u64 size = raw & (f.mask() >> 1);
    const i32 e = static_cast<i32>(size >> f.frac);
    *negative = raw >> (f.bits - 1) & 1;
    *sig = (size & ((1ull << f.frac) - 1)) | (e ? 1ull << f.frac : 0);
    *exp = std::max(e, 1) - float_bias(f) - static_cast<i32>(f.frac);
    return true;
}

FloatMade num_float_to(u64 raw, const NumFormat& from, const NumFormat& to, FloatRound round) {
    bool negative = false;
    u64 sig = 0;
    i32 exp = 0;
    if (num_float_open(raw, from, &negative, &sig, &exp)) return num_float_make(negative, sig, exp, to, round);
    FloatMade out;
    out.raw = (raw >> (from.bits - 1) & 1) << (to.bits - 1) | (float_last(to) + 1);
    if (num_float_class(raw, from) == FloatClass::kInfinite) return out;
    const u64 quiet = 1ull << (to.frac - 1), had = raw & ((1ull << (from.frac - 1)) - 1);
    const i32 less = static_cast<i32>(from.frac) - static_cast<i32>(to.frac);
    out.raw |= quiet | (less >= 0 ? had >> less : had << -less);
    if (less > 0 && had & ((1ull << less) - 1)) out.left = FloatMade::kLess;
    return out;
}

bool num_float_read(std::string_view text, const NumFormat& f, FloatRound round, FloatMade* out) {
    const bool negative = text.starts_with('-');
    if (negative || text.starts_with('+')) text.remove_prefix(1);
    std::string digits, near;
    i64 point = 0, at = 0;
    if (!decimal_read(text, &digits, &point)) return false;
    if (digits.empty()) return *out = num_float_make(negative, 0, 0, f, round), true;
    // The nearest double, and on which side of it the number is: two bits
    // more than a double has say all that rounding asks.
    const double d = std::strtod(std::string(text).c_str(), nullptr);
    if (!std::isfinite(d)) return *out = num_float_make(negative, 1, 2000, f, round), true;
    if (d == 0) return *out = num_float_make(negative, 1, -2000, f, round), true;
    char b[840];  // (a double's digits are 767 at most)
    std::snprintf(b, sizeof b, "%.800e", d);
    (void)decimal_read(b, &near, &at);
    const int side = point != at ? (point > at ? 1 : -1) : digits.compare(near);
    bool no = false;
    u64 sig = 0;
    i32 exp = 0;
    (void)num_float_open(std::bit_cast<u64>(d), {NumFormat::kFloat, 64, 52}, &no, &sig, &exp);
    *out = num_float_make(negative, sig * 4 + (side > 0 ? 1 : 0) - (side < 0 ? 1 : 0), exp - 2, f, round);
    return true;
}

}  // namespace blit
