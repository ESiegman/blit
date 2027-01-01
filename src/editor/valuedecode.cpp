#include "valuedecode.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>

#include "base64.hpp"
#include "calc.hpp"
#include "json.hpp"
#include "numbercol.hpp"
#include "numformat.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// What a form is; a ValueForm's id is this and a number of its own (the
// floating-point format, the time's unit, the claim).
enum What : u32 { kDec, kHex, kOct, kBin, kSigned, kUnsignedForm, kChar, kSwapped, kReal, kFloatValue, kFloatBits, kFloatParts, kFloatSwapped, kTimeUtc, kTimeLocal, kText, kBytes, kHeader, kPayload, kClaim };
constexpr u32 id_of(What w, size_t arg = 0) { return static_cast<u32>(w) << 24 | static_cast<u32>(arg); }
constexpr What what_of(u32 id) { return static_cast<What>(id >> 24); }
constexpr size_t arg_of(u32 id) { return id & 0xFFFFFF; }

bool digit10(char c) { return c >= '0' && c <= '9'; }
bool lower(char c) { return c >= 'a' && c <= 'z'; }
bool upper(char c) { return c >= 'A' && c <= 'Z'; }

// ---- numbers

// The floating-point formats a value's bits may be in. `split`: its parts are said in the hover.
struct FloatOf {
    const char* name;
    NumFormat format;
    bool split;
};
constexpr FloatOf kFloats[] = {
    {"f16", {NumFormat::kFloat, 16, 10}, true},
    {"bf16", {NumFormat::kFloat, 16, 7}, false},
    {"f32", {NumFormat::kFloat, 32, 23}, true},
    {"f64", {NumFormat::kFloat, 64, 52}, true},
};

u64 low_bits(u32 bits) { return bits >= 64 ? ~0ull : (1ull << bits) - 1; }
u32 bits_in(u64 v) { return v ? 64 - static_cast<u32>(__builtin_clzll(v)) : 0; }
// The size a number of so many bits is kept in.
u32 kept_in(u32 bits) { return bits <= 8 ? 8 : bits <= 16 ? 16 : bits <= 32 ? 32 : 64; }
// That of -v, as two's complement.
u32 kept_in_negative(u64 v) { return v ? kept_in(bits_in(v - 1) + 1) : 8; }

u64 swapped(u64 v, u32 bits) { return __builtin_bswap64(v) >> (64 - bits); }

struct Number {
    ColumnNumber n;
    u32 digits_bits = 0;  // the bits its digits are written for (hexadecimal, binary, a Verilog size), else 0
    u32 width = 8;        // the bits it is taken to be kept in
    // Its bits, in so many.
    u64 raw(u32 bits) const { return (n.negative ? ~n.value + 1 : n.value) & low_bits(bits); }
};

bool read_number(std::string_view line, size_t at, bool c_octal, Number* out) {
    if (line.empty()) return false;
    at = std::min(at, line.size() - 1);
    out->n = {};
    for (ColumnNumber& n : numbers_in(line, 0, line.size(), c_octal))
        if (n.start <= at && at < n.end) out->n = std::move(n);
    ColumnNumber& n = out->n;
    if (!n.end) {  // (Verilog's 'hFF, with no size before it)
        NumberLit l;
        if (!number_at(line, at, &l, c_octal) || !l.verilog || !l.width.empty() || l.too_large) return false;
        n.start = l.start, n.end = l.end, n.value = l.value;
        n.style.base = l.base, n.style.prefix = l.suffix;
    }
    if (n.too_large) return false;
    if (n.is_real) return true;
    NumberStyle& s = n.style;
    const std::string_view body = line.substr(n.start, n.end - n.start - s.suffix.size()).substr(s.prefix.size() + (n.negative ? 1 : 0));
    const u32 digits = static_cast<u32>(std::ranges::count_if(body, [](char c) { return c != '_' && c != '\''; }));
    const bool verilog = s.prefix.contains('\'');
    out->digits_bits = s.bits ? static_cast<u32>(s.bits) : verilog ? 0 : s.base == 16 ? digits * 4 : s.base == 2 ? digits : 0;
    if (s.bits) out->width = static_cast<u32>(s.bits);
    else if (n.negative) out->width = kept_in_negative(n.value);
    else out->width = kept_in(std::max(bits_in(n.value), out->digits_bits));
    // (0x10 stays two digits, though none of them is a zero in front.)
    if (!s.width && ((s.base == 16 && digits % 2 == 0) || (s.base == 2 && digits % 4 == 0))) s.width = digits;
    return true;
}

// The shortest number that reads back as these bits.
std::string shortest(u64 raw, const NumFormat& f) {
    const double v = num_value(raw, f);
    const u64 exponent = (low_bits(f.bits - 1) >> f.frac) << f.frac;
    if ((raw & exponent) == exponent) return raw & low_bits(f.frac) ? "nan" : raw >> (f.bits - 1) & 1 ? "-inf" : "inf";
    char b[64];
    for (int p = 1; p <= 17; ++p) {
        std::snprintf(b, sizeof b, "%.*g", p, v);
        u64 again = 0;
        bool fits = false;
        if (num_encode({true, 0, std::strtod(b, nullptr)}, f, NumRound::kNearest, false, &again, &fits) && fits && again == raw) break;
    }
    return b;
}

std::string hex(u64 v, u32 bits) { return hex_u64(v, static_cast<int>((bits + 3) / 4)); }

struct Parts {
    u64 sign, exponent, fraction, exponent_most;
    i32 bias;
};
Parts parts_of(u64 raw, const NumFormat& f) {
    const u64 most = low_bits(f.bits - 1 - f.frac);
    return {raw >> (f.bits - 1) & 1, raw >> f.frac & most, raw & low_bits(f.frac), most, static_cast<i32>(most >> 1)};
}

std::string parts_text(u64 raw, const NumFormat& f) {
    const Parts p = parts_of(raw, f);
    return std::to_string(p.sign) + " " + std::to_string(p.exponent) + " " + hex(p.fraction, f.frac);
}

