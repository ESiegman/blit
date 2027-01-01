// A floating-point number by its bits (numformat.hpp's closer look, and
// floatscope.hpp's page of it): kinds, neighbours, steps between, rounding in
// each direction, NaNs' payloads, both byte orders.
#include <bit>
#include <cmath>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>

#include "floatscope.hpp"
#include "valuedecode.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static constexpr NumFormat kF16{NumFormat::kFloat, 16, 10}, kBf16{NumFormat::kFloat, 16, 7}, kF32{NumFormat::kFloat, 32, 23}, kF64{NumFormat::kFloat, 64, 52};

static std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "%llx", static_cast<unsigned long long>(v));
    return b;
}
static std::string next(u64 raw, const NumFormat& f) {
    u64 down = 0, up = 0;
    const bool d = num_float_next(raw, f, false, &down), u = num_float_next(raw, f, true, &up);
    return (d ? hex(down) : "none") + " " + (u ? hex(up) : "none");
}
static std::string apart(u64 a, u64 b, const NumFormat& f) {
    u64 n = 0;
    return num_float_apart(a, b, f, &n) ? std::to_string(n) : "none";
}
static std::string to(u64 raw, const NumFormat& from, const NumFormat& as, FloatRound r = FloatRound::kEven) {
    const FloatMade m = num_float_to(raw, from, as, r);
    return hex(m.raw) + (m.too_large ? " too large" : m.left == FloatMade::kTie ? " tie" : m.left ? " not exact" : "");
}
// In each of the five ways.
static std::string ways(u64 raw, const NumFormat& from, const NumFormat& as) {
    std::string out;
    for (const FloatRound r : kFloatRounds) out += (out.empty() ? "" : " ") + hex(num_float_to(raw, from, as, r).raw);
    return out;
}
static std::string read(const char* text, const NumFormat& f, FloatRound r = FloatRound::kEven) {
    FloatMade m;
    return num_float_read(text, f, r, &m) ? hex(m.raw) : "none";
}

static void kinds() {
    const std::pair<u64, const char*> all[] = {
        {0, "zero"}, {0x80000000, "negative zero"}, {1, "subnormal"}, {0x007fffff, "subnormal"}, {0x00800000, "normal"}, {0x7f7fffff, "normal"},
        {0x7f800000, "infinity"}, {0xff800000, "negative infinity"}, {0x7fc00000, "quiet NaN, payload 0x0"}, {0xffc12345, "quiet NaN, payload 0x12345"},
        {0x7f800001, "signaling NaN, payload 0x1"}, {0x7fbfffff, "signaling NaN, payload 0x3fffff"}};
    for (const auto& [raw, want] : all) check("kind of " + hex(raw), value_float_kind(raw, kF32), want);
    check("a double's payload", value_float_kind(0x7ff8deadbeef1234, kF64), "quiet NaN, payload 0xdeadbeef1234");
    check("a half's", value_float_kind(0x7d01, kF16), "signaling NaN, payload 0x101");
    NumFormat f;
    std::string why;
    (void)num_format_parse("e4m3fnuz", &f, &why);
    check("one NaN, where -0 would be", std::to_string(static_cast<int>(num_float_class(0x80, f))) + " " + next(0x81, f) + " " + next(0x7f, f), "6 82 0 7e none");
}

