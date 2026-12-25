// An array's cells as text and numbers (arrayvalue.hpp).
#include "arrayvalue.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace blit {

namespace {

template <class T>
T read_as(const char* p, bool swap) {
    T v;
    std::memcpy(&v, p, sizeof v);
    if (swap) {
        auto* b = reinterpret_cast<unsigned char*>(&v);
        std::reverse(b, b + sizeof v);
    }
    return v;
}

template <class T>
std::string shortest(T v) {
    if (std::isnan(v)) return "nan";
    if (std::isinf(v)) return v > 0 ? "inf" : "-inf";
    char b[64];
    const auto e = std::to_chars(b, b + sizeof b, v);
    return std::string(b, e.ptr);
}

// A half-precision float's value.
float half_value(u16 h) {
    const u32 sign = (h >> 15) & 1, exp = (h >> 10) & 0x1f, man = h & 0x3ff;
    float v;
    if (exp == 0) v = std::ldexp(static_cast<float>(man), -24);
    else if (exp == 31) v = man ? std::numeric_limits<float>::quiet_NaN() : std::numeric_limits<float>::infinity();
    else v = std::ldexp(static_cast<float>(man | 0x400), static_cast<int>(exp) - 25);
    return sign ? -v : v;
}

i64 whole(const ArrayType& t, const char* p) {
    switch (t.size) {
        case 1: return static_cast<signed char>(*p);
        case 2: return read_as<std::int16_t>(p, t.swap);
        case 4: return read_as<i32>(p, t.swap);
        default: return read_as<i64>(p, t.swap);
    }
}

u64 whole_u(const ArrayType& t, const char* p) {
    switch (t.size) {
        case 1: return static_cast<u8>(*p);
        case 2: return read_as<u16>(p, t.swap);
        case 4: return read_as<u32>(p, t.swap);
        default: return read_as<u64>(p, t.swap);
    }
}

// NumPy's units of time, in nanoseconds (a week the longest that is a length of its own).
struct TimeUnit {
    std::string_view name;
    i64 ns;
};
constexpr TimeUnit kUnits[] = {{"ns", 1},        {"us", 1000},          {"ms", 1'000'000},          {"s", 1'000'000'000},
                               {"m", 60'000'000'000}, {"h", 3'600'000'000'000}, {"D", 86'400'000'000'000}, {"W", 604'800'000'000'000}};

// A date counted in `unit`s from 1970, as ISO 8601 writes it (no more of it than the unit has).
std::string date_text(i64 v, std::string_view unit) {
    if (v == std::numeric_limits<i64>::min()) return "NaT";
    const TimeUnit* u = std::ranges::find(kUnits, unit, &TimeUnit::name);
    if (u == std::end(kUnits)) return std::to_string(v) + " " + std::string(unit);
    // (Days, and the nanoseconds of the day: a day counted in anything is whole.)
    const i64 day_ns = 86'400'000'000'000;
    i64 days, rest;
    if (u->ns >= day_ns) days = v * (u->ns / day_ns), rest = 0;
    else {
        const i64 per = day_ns / u->ns;
        days = v / per, rest = v % per;
        if (rest < 0) rest += per, --days;
        rest *= u->ns;
    }
    if (days > 10'000'000 || days < -10'000'000) return std::to_string(v) + " " + std::string(unit);  // (tens of thousands of years off: not a date)
    const std::chrono::year_month_day ymd{std::chrono::sys_days(std::chrono::days(days))};
    char b[48];
    std::snprintf(b, sizeof b, "%04d-%02u-%02u", static_cast<int>(ymd.year()), static_cast<unsigned>(ymd.month()), static_cast<unsigned>(ymd.day()));
    std::string out = b;
    if (u->ns >= day_ns) return out;
    const i64 s = rest / 1'000'000'000, ns = rest % 1'000'000'000;
    std::snprintf(b, sizeof b, "T%02d:%02d:%02d", static_cast<int>(s / 3600), static_cast<int>(s / 60 % 60), static_cast<int>(s % 60));
    out += b;
    if (ns) {
        std::snprintf(b, sizeof b, ".%09d", static_cast<int>(ns));
        out += b;
        while (out.back() == '0') out.pop_back();
    }
    return out;
}

void utf8_add(std::string& s, u32 cp) {
    if (cp < 0x80) s += static_cast<char>(cp);
    else if (cp < 0x800) s += static_cast<char>(0xC0 | cp >> 6), s += static_cast<char>(0x80 | (cp & 0x3f));
    else if (cp < 0x10000) s += static_cast<char>(0xE0 | cp >> 12), s += static_cast<char>(0x80 | ((cp >> 6) & 0x3f)), s += static_cast<char>(0x80 | (cp & 0x3f));
    else if (cp < 0x110000) s += static_cast<char>(0xF0 | cp >> 18), s += static_cast<char>(0x80 | ((cp >> 12) & 0x3f)), s += static_cast<char>(0x80 | ((cp >> 6) & 0x3f)), s += static_cast<char>(0x80 | (cp & 0x3f));
    else s += "\xEF\xBF\xBD";
}

}  // namespace

// ---------------------------------------------------------------- types

ArrayType array_type(std::string_view d) {
    ArrayType t;
    if (d.size() < 2) return t;
    size_t at = 0;
    char order = '|';
    if (d[0] == '<' || d[0] == '>' || d[0] == '|' || d[0] == '=') order = d[0], at = 1;
    const char kind = d[at];
    const std::string rest(d.substr(at + 1));
    char* end = nullptr;
    const unsigned long n = std::strtoul(rest.c_str(), &end, 10);
    if (n > (1u << 24)) return t;
    t.size = static_cast<u32>(n);
    const bool little = std::endian::native == std::endian::little;
    t.swap = (order == '>' && little) || (order == '<' && !little);
    const std::string bits = std::to_string(static_cast<u64>(t.size) * 8);
    switch (kind) {
        case 'f':
            if (t.size == 2 || t.size == 4 || t.size == 8) t.kind = 'f', t.name = "float" + bits;
            break;
        case 'i':
        case 'u':
            if (t.size == 1 || t.size == 2 || t.size == 4 || t.size == 8) t.kind = kind, t.name = (kind == 'i' ? "int" : "uint") + bits;
            break;
        case 'b':
            if (t.size == 1) t.kind = 'b', t.name = "bool";
            break;
        case 'c':
            if (t.size == 8 || t.size == 16) t.kind = 'c', t.name = "complex" + bits;
            break;
        case 'S': t.kind = 'S', t.name = "text of " + std::to_string(t.size) + " bytes"; break;
        case 'U':
            t.kind = 'U', t.name = "text of " + std::to_string(t.size) + " characters";
            t.size *= 4;  // (UCS-4: a character's four bytes)
            break;
        case 'M':
        case 'm':
            if (t.size == 8 && *end == '[') {
                t.unit = end + 1;
                if (!t.unit.empty() && t.unit.back() == ']') t.unit.pop_back();
                t.kind = kind, t.name = (kind == 'M' ? "datetime64[" : "timedelta64[") + t.unit + "]";
            }
            break;
        default: break;
    }
    if (!t.kind) t.name = d;
    return t;
}

std::string array_number_text(double v) { return shortest(v); }

std::string array_value_text(const ArrayType& t, const char* p) {
    switch (t.kind) {
        case 'f':
            if (t.size == 2) return shortest(half_value(read_as<u16>(p, t.swap)));
            if (t.size == 4) return shortest(read_as<float>(p, t.swap));
            return shortest(read_as<double>(p, t.swap));
        case 'i': return std::to_string(whole(t, p));
        case 'u': return std::to_string(whole_u(t, p));
        case 'b': return *p ? "True" : "False";
        case 'c': {
            auto pair = [](auto re, auto im) { return shortest(re) + (std::signbit(im) ? "-" : "+") + shortest(std::fabs(im)) + "j"; };
            if (t.size == 8) return pair(read_as<float>(p, t.swap), read_as<float>(p + 4, t.swap));
            return pair(read_as<double>(p, t.swap), read_as<double>(p + 8, t.swap));
        }
        case 'M': return date_text(whole(t, p), t.unit);
        case 'm': {
            const i64 v = whole(t, p);
            return v == std::numeric_limits<i64>::min() ? std::string("NaT") : std::to_string(v) + " " + t.unit;
        }
        case 'S': return std::string(p, ::strnlen(p, t.size));
        case 'U': {
            std::string s;
            for (u32 i = 0; i < t.size / 4; ++i) {
                const u32 cp = read_as<u32>(p + 4 * i, t.swap);
                if (!cp) break;
                utf8_add(s, cp);
            }
            return s;
        }
        default: return {};
    }
}

bool array_value_number(const ArrayType& t, const char* p, double* out) {
    switch (t.kind) {
        case 'f': *out = t.size == 2 ? half_value(read_as<u16>(p, t.swap)) : t.size == 4 ? static_cast<double>(read_as<float>(p, t.swap)) : read_as<double>(p, t.swap); return true;
        case 'i': *out = static_cast<double>(whole(t, p)); return true;
        case 'u': *out = static_cast<double>(whole_u(t, p)); return true;
        case 'b': *out = *p ? 1 : 0; return true;
        default: return false;
    }
}

}  // namespace blit