// "f32 1.5: sign 0, exponent 127 (2^0), fraction 0x400000 (x1.5)"
std::string parts_said(const char* name, u64 raw, const NumFormat& f) {
    const Parts p = parts_of(raw, f);
    std::string out = std::string(name) + " " + shortest(raw, f) + ": sign " + std::to_string(p.sign) + ", exponent " + std::to_string(p.exponent);
    const bool special = p.exponent == p.exponent_most;
    if (!special) out += " (2^" + std::to_string(p.exponent ? static_cast<i32>(p.exponent) - p.bias : 1 - p.bias) + ")";
    out += ", fraction " + hex(p.fraction, f.frac);
    if (!special) {
        char b[48];
        std::snprintf(b, sizeof b, " (\xC3\x97%.6g)", (p.exponent ? 1.0 : 0.0) + std::ldexp(static_cast<double>(p.fraction), -static_cast<i32>(f.frac)));
        out += b;
    }
    if (const FloatClass c = num_float_class(raw, f); c == FloatClass::kSubnormal || (special && p.fraction)) out += " (" + value_float_kind(raw, f) + ")";
    return out;
}

// "next to it in f32: 0.99999994 and 1.0000001" ("" for a NaN)
std::string next_said(const char* name, u64 raw, const NumFormat& f) {
    std::string out;
    for (const bool up : {false, true})
        if (u64 to = 0; num_float_next(raw, f, up, &to)) out += (out.empty() ? "" : " and ") + shortest(to, f);
    return out.empty() ? out : std::string("next to it in ") + name + ": " + out;
}

// A literal's digits with nothing between them, if it is a decimal one.
std::string digits_of(std::string_view s) {
    std::string out;
    for (const char c : s)
        if (c != '_' && c != '\'') out += c;
    return out;
}

// A whole number typed: a literal of any base with a sign, or something to work out.
bool typed_whole(std::string_view typed, bool* negative, u64* v, std::string* why) {
    const std::string_view t = str_trim(typed);
    if (const std::vector<ColumnNumber> all = numbers_in(t, 0, t.size(), false); all.size() == 1 && all[0].start == 0 && all[0].end == t.size() && !all[0].is_real) {
        if (all[0].too_large) return *why = "that is larger than 64 bits", false;
        return *negative = all[0].negative && all[0].value, *v = all[0].value, true;
    }
    CalcValue c;
    if (!calc_eval(t, &c, why)) return false;
    if (c.is_float) {
        if (c.f != std::rint(c.f) || std::fabs(c.f) >= 9.2e18) return *why = "that is not a whole number of 64 bits", false;
        c.i = static_cast<i64>(c.f);
    }
    *negative = c.i < 0;
    *v = c.i < 0 ? ~static_cast<u64>(c.i) + 1 : static_cast<u64>(c.i);
    return true;
}

// A number typed as the bits of so many (a negative one: as two's complement).
bool typed_bits(std::string_view typed, u32 bits, u64* raw, std::string* why) {
    bool negative = false;
    u64 v = 0;
    if (!typed_whole(typed, &negative, &v, why)) return false;
    if (negative ? v - 1 > low_bits(bits - 1) : v > low_bits(bits)) return *why = "that does not fit in " + std::to_string(bits) + " bits", false;
    return *raw = (negative ? ~v + 1 : v) & low_bits(bits), true;
}

// A floating-point value typed, as the format's bits.
bool typed_float(std::string_view typed, const FloatOf& f, u64* raw, std::string* why) {
    const std::string t = str_lower(str_trim(typed));
    const NumFormat& n = f.format;
    const u64 infinite = low_bits(n.bits - 1) & ~low_bits(n.frac);
    if (t == "inf" || t == "+inf") return *raw = infinite, true;
    if (t == "-inf") return *raw = infinite | 1ull << (n.bits - 1), true;
    if (t == "nan") return *raw = infinite | 1ull << (n.frac - 1), true;
    if (FloatMade m; num_float_read(t, n, FloatRound::kEven, &m)) {  // (from its digits: a double between would round it twice)
        if (m.too_large) return *why = std::string("that is too large for ") + f.name, false;
        return *raw = m.raw, true;
    }
    CalcValue c;
    bool fits = true;
    // (-0.0, which the calculator would make 0 - 0.0.)
    if (t.starts_with('-')) {
        if (!calc_eval(std::string_view(t).substr(1), &c, why)) return false;
        if (!(c.is_float ? c.f == 0 : c.i == 0) && !calc_eval(t, &c, why)) return false;
        if (c.is_float ? c.f == 0 : c.i == 0) c = {true, 0, -0.0};
    } else if (!calc_eval(t, &c, why)) {
        return false;
    }
    if (!num_encode(c, n, NumRound::kNearest, false, raw, &fits)) return *why = "that is not a number", false;
    if (!fits) return *why = std::string("that is too large for ") + f.name, false;
    return true;
}

// The parts typed: "0 127 0x400000", commas between them if wanted.
bool typed_parts(std::string_view typed, const NumFormat& f, u64* raw, std::string* why) {
    std::string t(typed);
    std::ranges::replace(t, ',', ' ');
    std::vector<std::string_view> words;
    for (const std::string_view w : str_split(t, ' '))
        if (!w.empty()) words.push_back(w);
    if (words.size() != 3) return *why = "type its sign, its exponent and its fraction, blanks between them", false;
    const u32 bits[3] = {1, f.bits - 1 - f.frac, f.frac};
    *raw = 0;
    for (size_t i = 0; i < 3; ++i) {
        bool negative = false;
        u64 v = 0;
        if (!typed_whole(words[i], &negative, &v, why)) return false;
        if (negative || v > low_bits(bits[i])) return *why = std::string(i == 0 ? "the sign" : i == 1 ? "the exponent" : "the fraction") + " has " + std::to_string(bits[i]) + (bits[i] == 1 ? " bit" : " bits"), false;
        *raw = *raw << bits[i] | v;
    }
    return true;
}