static void neighbours() {
    check("of one, f32", next(0x3f800000, kF32), "3f7fffff 3f800001");
    check("of one, f16", next(0x3c00, kF16), "3bff 3c01");
    check("of one, f64", next(0x3ff0000000000000, kF64), "3fefffffffffffff 3ff0000000000001");
    check("of one, bf16", next(0x3f80, kBf16), "3f7f 3f81");
    check("of minus one: above is toward zero", next(0xbf800000, kF32), "bf800001 bf7fffff");
    check("of zero", next(0, kF32), "80000001 1");
    check("of negative zero, the same", next(0x80000000, kF32), "80000001 1");
    check("of the smallest subnormals", next(1, kF32) + " " + next(0x80000001, kF32), "0 2 80000002 80000000");
    check("of the largest subnormal", next(0x007fffff, kF32), "7ffffe 800000");
    check("of the largest", next(0x7f7fffff, kF32), "7f7ffffe 7f800000");
    check("of the infinities", next(0x7f800000, kF32) + " " + next(0xff800000, kF32), "7f7fffff none none ff7fffff");
    check("of a NaN", next(0x7fc00000, kF32), "none none");
    u64 x = 0x9e3779b97f4a7c15;
    for (int i = 0; i < 20000; ++i) {
        x ^= x << 13, x ^= x >> 7, x ^= x << 17;
        const float v = std::bit_cast<float>(static_cast<u32>(x));
        if (std::isnan(v) || std::isinf(v) || v == 0) continue;
        u64 up = 0, down = 0;
        (void)num_float_next(static_cast<u32>(x), kF32, true, &up), (void)num_float_next(static_cast<u32>(x), kF32, false, &down);
        if (up == std::bit_cast<u32>(std::nextafterf(v, HUGE_VALF)) && down == std::bit_cast<u32>(std::nextafterf(v, -HUGE_VALF))) continue;
        check("as nextafterf has them", hex(static_cast<u32>(x)) + " " + hex(down) + " " + hex(up), "");
        break;
    }
}

static void distance() {
    check("the same", apart(0x3f800000, 0x3f800000, kF32), "0");
    check("the zeros are one place", apart(0, 0x80000000, kF32), "0");
    check("across zero", apart(1, 0x80000001, kF32), "2");
    check("one to two", apart(0x3f800000, 0x40000000, kF32), "8388608");
    check("to infinity", apart(0x7f7fffff, 0x7f800000, kF32), "1");
    check("from end to end of the doubles", apart(0x7ff0000000000000, 0xfff0000000000000, kF64), "18437736874454810624");
    check("no NaN", apart(0x7fc00000, 0, kF32), "none");
}

static void rounding() {
    // 1 + 2^-11: halfway between two halves, the one below even; 1 + 3 * 2^-11: the one above.
    check("a tie to even, below", to(0x3f801000, kF32, kF16), "3c00 tie");
    check("a tie to even, above", to(0x3f803000, kF32, kF16), "3c02 tie");
    check("just past the tie", to(0x3f801001, kF32, kF16), "3c01 not exact");
    check("just before it", to(0x3f800fff, kF32, kF16), "3c00 not exact");
    check("a tie, each way", ways(0x3f801000, kF32, kF16), "3c00 3c01 3c00 3c01 3c00");
    check("and below zero", ways(0xbf801000, kF32, kF16), "bc00 bc01 bc00 bc00 bc01");
    check("exact", to(0x3fc00000, kF32, kF16), "3e00");
    check("into the next power of two", to(0x3fffffff, kF32, kF16), "4000 not exact");
    check("the zeros keep their signs", to(0x80000000, kF32, kF16) + " " + to(0, kF32, kF16), "8000 0");
    check("half of the smallest: a tie to zero", to(0x33000000, kF32, kF16), "0 tie");
    check("each way", ways(0x33000000, kF32, kF16), "0 1 0 1 0");
    check("more than half of it", to(0x33000001, kF32, kF16), "1 not exact");
    check("a double's smallest, each way", ways(0x8000000000000001, kF64, kF32), "80000000 80000000 80000000 80000000 80000001");
    check("a subnormal made normal", to(0x387fffff, kF32, kF16), "400 not exact");
    check("too large", to(0x47800000, kF32, kF16), "7c00 too large");
    check("the tie at the end goes to infinity", to(0x477ff000, kF32, kF16), "7c00 too large");
    check("before it: the largest", to(0x477fefff, kF32, kF16), "7bff not exact");
    check("too large, each way", ways(0x47800000, kF32, kF16) + ", " + ways(0xc7800000, kF32, kF16), "7c00 7c00 7bff 7c00 7bff, fc00 fc00 fbff fbff fc00");
    check("infinite", to(0xff800000, kF32, kF16), "fc00");
    check("a half as a bfloat", to(0x3c01, kF16, kBf16), "3f80 not exact");
    check("a bfloat too large for a half", to(0x7f7f, kBf16, kF16), "7c00 too large");

    check("a NaN's payload, its high bits", to(0x7fc12000, kF32, kF16), "7e09");
    check("some lost", to(0x7fc12345, kF32, kF16), "7e09 not exact");
    check("made quiet, its sign kept", to(0xff802000, kF32, kF16), "fe01");
    check("a double's into a float", to(0x7ff8000020000000, kF64, kF32), "7fc00001");
    check("and up again", to(0x7fc00001, kF32, kF64), "7ff8000020000000");

    // As the processor does it, from double to float.
    u64 x = 0x9e3779b97f4a7c15;
    for (int i = 0; i < 50000; ++i) {
        x ^= x << 13, x ^= x >> 7, x ^= x << 17;
        // (An exponent about a float's range; half of them next to a tie.)
        u64 raw = (x & 0x800fffffffffffff) | (800 + (x >> 52) % 400) << 52;
        if (i & 1) raw = (raw & ~0x1fffffffull) + 0x10000000 + (static_cast<u64>(i) >> 1 & 3) - 1;
        const u32 want = std::bit_cast<u32>(static_cast<float>(std::bit_cast<double>(raw)));
        if (const u64 got = num_float_to(raw, kF64, kF32, FloatRound::kEven).raw; got != want) {
            check("a double as a float, " + hex(raw), hex(got), hex(want));
            break;
        }
    }
}

