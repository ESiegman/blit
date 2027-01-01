#include "floatscope.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdio>

#include "strutil.hpp"
#include "valuedecode.hpp"

namespace blit {

namespace {

constexpr size_t kName = 15, kBits = 20, kMostDigits = 60;

std::string hex(u64 v, u32 bits) { return hex_u64(v, static_cast<int>((bits + 3) / 4)); }

// The low `n` bits, in groups of four from the lowest.
std::string binary(u64 v, u32 n) {
    std::string out;
    for (u32 i = n; i-- > 0;) {
        out += v >> i & 1 ? '1' : '0';
        if (i && i % 4 == 0) out += ' ';
    }
    return out;
}

// All the digits a finite number has, as far as they are shown.
// (Every number of these formats is a double as it is.)
std::string exactly(u64 raw, const NumFormat& f) {
    const double v = num_value(raw, f);
    if (v == 0) return std::signbit(v) ? "-0" : "0";
    char b[1200];
    const bool plain = std::fabs(v) >= 1e-6 && std::fabs(v) < 1e21;
    std::snprintf(b, sizeof b, plain ? "%.1074f" : "%.800e", v);
    std::string s = b, tail;
    if (const size_t e = s.find('e'); e != std::string::npos) tail = s.substr(e), s.resize(e);
    while (s.ends_with('0')) s.pop_back();
    if (s.ends_with('.')) s.pop_back();
    if (s.size() <= kMostDigits) return s + tail;
    const auto digits = std::ranges::count_if(std::string_view(s).substr(std::min(s.find_first_not_of("-0."), s.size())), [](char c) { return c >= '0' && c <= '9'; });
    return s.substr(0, kMostDigits) + "\xE2\x80\xA6" + tail + " (" + std::to_string(digits) + " digits)";
}

// One step at the number: between its exponent's numbers.
i32 step_of(u64 raw, const NumFormat& f) {
    bool negative = false;
    u64 sig = 0;
    i32 exp = 0;
    (void)num_float_open(raw, f, &negative, &sig, &exp);
    return exp;
}

std::string off_said(double off) {
    char b[32];
    std::snprintf(b, sizeof b, "%.3g", off);
    return b;
}

// "a tie, rounded up to the even one; 0.5 ULP above"
std::string rounded_said(const FloatMade& m, const NumFormat& f) {
    if (m.too_large) return num_float_class(m.raw, f) == FloatClass::kInfinite ? "too large: infinity" : "too large: held at the largest";
    if (m.left == FloatMade::kNothing) return "exact";
    std::string out = m.left == FloatMade::kTie ? "a tie, " : "";
    // (Less than can be said of it: not "0 ULP", which would be exact.)
    const std::string off = m.off < 0.001 ? "less than 0.001" : m.off > 0.999 && m.off < 1 ? "almost 1" : off_said(m.off);
    return out + off + (m.moved > 0 ? " ULP above" : " ULP below");
}

struct Page {
    ViewText& t;
    void head(std::string_view s, std::string_view more = {}) const {
        t.end();
        t.put(s, 3), t.put(more, 4), t.end();
    }
    void line(std::string_view name, std::string_view bits, std::string_view says) const {
        t.put("  "), t.left(name, kName, 4);
        if (bits.empty()) t.put(says);
        else if (says.empty()) t.put(bits);
        else t.left(bits, kBits), t.put(says);
        t.end();
    }
};

}  // namespace

std::string float_bytes(u64 raw, u32 bits) {
    std::string out;
    for (u32 i = bits / 8; i-- > 0;) out += static_cast<char>(raw >> (8 * i) & 0xFF);
    return out;
}

std::vector<NumFormat> float_look_formats(const FloatLook& l) {
    std::vector<NumFormat> out = value_floats();
    if (l.written.empty()) std::erase_if(out, [&](const NumFormat& f) { return l.memory ? f.bits / 8 > l.bytes.size() : f.bits / 8 != l.bytes.size(); });
    return out;
}

std::string float_format_words(const NumFormat& f) {
    return f.text() + " \xC2\xB7 " + std::to_string(f.bits - 1 - f.frac) + " bits of exponent, " + std::to_string(f.frac) + " of fraction";
}

std::string float_round_words(FloatRound r) {
    switch (r) {
    case FloatRound::kEven: return "to nearest, a tie to even";
    case FloatRound::kAway: return "to nearest, a tie away from zero";
    case FloatRound::kZero: return "toward zero";
    case FloatRound::kUp: return "up, toward +infinity";
    default: return "down, toward -infinity";
    }
}

bool float_look_bits(const FloatLook& l, u64* raw, std::string* why) {
    if (!l.written.empty()) {
        FloatMade m;
        if (!num_float_read(l.written, l.format, l.round, &m)) return *why = l.written + " is no number", false;
        return *raw = m.raw, true;
    }
    const size_t n = l.format.bits / 8;
    if (l.bytes.size() < n) return *why = "there are fewer than " + std::to_string(n) + " bytes here", false;
    *raw = 0;
    for (size_t i = 0; i < n; ++i) *raw = *raw << 8 | static_cast<u8>(l.bytes[l.big ? i : n - 1 - i]);
    return true;
}

void float_page(ViewText* out, const FloatLook& l) {
    const NumFormat& f = l.format;
    const Page p{*out};
    u64 raw = 0;
    std::string why;
    if (!float_look_bits(l, &raw, &why)) return out->put("Floating-point value", 3), out->put(": " + why), out->end();
    const u32 exponent_bits = f.bits - 1 - f.frac;
    const u64 exponent = raw >> f.frac & ((1ull << exponent_bits) - 1), fraction = raw & ((1ull << f.frac) - 1);
    const i32 bias = (1 << (exponent_bits - 1)) - 1;
    const FloatClass kind = num_float_class(raw, f);
    const bool finite = kind == FloatClass::kZero || kind == FloatClass::kSubnormal || kind == FloatClass::kNormal;

    out->put(f.text() + " " + value_float_text(raw, f), 3);
    out->put(" \xC2\xB7 " + hex(raw, f.bits) + (l.from.empty() ? "" : " \xC2\xB7 " + l.from)), out->end();
    out->put("t: as another format \xC2\xB7 r: how to round \xC2\xB7 d: steps to another value" + std::string(l.written.empty() ? " \xC2\xB7 ~: the other byte order" : ""), 4), out->end();

    p.head("Bits");
    p.line("sign", std::to_string(raw >> (f.bits - 1) & 1), raw >> (f.bits - 1) & 1 ? "negative" : "positive");
    char b[64];
    std::string says = std::to_string(exponent);
    if (finite) says += ": 2^" + std::to_string(exponent ? static_cast<i32>(exponent) - bias : 1 - bias) + (exponent ? "" : ", the least");
    else says += ": all ones";
    p.line("exponent", binary(exponent, exponent_bits), says);
    p.line("fraction", hex(fraction, f.frac), binary(fraction, f.frac));
    p.line("kind", "", value_float_kind(raw, f));
    if (finite) p.line("exactly", "", exactly(raw, f));
    if (!l.written.empty()) {
        FloatMade m;
        (void)num_float_read(l.written, f, l.round, &m);
        // (rounded_said says where the result is: here, this one.)
        const std::string said = rounded_said(m, f);
        p.line("written", "", l.written + (m.too_large ? ", " + said : m.left == FloatMade::kNothing ? ", exactly this" : ": this is " + said + " it"));
    } else {
        std::string bytes;
        for (size_t i = 0; i < f.bits / 8; ++i) std::snprintf(b, sizeof b, "%s%02x", i ? " " : "", static_cast<unsigned>(static_cast<u8>(l.bytes[i]))), bytes += b;
        p.line("bytes", "", bytes + (l.memory ? (l.big ? ", read big-endian" : ", read little-endian") : l.big ? ", the highest first" : ", swapped: the lowest first"));
    }

    if (kind != FloatClass::kQuietNan && kind != FloatClass::kSignalNan) {
        p.head("Next to it");
        const auto next = [&](bool up) {
            u64 to = 0;
            const char* name = up ? "above" : "below";
            if (num_float_next(raw, f, up, &to)) p.line(name, hex(to, f.bits), value_float_text(to, f));
            else p.line(name, "", "nothing");
        };
        next(true);
        p.line("this", hex(raw, f.bits), value_float_text(raw, f));
        next(false);
        if (finite) {
            const i32 e = step_of(raw, f);
            std::snprintf(b, sizeof b, "%.6g (2^%d)", std::ldexp(1.0, e), e);
            // (At a power of two the steps toward zero are half as long.)
            p.line("one ULP", "", std::string(b) + (kind == FloatClass::kNormal && !fraction && exponent > 1 ? ", half of it toward zero" : ""));
        }
    }

    bool negative = false;
    u64 sig = 0;
    i32 exp = 0;
    p.head("Rounding", ", " + float_round_words(l.round));
    if (num_float_open(raw, f, &negative, &sig, &exp)) {
        u64 away = 0;
        const bool has = num_float_next(raw, f, !negative, &away);
        out->put("  Between this one and the next away from zero" + (has ? " (" + value_float_text(away, f) + ")" : std::string()), 4), out->end();
        static constexpr const char* kPart[] = {"1/4", "1/2", "3/4"};
        for (u64 k = 1; k <= 3; ++k) {
            const FloatMade m = num_float_make(negative, sig * 4 + k, exp - 2, f, l.round);
            p.line(std::string(kPart[k - 1]) + " of a step", hex(m.raw, f.bits), (m.raw == raw ? "this one" : "the next") + std::string(k == 2 ? ": a tie" : "") + (m.too_large ? ", " + rounded_said(m, f) : ""));
        }
    }
    bool any = false;
    for (const NumFormat& to : value_floats()) {
        if (to.frac >= f.frac && to.bits - to.frac >= f.bits - f.frac) continue;  // (it has all of them)
        if (!any) out->put("  In a smaller format", 4), out->end();
        any = true;
        const FloatMade m = num_float_to(raw, f, to, l.round);
        const FloatClass c = num_float_class(m.raw, to);
        std::string how = rounded_said(m, to);
        if (c == FloatClass::kQuietNan) how = value_float_kind(m.raw, to) + (m.left == FloatMade::kNothing ? ", all of it kept" : ", its low bits lost") + (kind == FloatClass::kSignalNan ? ", made quiet" : "");
        else how = value_float_text(m.raw, to) + ", " + how + (c == FloatClass::kSubnormal ? ", subnormal" : "");
        p.line(to.text(), hex(m.raw, to.bits), how);
    }
    if (!any) out->put("  There is no smaller format to round it to", 4), out->end();

    if (l.other.empty()) return;
    u64 other = 0, steps = 0;
    p.head("Distance");
    if (!value_float_bits(l.other, f, &other, &why)) return p.line(l.other, "", why);
    p.line("to", hex(other, f.bits), value_float_text(other, f) + (num_float_class(other, f) == FloatClass::kNormal ? "" : ", " + value_float_kind(other, f)));
    if (!num_float_apart(raw, other, f, &steps)) return p.line("steps", "", "none: a NaN is not among the numbers");
    p.line("steps", "", std::to_string(steps) + (steps == 1 ? " ULP" : " ULPs"));
}

}  // namespace blit