// An integer literal with another value, or with other bits of so many.
bool put_whole(const Number& m, bool negative, u64 v, std::string* text, std::string* why) {
    const NumberStyle& s = m.n.style;
    if (!negative || m.n.negative || (s.base == 10 && s.prefix.empty())) return number_written(s, negative, v, text, why);
    // (0xfb for -5: a base that is written with no sign.)
    if (s.bits && v - 1 > low_bits(static_cast<u32>(s.bits) - 1)) return *why = "that does not fit in " + std::to_string(s.bits) + " bits", false;
    const u32 bits = s.bits ? static_cast<u32>(s.bits) : std::max(m.width, kept_in_negative(v));
    return number_written(s, false, (~v + 1) & low_bits(bits), text, why);
}
bool put_bits(const Number& m, u64 raw, u32 bits, std::string* text, std::string* why) {
    if (m.n.negative && raw >> (bits - 1) & 1) return number_written(m.n.style, true, (~raw + 1) & low_bits(bits), text, why);
    return number_written(m.n.style, false, raw, text, why);
}
// A floating-point literal with the value of these bits.
bool put_real(const Number& m, u64 raw, const NumFormat& f, std::string* text, std::string* why) {
    const std::string s = shortest(raw, f);
    if (s.contains('n')) return *why = "a literal cannot be infinite or no number", false;
    return *text = number_written(m.n.style, std::strtod(s.c_str(), nullptr)), true;
}

// ---- times

constexpr const char* kUnits[] = {"seconds", "milliseconds", "microseconds", "nanoseconds"};
constexpr i64 kPerSecond[] = {1, 1'000, 1'000'000, 1'000'000'000};
constexpr i64 kTimeFrom = 1'000'000'000, kTimeTo = 4'102'444'800;  // (2001 to 2100: a number in it counts to a time)

// The unit in which a whole number is a time of those years (-1: none).
int time_unit(u64 v) {
    for (int u = 0; u < 4; ++u)
        if (v >= static_cast<u64>(kTimeFrom * kPerSecond[u]) && v / static_cast<u64>(kPerSecond[u]) < static_cast<u64>(kTimeTo)) return u;
    return -1;
}

// "2023-11-14 22:13:20.5 UTC", or with how far ahead of UTC it is.
std::string time_text(i64 seconds, i64 nanos, int digits, const i64* ahead) {
    namespace ch = std::chrono;
    const ch::sys_seconds t{ch::seconds{seconds + (ahead ? *ahead : 0)}};
    const ch::sys_days day = ch::floor<ch::days>(t);
    const ch::year_month_day d{day};
    const i64 s = (t - day).count();
    char b[96];
    std::snprintf(b, sizeof b, "%04d-%02u-%02u %02d:%02d:%02d", static_cast<int>(d.year()), static_cast<unsigned>(d.month()), static_cast<unsigned>(d.day()), static_cast<int>(s / 3600), static_cast<int>(s / 60 % 60), static_cast<int>(s % 60));
    std::string out = b;
    if (digits) {
        std::snprintf(b, sizeof b, ".%09lld", static_cast<long long>(nanos));
        out += std::string_view(b).substr(0, static_cast<size_t>(digits) + 1);
    }
    if (!ahead) return out + " UTC";
    const i64 m = std::abs(*ahead) / 60;
    std::snprintf(b, sizeof b, " %c%02d:%02d", *ahead < 0 ? '-' : '+', static_cast<int>(m / 60), static_cast<int>(m % 60));
    return out + b;
}

// A date typed: 2026-01-31, with 12:00[:00[.5]] after a blank or a T, and
// Z, UTC or +01:00 after that; `local`: with none, it is local time.
bool time_typed(std::string_view typed, i64 (*local)(i64), i64* seconds, i64* nanos) {
    namespace ch = std::chrono;
    std::string_view t = str_trim(typed);
    const auto number = [&](size_t most, i64* v) {
        size_t n = 0;
        *v = 0;
        while (n < t.size() && n < most && digit10(t[n])) *v = *v * 10 + (t[n++] - '0');
        t.remove_prefix(n);
        return n;
    };
    const auto take = [&](char c) { return t.starts_with(c) ? (t.remove_prefix(1), true) : false; };
    i64 y = 0, mo = 0, d = 0, h = 0, mi = 0, s = 0;
    if (number(4, &y) != 4 || !take('-') || !number(2, &mo) || !take('-') || !number(2, &d)) return false;
    const ch::year_month_day day{ch::year{static_cast<int>(y)}, ch::month{static_cast<unsigned>(mo)}, ch::day{static_cast<unsigned>(d)}};
    if (!day.ok()) return false;
    *nanos = 0;
    if (t.size() > 1 && (t[0] == ' ' || t[0] == 'T' || t[0] == 't') && digit10(t[1])) {
        t.remove_prefix(1);
        if (!number(2, &h) || !take(':') || number(2, &mi) != 2) return false;
        if (take(':') && number(2, &s) != 2) return false;
        if (take('.')) {
            const size_t n = number(9, nanos);
            if (!n) return false;
            for (size_t k = n; k < 9; ++k) *nanos *= 10;
        }
        if (h > 23 || mi > 59 || s > 59) return false;
    }
    *seconds = ch::sys_seconds{ch::sys_days{day}}.time_since_epoch().count() + h * 3600 + mi * 60 + s;
    t = str_trim(t);
    const std::string zone = str_lower(t);
    if (zone == "z" || zone == "utc" || zone == "gmt") return true;
    if (zone.empty()) {
        if (local) *seconds -= local(*seconds - local(*seconds));
        return true;
    }
    const bool west = t[0] == '-';
    if (!west && t[0] != '+') return false;
    t.remove_prefix(1);
    i64 zh = 0, zm = 0;
    if (number(2, &zh) != 2) return false;
    take(':');
    if (!t.empty() && number(2, &zm) != 2) return false;
    if (!t.empty() || zh > 14 || zm > 59) return false;
    *seconds -= (west ? -1 : 1) * (zh * 3600 + zm * 60);
    return true;
}
constexpr const char* kNoTime = "that is no time: type it as 2026-01-31 12:00:00, with Z or +01:00 after it if wanted";

// ---- the number's forms