static void literals() {
    check("0.1", read("0.1", kF32) + " " + read("0.1", kF64) + " " + read("0.1", kF16), "3dcccccd 3fb999999999999a 2e66");
    check("0.1, held down and up", read("0.1", kF64, FloatRound::kDown) + " " + read("0.1", kF64, FloatRound::kUp), "3fb9999999999999 3fb999999999999a");
    check("-0.0", read("-0.0", kF32), "80000000");
    // Just above a tie, by less than a double can hold: rounded twice it would be 1.
    check("rounded once", read("1.00000005960464477539062500000000000000000001", kF32), "3f800001");
    check("the tie itself", read("1.000000059604644775390625", kF32), "3f800000");
    check("just below the next tie", read("1.00000017881393432617187499999999999999999", kF32), "3f800001");
    check("too small, too large", read("1e-999", kF64) + " " + read("1e-999", kF64, FloatRound::kUp) + " " + read("1e999", kF64) + " " + read("-1e999", kF64, FloatRound::kZero), "0 1 7ff0000000000000 ffefffffffffffff");
    check("with an exponent", read("15e-1", kF32) + " " + read("0.0015e+3", kF32) + " " + read(".5", kF32) + " " + read("1500.", kF32), "3fc00000 3fc00000 3f000000 44bb8000");
    check("no number", read("1e", kF32) + " " + read("x", kF32) + " " + read("1.2.3", kF32) + " " + read("", kF32), "none none none none");
    u64 raw = 0;
    std::string why;
    check("typed as bits: a NaN's are left alone", value_float_bits("0x7f812345", kF32, &raw, &why) ? hex(raw) : why, "7f812345");
    check("bits too many", value_float_bits("0x17f812345", kF32, &raw, &why) ? hex(raw) : why, "that does not fit in 32 bits");
}

static std::string page(const FloatLook& l) {
    ViewText t;
    float_page(&t, l);
    return t.text;
}
// The line of a page that starts with this word, its blanks one each.
static std::string line(const std::string& page, const std::string& name) {
    const size_t at = page.find("\n  " + name + " ");
    if (at == std::string::npos) return "no " + name;
    std::string out;
    for (size_t i = at + 3; i < page.size() && page[i] != '\n'; ++i)
        if (page[i] != ' ' || !out.ends_with(' ')) out += page[i];
    return out;
}