struct Out {
    DecodedValue* v;
    int form(std::string name, std::string text, u32 id) const {
        v->forms.push_back({std::move(name), std::move(text), id});
        return static_cast<int>(v->forms.size()) - 1;
    }
    void row(std::string text, int at = -1, bool muted = false) const { v->rows.push_back({std::move(text), at, muted}); }
};

void time_forms(const Out& out, i64 seconds, i64 nanos, int digits, int unit, const ValueAsk& ask, bool said) {
    const std::string utc = time_text(seconds, nanos, digits, nullptr);
    const int at = out.form("time, UTC", utc, id_of(kTimeUtc, static_cast<size_t>(unit)));
    if (said) out.row("time " + utc + " (" + kUnits[unit] + " since 1970)", at);
    const i64 ahead = ask.local ? ask.local(seconds) : 0;
    if (!ahead) return;
    const std::string here = time_text(seconds, nanos, digits, &ahead);
    const int near = out.form("time, local", here, id_of(kTimeLocal, static_cast<size_t>(unit)));
    if (said) out.row("local " + here, near);
}

void real_forms(const Number& m, std::string_view line, const ValueAsk& ask, const Out& out) {
    const double v = m.n.real;
    const std::string written(line.substr(m.n.start, m.n.end - m.n.start - m.n.style.suffix.size()));
    out.form("decimal", written, id_of(kReal));
    char b[96];
    std::snprintf(b, sizeof b, "double %.17g", v);
    out.row(b, 0);
    const bool single = m.n.style.suffix == "f" || m.n.style.suffix == "F";
    std::string bits = "bits:", turned = "bytes swapped:";
    std::vector<std::pair<std::string, int>> split;
    for (const size_t i : {2u, 3u, 0u, 1u}) {
        const FloatOf& f = kFloats[i];
        const std::string name = f.name;
        FloatMade made;
        if (!num_float_read(digits_of(written), f.format, FloatRound::kEven, &made) || made.too_large) continue;
        const u64 raw = made.raw;
        out.form(name, shortest(raw, f.format), id_of(kFloatValue, i));
        out.form(name + " bits", hex(raw, f.format.bits), id_of(kFloatBits, i));
        const int parts = out.form(name + " sign exponent fraction", parts_text(raw, f.format), id_of(kFloatParts, i));
        out.form(name + " bytes swapped", hex(swapped(raw, f.format.bits), f.format.bits), id_of(kFloatSwapped, i));
        if (!f.split || (single && f.format.bits == 64)) continue;
        bits += " " + name + " " + hex(raw, f.format.bits) + " ";
        turned += " " + name + " " + hex(swapped(raw, f.format.bits), f.format.bits) + " ";
        split.emplace_back(parts_said(f.name, raw, f.format), parts);
    }
    if (!split.empty()) {
        // (The numbers next to it: of the format it is written for.)
        const FloatOf& own = kFloats[single ? 2 : 3];
        FloatMade made;
        const std::string next = num_float_read(digits_of(written), own.format, FloatRound::kEven, &made) && !made.too_large ? next_said(own.name, made.raw, own.format) : std::string();
        out.row(bits.substr(0, bits.size() - 1));
        for (auto& [text, at] : split) out.row(std::move(text), at);
        if (!next.empty()) out.row(next);
        out.row(turned.substr(0, turned.size() - 1));
    }
    if (v >= static_cast<double>(kTimeFrom) && v < static_cast<double>(kTimeTo)) {
        const i64 micros = std::llround(v * 1e6), rest = micros % 1'000'000;
        time_forms(out, micros / 1'000'000, rest * 1000, rest ? 6 : 0, 0, ask, true);
    }
}

std::string escaped(std::string_view s);

void whole_forms(const Number& m, std::string_view line, const ValueAsk& ask, const Out& out) {
    const ColumnNumber& n = m.n;
    const u32 w = m.width;
    const u64 raw = m.raw(w);
    const auto in_base = [&](int base, const char* prefix) {
        NumberStyle s;
        s.base = base, s.prefix = prefix;
        std::string text, why;
        (void)number_written(s, false, raw, &text, &why);
        return text;
    };
    const std::string dec = (n.negative ? "-" : "") + std::to_string(n.value);
    out.form("hex", n.negative ? hex(raw, w) : in_base(16, "0x"), id_of(kHex));
    const int at_dec = out.form("decimal", dec, id_of(kDec));
    out.form("octal", in_base(8, "0o"), id_of(kOct));
    out.form("binary", in_base(2, "0b"), id_of(kBin));
    const NumFormat as_signed{NumFormat::kSigned, w, 0};
    if (n.negative) out.form("u" + std::to_string(w), std::to_string(raw), id_of(kUnsignedForm));
    else if (raw >> (w - 1) & 1) out.form("i" + std::to_string(w), std::to_string(num_signed(raw, as_signed)), id_of(kSigned));
    if (!n.negative && raw < 128) out.form("character", escaped(std::string(1, static_cast<char>(raw))), id_of(kChar));
    const int turned = w == 16 || w == 32 || w == 64 ? out.form("bytes swapped", hex(swapped(raw, w), w), id_of(kSwapped)) : -1;

    if (n.negative) {
        if (n.value >= 10 || n.style.base != 10) {
            out.row("dec " + dec + "   as i" + std::to_string(w) + " " + hex(raw, w) + "   u" + std::to_string(w) + " " + std::to_string(raw), at_dec);
        }
    } else if (NumberLit l; number_at(line, n.start, &l, ask.c_octal) && (l.value >= 10 || l.base != 10)) {
        for (std::string& s : number_views(l)) out.row(std::move(s));
    }
    // Its bits as a floating-point number: said where it is written with all
    // of them, and is not one next to nothing (0x00000010).
    const u32 wants = std::max(n.negative ? w : bits_in(n.value), n.style.bits ? w : 0);
    for (size_t i = 0; i < std::size(kFloats); ++i) {
        const FloatOf& f = kFloats[i];
        if (f.format.bits < wants) continue;
        const u64 bits = m.raw(f.format.bits);
        out.form(f.name, shortest(bits, f.format), id_of(kFloatValue, i));
        const int parts = out.form(std::string(f.name) + " sign exponent fraction", parts_text(bits, f.format), id_of(kFloatParts, i));
        if (f.split && !n.negative && m.digits_bits == f.format.bits && parts_of(bits, f.format).exponent) {
            out.row(parts_said(f.name, bits, f.format), parts);
            if (std::string next = next_said(f.name, bits, f.format); !next.empty()) out.row(std::move(next));
        }
    }
    if (turned >= 0 && m.digits_bits == w && swapped(raw, w) != raw) out.row("bytes swapped: " + out.v->forms[static_cast<size_t>(turned)].text, turned);
    if (const int unit = n.negative ? -1 : time_unit(n.value); unit >= 0) {
        const i64 per = kPerSecond[unit], v = static_cast<i64>(n.value);
        time_forms(out, v / per, v % per * (kPerSecond[3] / per), unit * 3, unit, ask, n.style.base == 10);
    }
}

bool encode_number(const Number& m, u32 id, std::string_view typed, const ValueAsk& ask, std::string* text, std::string* why) {
    const What what = what_of(id);
    const size_t arg = arg_of(id);
    u64 raw = 0;
    switch (what) {
    case kReal: {
        // (A double whatever its suffix: the digits typed are kept.)
        if (!typed_float(typed, kFloats[3], &raw, why)) return false;
        return put_real(m, raw, kFloats[3].format, text, why);
    }
    case kDec: case kHex: case kOct: case kBin: {
        bool negative = false;
        u64 v = 0;
        if (!typed_whole(typed, &negative, &v, why)) return false;
        // (-5 is shown as 0xfb: that typed is its bits.)
        if (m.n.negative && !negative && what != kDec) return put_bits(m, v, std::max(m.width, kept_in(bits_in(v))), text, why);
        return put_whole(m, negative, v, text, why);
    }
    case kSigned: case kUnsignedForm:
        return typed_bits(typed, m.width, &raw, why) && put_bits(m, raw, m.width, text, why);
    case kSwapped:
        return typed_bits(typed, m.width, &raw, why) && put_bits(m, swapped(raw, m.width), m.width, text, why);
    case kFloatValue: case kFloatParts: case kFloatBits: case kFloatSwapped: {
        const FloatOf& f = kFloats[arg];
        const bool good = what == kFloatValue ? typed_float(typed, f, &raw, why) : what == kFloatParts ? typed_parts(typed, f.format, &raw, why) : typed_bits(typed, f.format.bits, &raw, why);
        if (!good) return false;
        if (what == kFloatSwapped) raw = swapped(raw, f.format.bits);
        return m.n.is_real ? put_real(m, raw, f.format, text, why) : put_bits(m, raw, f.format.bits, text, why);
    }
    case kTimeUtc: case kTimeLocal: {
        i64 s = 0, ns = 0;
        if (!time_typed(typed, what == kTimeLocal ? ask.local : nullptr, &s, &ns)) return *why = kNoTime, false;
        if (m.n.is_real) return *text = number_written(m.n.style, static_cast<double>(s) + static_cast<double>(ns) / 1e9), true;
        i64 v = 0;
        if (__builtin_mul_overflow(s, kPerSecond[arg], &v) || __builtin_add_overflow(v, ns / (kPerSecond[3] / kPerSecond[arg]), &v)) return *why = "that time is larger than 64 bits", false;
        return put_whole(m, v < 0, v < 0 ? ~static_cast<u64>(v) + 1 : static_cast<u64>(v), text, why);
    }
    default: return *why = "it cannot be changed", false;
    }
}

// ---- text as it is typed in a line

// UTF-8 as it is, but for what a line cannot show: \n, \t, \r, \0, \\, \xNN.
size_t utf8_at(std::string_view s, size_t i) {  // (the bytes of the character there; 0: it is none)
    const u8 c = static_cast<u8>(s[i]);
    if (c < 0x80) return 1;
    const size_t n = c >= 0xC2 && c < 0xE0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
    if (!n || i + n > s.size()) return 0;
    u32 cp = c & (0x7Fu >> n);
    for (size_t k = 1; k < n; ++k) {
        const u8 x = static_cast<u8>(s[i + k]);
        if ((x & 0xC0) != 0x80) return 0;
        cp = cp << 6 | (x & 0x3F);
    }
    if ((n == 3 && cp < 0x800) || (n == 4 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp < 0xE000) || cp < 0xA0) return 0;
    return n;
}

std::string escaped(std::string_view s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        const char c = s[i];
        const size_t n = utf8_at(s, i);
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else if (c == '\r') out += "\\r";
        else if (n == 0 || static_cast<u8>(c) < 0x20 || c == 0x7F) out += "\\x" + hex_u64(static_cast<u8>(c), 2).substr(2);
        else out += s.substr(i, n);
        i += std::max<size_t>(n, 1);
    }
    return out;
}

int hex_digit(char c) { return digit10(c) ? c - '0' : (c | 0x20) >= 'a' && (c | 0x20) <= 'f' ? (c | 0x20) - 'a' + 10 : -1; }

bool unescaped(std::string_view s, std::string* out, std::string* why) {
    out->clear();
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != '\\') {
            *out += s[i];
            continue;
        }
        const char c = ++i < s.size() ? s[i] : ' ';
        if (c == 'n') *out += '\n';
        else if (c == 't') *out += '\t';
        else if (c == 'r') *out += '\r';
        else if (c == '0') *out += '\0';
        else if (c == '\\') *out += '\\';
        else if (c == 'x' && i + 2 < s.size() && hex_digit(s[i + 1]) >= 0 && hex_digit(s[i + 2]) >= 0) *out += static_cast<char>(hex_digit(s[i + 1]) << 4 | hex_digit(s[i + 2])), i += 2;
        else return *why = "after a \\ comes n, t, r, 0, \\ or x and two hexadecimal digits", false;
    }
    return true;
}

std::string hex_bytes(std::string_view s) {
    std::string out;
    for (const char c : s) out += (out.empty() ? "" : " ") + hex_u64(static_cast<u8>(c), 2).substr(2);
    return out;
}