static void pages() {
    FloatLook l;
    l.from = "at 0x10", l.bytes = std::string("\x00\x00\x80\x3f\x00\x00\x00\x40", 8), l.memory = true, l.format = kF32;
    std::string p = page(l);
    check("bytes, little-endian", p.substr(0, p.find('\n')), "f32 1 \xC2\xB7 0x3f800000 \xC2\xB7 at 0x10");
    check("said", line(p, "bytes"), "bytes 00 00 80 3f, read little-endian");
    check("above", line(p, "above"), "above 0x3f800001 1.0000001");
    check("below", line(p, "below"), "below 0x3f7fffff 0.99999994");
    check("a step", line(p, "one ULP"), "one ULP 1.19209e-07 (2^-23), half of it toward zero");
    check("halfway stays at the even one", line(p, "1/2 of a step"), "1/2 of a step 0x3f800000 this one: a tie");
    check("three quarters", line(p, "3/4 of a step"), "3/4 of a step 0x3f800001 the next");
    check("the exponent", line(p, "exponent"), "exponent 0111 1111 127: 2^0");
    check("formats there are bytes for", std::to_string(float_look_formats(l).size()), "4");
    l.big = true, p = page(l);
    check("big-endian", p.substr(0, p.find('\n')) + "; " + line(p, "kind"), "f32 4.6006e-41 \xC2\xB7 0x0000803f \xC2\xB7 at 0x10; kind subnormal");
    l.big = false, l.format = kF64, p = page(l);
    check("as a double", p.substr(0, p.find(" \xC2\xB7")), "f64 2.000000473111868");
    l.format = kF32, l.round = FloatRound::kAway, p = page(l);
    check("a tie away from zero", line(p, "1/2 of a step"), "1/2 of a step 0x3f800001 the next: a tie");
    l.other = "1.5", p = page(l);
    check("steps to another", line(p, "steps"), "steps 4194304 ULPs");
    l.other = "0x7fc00000", p = page(l);
    check("to a NaN", line(p, "to") + "; " + line(p, "steps"), "to 0x7fc00000 nan, quiet NaN, payload 0x0; steps none: a NaN is not among the numbers");

    FloatLook n;
    n.bytes = float_bytes(0xffc12345, 32), n.big = true, n.format = kF32;
    p = page(n);
    check("a NaN: no neighbours", p.contains("Next to it") ? "said" : "not", "not");
    check("its payload", line(p, "kind") + "; " + line(p, "f16"), "kind quiet NaN, payload 0x12345; f16 0xfe09 quiet NaN, payload 0x9, its low bits lost");
    n.bytes = float_bytes(0x8000, 16), n.format = kF16, p = page(n);
    check("negative zero", line(p, "sign") + "; " + line(p, "kind") + "; " + line(p, "exactly"), "sign 1 negative; kind negative zero; exactly -0");
    check("only as wide as it is", std::to_string(float_look_formats(n).size()), "2");

    FloatLook w;
    w.written = "0.1", w.format = kF32, p = page(w);
    check("a literal", line(p, "written") + "; " + line(p, "exactly"), "written 0.1: this is 0.2 ULP above it; exactly 0.100000001490116119384765625");
    check("in a half", line(p, "f16"), "f16 0x2e66 0.1, 0.4 ULP below");
    w.round = FloatRound::kZero, p = page(w);
    check("rounded another way, from its digits", line(p, "this"), "this 0x3dcccccc 0.099999994");
    w.written = "1e300", w.round = FloatRound::kEven, p = page(w);
    check("too large", line(p, "written"), "written 1e300, too large: infinity");

    FloatHere h;
    check("bits in a line", value_float_at("x = 0x3F800000;", 6, true, &h) ? h.written + "/" + hex(h.raw) + "/" + h.format.text() : "none", "/3f800000/f32");
    check("a literal in one", value_float_at("x = -1'000.5f;", 6, true, &h) ? h.written + "/" + h.format.text() : "none", "-1000.5/f32");
    check("none", value_float_at("x = y;", 4, true, &h) ? "some" : "none", "none");
}

int main() {
    kinds();
    neighbours();
    distance();
    rounding();
    literals();
    pages();
    if (!failed) std::printf("floatscope: ok\n");
    return failed ? 1 : 0;
}