bool bytes_typed(std::string_view typed, std::string* out, std::string* why) {
    std::string digits;
    for (size_t i = 0; i < typed.size(); ++i) {
        const char c = typed[i];
        if (c == '0' && i + 1 < typed.size() && (typed[i + 1] | 0x20) == 'x' && digits.size() % 2 == 0) ++i;
        else if (hex_digit(c) >= 0) digits += c;
        else if (!kSpace.contains(c) && c != ',') return *why = "type the bytes in hexadecimal: de ad be ef", false;
    }
    if (digits.size() % 2) return *why = "a byte is two hexadecimal digits", false;
    out->clear();
    for (size_t i = 0; i < digits.size(); i += 2) *out += static_cast<char>(hex_digit(digits[i]) << 4 | hex_digit(digits[i + 1]));
    return true;
}

// No longer than a hover shows, cut between two characters.
std::string cut(std::string s, size_t most = 600) {
    if (s.size() <= most) return s;
    while (most && (static_cast<u8>(s[most]) & 0xC0) == 0x80) --most;
    s.resize(most);
    return s + "\xE2\x80\xA6";
}

// ---- Base64

struct Base64Style {
    bool url = false;  // - and _ for + and /
    bool pad = true;   // = at its end
};
std::string base64_written(std::string_view bytes, const Base64Style& s) {
    std::string out = to_base64(bytes);
    if (s.url) std::ranges::replace(out, '+', '-'), std::ranges::replace(out, '/', '_');
    if (!s.pad) out.resize(std::min(out.find('='), out.size()));
    return out;
}
// Only what would be written that way again.
bool base64_read(std::string_view s, std::string* bytes, Base64Style* style) {
    const bool std_only = s.find_first_of("+/") != std::string_view::npos;
    style->url = s.find_first_of("-_") != std::string_view::npos;
    if (style->url && std_only) return false;
    std::string plain(s);
    std::ranges::replace(plain, '-', '+'), std::ranges::replace(plain, '_', '/');
    *bytes = from_base64(plain);
    style->pad = s.size() % 4 == 0;  // (none is missing)
    style->url = style->url || (!style->pad && !std_only);  // (as is usual with none)
    if (!style->pad && s.contains('=')) return false;
    return !bytes->empty() && base64_written(*bytes, *style) == s;
}

bool url_char(char c) { return digit10(c) || lower(c) || upper(c) || c == '-' || c == '_'; }
bool base64_char(char c) { return url_char(c) || c == '+' || c == '/'; }

bool is_text(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        const size_t n = utf8_at(s, i);
        if (!n || (static_cast<u8>(s[i]) < 0x20 && s[i] != '\n' && s[i] != '\r' && s[i] != '\t') || s[i] == 0x7F) return false;
        i += n;
    }
    return true;
}

// The run of Base64 at a place. Any word of 8 letters could be some, so what
// it says must look meant: text, or bytes with padding or many of them.
// `wanted`: the user says that it is, of a quoted text or one that no name is.
bool find_base64(std::string_view line, size_t at, bool wanted, size_t* start, size_t* end, std::string* bytes, Base64Style* style) {
    if (line.empty()) return false;
    size_t a = std::min(at, line.size() - 1);
    for (int k = 0; k < 2 && a > 0 && line[a] == '='; ++k) --a;
    if (!base64_char(line[a])) return false;
    size_t b = a;
    while (a > 0 && base64_char(line[a - 1])) --a;
    while (b < line.size() && base64_char(line[b])) ++b;
    size_t pad = 0;
    while (pad < 2 && b < line.size() && line[b] == '=') ++b, ++pad;
    if (at >= b && at < line.size()) return false;
    const std::string_view s = line.substr(a, b - a);
    if (s.size() < 4 || !base64_read(s, bytes, style)) return false;
    *start = a, *end = b;
    const char before = a ? line[a - 1] : ' ', after = b < line.size() ? line[b] : ' ';
    if (!std::string_view(" \t\"'`,:=>").contains(before) || !std::string_view(" \t\r\"'`,;<\\").contains(after)) return false;
    const bool quoted = std::string_view("\"'`").contains(before) && after == before;
    const auto digits = std::ranges::count_if(s, digit10);
    const bool has_upper = std::ranges::any_of(s, upper), has_lower = std::ranges::any_of(s, lower);
    const bool hex_only = std::ranges::all_of(s, [](char c) { return hex_digit(c) >= 0; });
    if (hex_only) return wanted && quoted;
    if (wanted && (quoted || pad || (digits && has_upper && has_lower))) return true;
    if (s.size() < 8 || !(pad || has_upper)) return false;
    if (is_text(*bytes)) return true;
    const auto slashes = std::ranges::count(s, '/');
    return (pad && s.size() >= 16) || (s.size() >= 32 && has_upper && has_lower && digits >= 3 && slashes * 8 < static_cast<std::ptrdiff_t>(s.size()));
}

void base64_forms(const std::string& bytes, const Base64Style& style, const Out& out) {
    const bool text = is_text(bytes);
    out.row(std::string(style.url ? "Base64 (URL): " : "Base64: ") + std::to_string(bytes.size()) + (bytes.size() == 1 ? " byte" : " bytes") + (text ? " of text" : ""));
    const int as_text = out.form("text", escaped(bytes), id_of(kText));
    const int as_bytes = out.form("bytes", hex_bytes(bytes), id_of(kBytes));
    if (text) out.row(cut(escaped(bytes)), as_text);
    else out.row(hex_bytes(std::string_view(bytes).substr(0, 64)) + (bytes.size() > 64 ? " \xE2\x80\xA6" : ""), as_bytes);
}

// ---- JWT

constexpr Base64Style kJwtStyle{true, false};

struct Member {
    std::string key;
    size_t from = 0, to = 0;  // its value in the text
};

// The members of an object, whose text is known to be JSON, in their order.
std::vector<Member> members_of(std::string_view s) {
    std::vector<Member> out;
    const auto skip = [&](size_t i) { return std::min(s.find_first_not_of(kSpace, i), s.size()); };
    size_t i = skip(0) + 1;
    while ((i = skip(i)) < s.size() && s[i] == '"') {
        Member m;
        m.key = json::unquote(s, &i);
        i = skip(skip(i) + 1);  // (past the colon)
        m.from = i;
        int depth = 0;
        while (i < s.size()) {
            if (s[i] == '"') {
                (void)json::unquote(s, &i);
                continue;
            }
            if (depth == 0 && (s[i] == ',' || s[i] == '}')) break;
            if (s[i] == '{' || s[i] == '[') ++depth;
            if (s[i] == '}' || s[i] == ']') --depth;
            ++i;
        }
        m.to = i;
        while (m.to > m.from && kSpace.contains(s[m.to - 1])) --m.to;
        out.push_back(std::move(m));
        if (i >= s.size() || s[i] != ',') break;
        ++i;
    }
    return out;
}

bool is_object(const std::string& s) {
    json::Doc d;
    return d.parse(s) && d.root().is_object();
}

// JSON on one line (a line break in it is never in a string).
std::string one_line(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (c != '\n' && c != '\r' && c != '\t') out += c;
        else if (!out.ends_with(' ')) out += ' ';
    }
    return out;
}

struct Jwt {
    size_t start = 0, end = 0;
    std::vector<std::string_view> parts;
    std::string header, payload;
    bool payload_object = false;
    bool encrypted() const { return parts.size() == 5; }
};

bool find_jwt(std::string_view line, size_t at, Jwt* out) {
    if (line.empty()) return false;
    at = std::min(at, line.size() - 1);
    const auto in = [](char c) { return url_char(c) || c == '.'; };
    if (!in(line[at])) return false;
    size_t a = at, b = at;
    while (a > 0 && in(line[a - 1])) --a;
    while (b < line.size() && in(line[b])) ++b;
    // (Its header is an object: {" in Base64. A word and a point may be before it.)
    for (size_t s = line.find("eyJ", a); s != std::string_view::npos && s <= at; s = line.find("eyJ", s + 1)) {
        if (s > a && line[s - 1] != '.') continue;
        std::vector<std::string_view> parts = str_split(line.substr(s, b - s), '.');
        while (parts.size() > 3 && parts.size() != 5 && parts.back().empty()) parts.pop_back();  // (a sentence's end)
        if (parts.size() != 3 && parts.size() != 5) continue;
        Base64Style style;
        json::Doc d;
        if (!base64_read(parts[0], &out->header, &style) || !d.parse(out->header) || !d.root()["alg"].is_string()) continue;
        if (parts.size() == 3 && !base64_read(parts[1], &out->payload, &style)) continue;
        out->start = s;
        out->end = static_cast<size_t>(parts.back().data() + parts.back().size() - line.data());
        if (at >= out->end) continue;
        out->payload_object = parts.size() == 3 && is_object(out->payload);
        out->parts = std::move(parts);
        return true;
    }
    return false;
}

bool time_claim(std::string_view key) { return key == "exp" || key == "iat" || key == "nbf" || key == "auth_time"; }
// A claim's time in seconds since 1970, if its value is one that can be shown.
std::optional<i64> claim_time(const Member& m, std::string_view value) {
    if (!time_claim(m.key) || value.empty() || value.size() > 11 || !std::ranges::all_of(value, digit10)) return std::nullopt;
    return std::strtoll(std::string(value).c_str(), nullptr, 10);
}

void jwt_forms(const Jwt& j, const ValueAsk& ask, const Out& out) {
    json::Doc d;
    (void)d.parse(j.header);
    const int header = out.form("header", one_line(j.header), id_of(kHeader));
    out.row("JWT, " + cut(escaped(d.root()["alg"].str()), 40) + (j.encrypted() ? ": encrypted, only its header can be read" : j.parts[2].empty() ? ": not signed" : ": its signature is not checked"));
    out.row("header " + cut(out.v->forms[static_cast<size_t>(header)].text), header);
    if (j.encrypted()) return;
    const int payload = out.form("payload", j.payload_object ? one_line(j.payload) : escaped(j.payload), id_of(kPayload));
    if (!j.payload_object) return out.row("payload " + cut(out.v->forms[static_cast<size_t>(payload)].text), payload);
    const std::vector<Member> all = members_of(j.payload);
    for (size_t i = 0; i < all.size(); ++i) {
        const Member& m = all[i];
        const std::string value = one_line(std::string_view(j.payload).substr(m.from, m.to - m.from)), key = cut(escaped(m.key), 60);
        const std::optional<i64> t = claim_time(m, value);
        const std::string text = t ? time_text(*t, 0, 0, nullptr) : value;
        const int at = out.form(key, text, id_of(kClaim, i));
        const char* now = !t || !ask.now ? "" : m.key == "exp" && *t <= ask.now ? " (expired)" : m.key == "nbf" && *t > ask.now ? " (not valid yet)" : "";
        out.row(key + " " + cut(text) + now, at);
    }
}

bool encode_jwt(const Jwt& j, u32 id, std::string_view typed, std::string* text, std::string* why) {
    std::string header(j.parts[0]), payload(j.parts.size() == 3 ? j.parts[1] : std::string_view());
    if (what_of(id) == kHeader) {
        const std::string now(typed);
        if (!is_object(now)) return *why = "a JWT's header is a JSON object", false;
        header = base64_written(now, kJwtStyle);
    } else if (what_of(id) == kPayload) {
        std::string now(typed);
        if (j.payload_object ? !is_object(now) : !unescaped(typed, &now, why)) return j.payload_object ? (*why = "this payload is a JSON object: what was typed is none", false) : false;
        payload = base64_written(now, kJwtStyle);
    } else {
        const std::vector<Member> all = members_of(j.payload);
        if (what_of(id) != kClaim || arg_of(id) >= all.size()) return *why = "it cannot be changed", false;
        const Member& m = all[arg_of(id)];
        const std::string_view was = std::string_view(j.payload).substr(m.from, m.to - m.from);
        std::string value(str_trim(typed));
        if (i64 s = 0, ns = 0; claim_time(m, was) && time_typed(value, nullptr, &s, &ns)) value = std::to_string(s);
        json::Doc d;
        if (!d.parse(value)) return *why = claim_time(m, was) ? kNoTime : "a claim is a JSON value: a text goes in quotes", false;
        std::string now = j.payload;
        now.replace(m.from, m.to - m.from, value);
        if (!is_object(now)) return *why = "a claim is one JSON value", false;
        payload = base64_written(now, kJwtStyle);
    }
    *text = header + ".";
    if (j.encrypted()) {
        for (size_t i = 1; i < j.parts.size(); ++i) *text += std::string(j.parts[i]) + (i + 1 < j.parts.size() ? "." : "");
    } else {
        *text += payload + "." + std::string(j.parts[2]);
    }
    return true;
}

}  // namespace

bool value_decode(std::string_view line, size_t at, const ValueAsk& ask, DecodedValue* out) {
    *out = {};
    const Out to{out};
    if (Jwt j; find_jwt(line, at, &j)) {
        out->kind = DecodedValue::kJwt, out->start = j.start, out->end = j.end;
        jwt_forms(j, ask, to);
        return true;
    }
    std::string bytes;
    Base64Style style;
    const auto as_base64 = [&](bool wanted) {
        if (!find_base64(line, at, wanted, &out->start, &out->end, &bytes, &style)) return false;
        out->kind = DecodedValue::kBase64;
        base64_forms(bytes, style, to);
        return true;
    };
    if (as_base64(false)) return true;
    if (Number m; read_number(line, at, ask.c_octal, &m)) {
        out->start = m.n.start, out->end = m.n.end;
        if (m.n.is_real) real_forms(m, line, ask, to);
        else whole_forms(m, line, ask, to);
        return true;
    }
    return ask.wanted && as_base64(true);
}

bool value_encode(std::string_view line, const DecodedValue& v, size_t form, std::string_view typed, const ValueAsk& ask, std::string* text, std::string* why) {
    if (form >= v.forms.size() || v.end > line.size() || v.start >= v.end) return *why = "it is not there any more", false;
    // (Left as it was: nothing changes, not even which of the many NaNs it is.)
    if (typed == v.forms[form].text) return *text = line.substr(v.start, v.end - v.start), true;
    const u32 id = v.forms[form].id;
    if (v.kind == DecodedValue::kJwt) {
        Jwt j;
        if (!find_jwt(line, v.start, &j)) return *why = "it is not there any more", false;
        return encode_jwt(j, id, typed, text, why);
    }
    if (v.kind == DecodedValue::kBase64) {
        std::string was, bytes;
        Base64Style style;
        if (!base64_read(line.substr(v.start, v.end - v.start), &was, &style)) return *why = "it is not there any more", false;
        if (what_of(id) == kText ? !unescaped(typed, &bytes, why) : !bytes_typed(typed, &bytes, why)) return false;
        return *text = base64_written(bytes, style), true;
    }
    Number m;
    if (!read_number(line, v.start, ask.c_octal, &m)) return *why = "it is not there any more", false;
    if (what_of(id) == kChar) {
        std::string c;
        if (!unescaped(typed, &c, why)) return false;
        if (c.size() != 1 || static_cast<u8>(c[0]) > 127) return *why = "type one ASCII character (\\n, \\x1b for those that cannot be seen)", false;
        return put_whole(m, false, static_cast<u8>(c[0]), text, why);
    }
    return encode_number(m, id, typed, ask, text, why);
}

std::vector<NumFormat> value_floats() {
    std::vector<NumFormat> out;
    for (const FloatOf& f : kFloats) out.push_back(f.format);
    return out;
}

std::string value_float_text(u64 raw, const NumFormat& f) { return shortest(raw, f); }

std::string value_float_kind(u64 raw, const NumFormat& f) {
    const auto payload = [&] { return ", payload " + hex_u64(raw & low_bits(f.frac - 1), 1); };
    switch (num_float_class(raw, f)) {
    case FloatClass::kZero: return raw >> (f.bits - 1) & 1 ? "negative zero" : "zero";
    case FloatClass::kSubnormal: return "subnormal";
    case FloatClass::kNormal: return "normal";
    case FloatClass::kInfinite: return raw >> (f.bits - 1) & 1 ? "negative infinity" : "infinity";
    case FloatClass::kQuietNan: return "quiet NaN" + payload();
    case FloatClass::kSignalNan: return "signaling NaN" + payload();
    default: return "NaN";
    }
}

std::vector<ValueRow> value_float_rows(u64 raw, const NumFormat& f) {
    const std::string name = f.text();
    std::vector<ValueRow> out;
    out.push_back({parts_said(name.c_str(), raw, f), -1, false});
    if (std::string next = next_said(name.c_str(), raw, f); !next.empty()) out.push_back({std::move(next), -1, false});
    return out;
}

bool value_float_bits(std::string_view typed, const NumFormat& f, u64* raw, std::string* why) {
    const std::string_view t = str_trim(typed);
    if (t.starts_with("0x") || t.starts_with("0X") || t.starts_with("0b")) return typed_bits(t, f.bits, raw, why);
    for (const FloatOf& k : kFloats)
        if (k.format == f) return typed_float(t, k, raw, why);
    return *why = "blit looks at no number of this format", false;
}

bool value_float_at(std::string_view line, size_t at, bool c_octal, FloatHere* out) {
    *out = {};
    Number m;
    if (!read_number(line, at, c_octal, &m)) return false;
    const NumberStyle& s = m.n.style;
    if (m.n.is_real || (s.base == 10 && s.prefix.empty())) {
        out->written = digits_of(line.substr(m.n.start, m.n.end - m.n.start - s.suffix.size()));
        out->format = kFloats[s.suffix == "f" || s.suffix == "F" ? 2 : 3].format;
        return true;
    }
    out->bits = m.width <= 16 ? 16 : m.width <= 32 ? 32 : 64;
    out->raw = m.raw(out->bits);
    out->format = kFloats[out->bits == 16 ? 0 : out->bits == 32 ? 2 : 3].format;
    return true;
}

}  // namespace blit
