// Test data and lookup tables from a recipe (datagen.hpp), and the formats
// numbers are kept in (numformat.hpp).
#include <bit>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>

#include "datagen.hpp"
#include "memtext.hpp"
#include "strutil.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static void check(const std::string& what, bool good) { check(what, good ? "yes" : "no", "yes"); }

// The data's text, " / " between lines; or why not.
static std::string made(const std::string& recipe, GenAs as = GenAs::kPlain, std::string* said = nullptr) {
    GenRecipe r;
    GenMade m;
    std::string why;
    if (!gen_parse(recipe, as, 5, &r, &why) || !gen_make(r, &m, &why)) return "! " + why;
    if (said) *said = m.said;
    std::string out;
    for (const char c : m.text) out += c == '\n' ? std::string(" / ") : std::string(1, c);
    return out;
}

static std::string bits_of(double v, const char* format, bool wrap = false, NumRound round = NumRound::kNearest) {
    NumFormat f;
    std::string why;
    u64 raw = 0;
    bool fits = true;
    if (!num_format_parse(format, &f, &why)) return why;
    if (!num_encode({true, 0, v}, f, round, wrap, &raw, &fits)) return "not a number";
    return hex_u64(raw) + (fits ? "" : " no");
}

static void formats() {
    NumFormat f;
    std::string why;
    for (const char* s : {"u8", "i12", "u64", "Q1.15", "UQ0.16", "Q8.8", "f16", "bf16", "f32", "f64"}) check(std::string("a format's name: ") + s, num_format_parse(s, &f, &why) ? f.text() : why, s);
    for (const auto& [c, want] : {std::pair{"uint8_t", "u8"}, {"int32_t", "i32"}, {"float", "f32"}, {"double", "f64"}, {"q4.4", "Q4.4"}}) check("C's name", num_format_parse(c, &f, &why) ? f.text() : why, want);
    for (const char* s : {"u0", "u65", "Q0.16", "Q40.40", "Q15", "x8", "", "u", "i8x"}) check(std::string("no format: ") + s, !num_format_parse(s, &f, &why));

    check("Q1.15: a half", bits_of(0.5, "Q1.15"), "0x4000");
    check("Q1.15: -1", bits_of(-1, "Q1.15"), "0x8000");
    check("Q1.15: 1 is held at the limit", bits_of(1, "Q1.15"), "0x7fff no");
    check("Q1.15: 1 wrapped", bits_of(1, "Q1.15", true), "0x8000 no");
    check("i8: a half goes away from zero", bits_of(-2.5, "i8"), "0xfd");
    check("i8: down", bits_of(-2.5, "i8", false, NumRound::kFloor), "0xfd");
    check("i8: down", bits_of(2.9, "i8", false, NumRound::kFloor), "0x2");
    check("i8: to zero", bits_of(-2.9, "i8", false, NumRound::kZero), "0xfe");
    check("u8: just under zero rounds to it", bits_of(-0.4, "u8"), "0x0");
    check("u8: below", bits_of(-3, "u8"), "0x0 no");
    check("u8: below, wrapped", bits_of(-3, "u8", true), "0xfd no");
    check("u64: the largest double in it", bits_of(0x1.fffffffffffffp63, "u64"), "0xfffffffffffff800");
    check("u64: 2^64", bits_of(0x1p64, "u64"), "0xffffffffffffffff no");
    check("i64: -2^63", bits_of(-0x1p63, "i64"), "0x8000000000000000");
    check("not a number", bits_of(std::nan(""), "f32"), "not a number");

    // IEEE 754's examples, half precision: https://en.wikipedia.org/wiki/Half-precision_floating-point_format
    check("f16: 1", bits_of(1, "f16"), "0x3c00");
    check("f16: 1/3", bits_of(1.0 / 3, "f16"), "0x3555");
    check("f16: the largest", bits_of(65504, "f16"), "0x7bff");
    check("f16: just under what rounds past it", bits_of(65519, "f16"), "0x7bff");
    check("f16: past it", bits_of(65520, "f16"), "0x7bff no");
    check("f16: the least subnormal", bits_of(0x1p-24, "f16"), "0x1");
    check("f16: half of that, to even", bits_of(0x1p-25, "f16"), "0x0");
    check("f16: the largest subnormal", bits_of(0x1.ff8p-15, "f16"), "0x3ff");
    check("f16: a subnormal rounded up to a normal", bits_of(0x1.fffp-15, "f16"), "0x400");
    check("f16: -2", bits_of(-2, "f16"), "0xc000");
    check("bf16: pi", bits_of(3.14159265358979, "bf16"), "0x4049");
    check("bf16: 1", bits_of(1, "bf16"), "0x3f80");
    bool same = true;
    num_format_parse("f32", &f, &why);
    for (const double v : {0.1, -1e-40, 3.4e38, 1e-46, 16777217.0, -0.0, 1.17549435e-38}) {
        u64 raw = 0;
        bool fits = true;
        same = same && num_encode({true, 0, v}, f, NumRound::kNearest, false, &raw, &fits) && fits && raw == std::bit_cast<u32>(static_cast<float>(v)) && num_value(raw, f) == static_cast<double>(static_cast<float>(v));
    }
    check("f32: as the compiler rounds a double", same);
    // Every f16 and bf16 there is, read and made again.
    for (const char* s : {"f16", "bf16"}) {
        num_format_parse(s, &f, &why);
        u32 wrong = 0;
        for (u32 raw = 0; raw < 0x10000; ++raw) {
            const u32 e = (raw & 0x7fff) >> f.frac;
            if (e == (0x7fffu >> f.frac)) continue;  // (infinite, or not a number)
            u64 back = 0;
            bool fits = true;
            wrong += !num_encode({true, 0, num_value(raw, f)}, f, NumRound::kNearest, false, &back, &fits) || !fits || back != raw;
        }
        check(std::string(s) + ": each value back to its bits", std::to_string(wrong), "0");
    }
}

static void tables() {
    std::string said;
    check("a sine in Q1.15", made("table sin(2*pi*i/n) n=8 format=Q1.15", GenAs::kPlain, &said), "0 / 23170 / 32767 / 23170 / 0 / -23170 / -32768 / -23170 / ");
    check("what is said of it", said, "8 values of Q1.15, from -1 to 0.999969; 1 held at its limit");
    check("as a C array, with its recipe", made("table sin(2*pi*i/n) n=4 format=Q1.15 name=sine", GenAs::kC),
          "// blit: generate table sin(2*pi*i/n) n=4 format=Q1.15 name=sine as=c / static const int16_t sine[4] = { /          0,  32767,      0, -32768 / }; / // blit: end / ");
    check("as a .mem file", made("table sin(2*pi*i/n) n=4 format=Q1.15 as=mem"), "// blit: generate table sin(2*pi*i/n) n=4 format=Q1.15 as=mem / 0000 / 7fff / 0000 / 8000 / // blit: end / ");
    check("at an address, no comments", made("table i n=2 format=u12 as=mem at=0x100 note=no"), "@100 / 000 / 001 / ");
    check("binary", made("table i n=3 format=u4 as=mem base=bin note=no"), "0000 / 0001 / 0010 / ");
    check("plain numbers with their recipe", made("table i*i n=3 format=u8 note=yes"), "# blit: generate table i*i n=3 format=u8 note=yes as=plain / 0 / 1 / 4 / # blit: end / ");
    check("integers divided exactly", made("table 10*i/4 n=3 format=f32"), "0 / 2.5 / 5 / ");
    check("integers to 64 bits", made("table 0xffffffffffffffff-i n=2 format=u64"), "18446744073709551615 / 18446744073709551614 / ");
    check("x, its end left out", made("table x x=-1..1 n=4 format=f32"), "-1 / -0.5 / 0 / 0.5 / ");
    check("x, with its end", made("table x x=-pi..=pi n=3 format=f32"), "-3.1415927 / 0 / 3.1415927 / ");
    check("x from 0 to 1 unless said", made("table x*4 n=4 format=u8"), "0 / 1 / 2 / 3 / ");
    check("floats in C", made("table i/2 n=3 format=f32 as=c note=no name=f"), "static const float f[3] = { /     0.0f, 0.5f, 1.0f / }; / ");
    check("doubles in C", made("table 0.1*i n=2 format=f64 as=c note=no name=f"), "static const double f[2] = { /     0.0, 0.1 / }; / ");
    check("halves in C, as their bits", made("table i n=2 format=f16 as=c note=no name=f"), "static const uint16_t f[2] = { /     0x0000, 0x3c00 / }; / ");
    check("floats' bits in a .mem file", made("table 1.5 n=1 format=f32 as=mem note=no"), "3fc00000 / ");
    check("walking ones", made("table 1<<(i%8) n=3 format=u8 base=hex"), "0x01 / 0x02 / 0x04 / ");
    check("a small signed format in C, hexadecimal", made("table -i n=3 format=i4 as=c base=hex note=no name=t"), "static const int8_t t[3] = { /      0x0, -0x1, -0x2 / }; / ");
    check("the least of 64 bits in C", made("table -(2**63) n=1 format=i64 as=c note=no name=t"), "static const int64_t t[1] = { /     -9223372036854775807 - 1 / }; / ");
    check("wrapped", made("table i*200 n=3 format=u8 overflow=wrap", GenAs::kPlain, &said), "0 / 200 / 144 / ");
    check("wrapped, said", said, "3 values of u8, from 0 to 200; 1 wrapped round");
    check("an error where it does not fit", made("table i*200 n=3 format=u8 overflow=error"), "! 400 does not fit in u8 (at i = 2)");
    check("rounding", made("table i/4 n=4 format=u8 round=floor"), "0 / 0 / 0 / 0 / ");

    check("no value there", made("table log(i) n=4"), "! the formula gives no finite number (at i = 0)");
    check("a formula not understood", made("table sine(i) n=4"), "! there is no function sine()");
    check("division by zero", made("table 1/(i-2) n=4"), "! division by zero (at i = 2)");
    check("no formula", made("table n=4").starts_with("! a table needs a formula"));
    check("how many", made("table i"), "! how many? n=256");
    check("too many", made("table i n=1<<20"), "! n: takes a whole number from 1 to 262144");
    check("twice", made("table i n=4 n=5"), "! n is there twice");
    check("another kind's key", made("table i n=4 seed=1"), "! table takes no seed");
    check("no such format", made("table i n=4 format=u99"), "! format: a number has 1 to 64 bits");
    check("no such kind", made("sine n=4"), "! \"sine\" is not table, prbs7, random or uuid");
    check("a blank in a value", made("table i n=4 name= x").starts_with("! name: "));
    check("a key misspelt after one", made("table i n=4 fromat=u8").starts_with("! \"fromat=u8\" is not understood"));
    check("a name that is none in C", made("table i n=4 name=2x"), "! name: is letters, digits and _, no digit first");
    check("decimal in a .mem file", made("table i n=4 as=mem base=dec"), "! base: a .mem file is hex or bin");
}

// The sequence's bits, one a value.
static std::string prbs(const std::string& what) { return made("prbs" + what + " format=u1"); }

static void sequences() {
    // PRBS7 from https://en.wikipedia.org/wiki/Pseudorandom_binary_sequence: its
    // register starts at 0x02, and each step's lowest bit is the one shifted in.
    std::string want;
    u8 a = 0x02;
    for (int i = 0; i < 40; ++i) {
        a = static_cast<u8>(((a << 1) | (((a >> 6) ^ (a >> 5)) & 1)) & 0x7f);
        want += (a & 1) ? "1 / " : "0 / ";
    }
    check("PRBS7", prbs("7 n=40 seed=2"), want);
    check("the same by its polynomial", prbs(" x^7+x^6+1 n=40 seed=2"), want);
    // Each one's period is 2^bits - 1, no less: that many bits hold one more 1
    // than 0 and come again.
    for (const u32 bits : {7u, 9u, 11u, 13u, 15u}) {
        const u32 period = (1u << bits) - 1;
        std::string s;
        for (const char c : prbs(std::to_string(bits) + " n=" + std::to_string(period * 2)))
            if (c == '0' || c == '1') s += c;
        std::set<std::string> windows;
        for (u32 i = 0; i < period; ++i) windows.insert(s.substr(i, bits));
        check("PRBS" + std::to_string(bits) + ": every state once in a period", windows.size() == period && s.substr(0, period) == s.substr(period));
    }
    const std::string msb = made("prbs7 n=2 format=u8 seed=2 base=bin"), lsb = made("prbs7 n=2 format=u8 seed=2 base=bin order=lsb");
    std::string first, last;
    for (int i = 0; i < 8; ++i) first += want[static_cast<size_t>(i) * 4], last.insert(0, 1, want[static_cast<size_t>(i) * 4]);
    check("in words, the first bit high", msb.substr(0, 10), "0b" + first);
    check("in words, the first bit low", lsb.substr(0, 10), "0b" + last);
    check("inverted", made("prbs7 n=3 format=u1 seed=2 invert=yes") != made("prbs7 n=3 format=u1 seed=2"));
    check("all ones unless said, and written so", made("prbs9 n=1 format=u8 as=mem").starts_with("// blit: generate prbs9 n=1 format=u8 as=mem seed=0x1ff / "));
    check("a register of zeros stays so", made("prbs7 n=1 format=u8 seed=0"), "! seed: the register's 7 bits, not all 0: 1 to 0x7f");
    check("a seed too long", made("prbs7 n=1 format=u8 seed=0x80"), "! seed: the register's 7 bits, not all 0: 1 to 0x7f");
    check("not in words", made("prbs7 n=1 format=i8"), "! a bit sequence is written in words: format=u1 to u64");
    check("no polynomial", made("prbs8 n=1 format=u8").starts_with("! \"prbs8\" is no polynomial"));
    check("one without its 1", made("prbs x^7+x^6 n=1 format=u8").starts_with("! a sequence's polynomial ends in +1"));
}

static void randoms() {
    // splitmix64's first values from the seed 1234567, as its test vectors have
    // them: https://rosettacode.org/wiki/Pseudo-random_numbers/Splitmix64
    check("splitmix64", made("random n=5 format=u64 seed=1234567"), "6457827717110365317 / 3203168211198807973 / 9817491932198370423 / 4593380528125082431 / 16408922859458223821 / ");
    check("the same from the same seed", made("random n=50 format=i12 seed=7"), made("random n=50 format=i12 seed=7"));
    check("others from another", made("random n=50 format=i12 seed=7") != made("random n=50 format=i12 seed=8"));
    check("a seed given is written", made("random n=1 format=u8 note=yes").starts_with("# blit: generate random n=1 format=u8 note=yes seed=5 as=plain / "));
    std::set<std::string> seen;
    std::string all = made("random n=500 format=i8 from=-3 to=2 seed=1"), word;
    for (const char c : all) {
        if (c == '/') seen.insert(std::string(str_trim(word))), word.clear();
        else word += c;
    }
    std::string got;
    for (const std::string& s : seen) got += s + " ";
    check("from and to, both among them", got, "-1 -2 -3 0 1 2 ");
    std::string said;
    made("random n=1000 format=f32 seed=3", GenAs::kPlain, &said);
    check("floats from 0 to 1", said.starts_with("1000 values of f32, from 0.00") && said.find(" to 0.99") != std::string::npos);
    check("fixed point between two values", made("random n=200 format=Q4.4 from=0.5 to=0.5 seed=1").starts_with("8 / 8 / "));
    check("the wrong way round", made("random n=1 format=i8 from=2 to=-2"), "! from is more than to");
    check("too large", made("random n=1 format=i8 to=200"), "! to does not fit in i8");

    const std::string ids = made("uuid n=2 seed=1");
    check("a UUID's form, version 4", ids.size() == 2 * 39 && ids[8] == '-' && ids[13] == '-' && ids[14] == '4' && ids[18] == '-' && std::string("89ab").find(ids[19]) != std::string::npos && ids[23] == '-');
    check("two that differ", ids.substr(0, 36) != ids.substr(39, 36));
    std::string hex;
    for (const char c : ids.substr(0, 36))
        if (c != '-') hex += c;
    check("as a memory's words", made("uuid n=1 seed=1 as=mem note=no"), hex + " / ");
    const std::string c = made("uuid n=1 seed=1 as=c note=no");
    check("as bytes in C", c.starts_with("static const uint8_t ids[1][16] = { /     {0x" + hex.substr(0, 2) + ", 0x" + hex.substr(2, 2) + ", ") && c.ends_with("0x" + hex.substr(30) + "},  // " + ids.substr(0, 36) + " / }; / "));
    check("no format of its own", made("uuid n=1 format=u8"), "! uuid takes no format");
}

static void in_texts() {
    // What is written is read back by blit's own reader of memory files.
    GenRecipe r;
    GenMade m;
    std::string why;
    MemText mem;
    check("a .mem file read back", gen_parse("table i*3 n=300 format=u12 as=mem at=0x10", GenAs::kC, 0, &r, &why) && gen_make(r, &m, &why) && mem_read(m.text, MemForm::kHex, &mem, &why) && mem.words.size() == 300 && mem.words[299].address == 0x10 + 299 && mem.words[299].value == std::string("\x03\x81", 2));

    const std::string text = "int a;\n  // blit: generate table i n=2 format=u8 name=t\nint b;\n";
    std::vector<GenBlock> b = gen_blocks(text, GenAs::kC);
    check("a recipe written by hand", b.size() == 1 && b[0].at == 7 && b[0].indent == "  " && text.substr(b[0].to) == "\nint b;\n");
    GenAgain again;
    check("its data made", gen_again(text, GenAs::kC, false, 0, &again, &why) && again.blocks == 1 && again.changes.size() == 1);
    const std::string now = apply_changes(text, again.changes);
    check("under it, indented", now, "int a;\n  // blit: generate table i n=2 format=u8 name=t as=c\n  static const uint8_t t[2] = {\n      0, 1\n  };\n  // blit: end\nint b;\n");
    check("made again: the same, nothing to change", gen_again(now, GenAs::kC, false, 9, &again, &why) && again.blocks == 1 && again.changes.empty());
    std::string edited = now;
    edited.replace(edited.find("0, 1"), 4, "7, 7");
    check("a value typed over is put back", gen_again(edited, GenAs::kC, false, 9, &again, &why) && apply_changes(edited, again.changes) == now);
    std::string crlf = gen_placed(now, "", true);
    check("a CRLF file stays one", gen_again(crlf, GenAs::kC, true, 9, &again, &why) && again.changes.empty());
    const std::string seeded = "# blit: generate uuid n=1 note=yes\n# blit: generate uuid n=1 note=yes\n";
    check("the seeds given differ", gen_again(seeded, GenAs::kC, false, 9, &again, &why) && again.changes.size() == 2);
    const std::string ids = apply_changes(seeded, again.changes);
    check("and are kept", ids.find("seed=9 as=plain") != std::string::npos && ids.find("seed=10 as=plain") != std::string::npos && gen_again(ids, GenAs::kC, false, 70, &again, &why) && again.changes.empty());
    check("a .mem file's comment", gen_again("// blit: generate table i n=2 format=u8", GenAs::kMem, false, 0, &again, &why) && again.changes[0].with.find("\n00\n01\n") != std::string::npos);
    check("an error with its line", !gen_again("\n\n// blit: generate table i\n", GenAs::kC, false, 0, &again, &why) && why == "line 3: how many? n=256");
    for (const GenPreset& p : gen_presets(3))
        for (const GenAs as : {GenAs::kC, GenAs::kMem, GenAs::kPlain}) {
            const bool dec = as == GenAs::kMem;
            check("to start from: " + p.recipe, gen_parse(p.recipe, as, 0, &r, &why) && gen_make(r, &m, &why) && (dec || m.clipped <= 1) ? "" : why, "");
        }
}

static void small_floats() {
    check("8-bit floats", made("table i n=4 format=e4m3"), "0 / 1 / 2 / 3 / ");
    check("in C, their bits", made("table i+1 n=2 format=e4m3", GenAs::kC).find("0x38, 0x40") != std::string::npos);
    check("beyond the format", made("table 500+i n=1 format=e4m3"), "448 / ");
}

int main() {
    small_floats();
    formats();
    tables();
    sequences();
    randoms();
    in_texts();
    if (!failed) std::puts("datagen: all good");
    return failed != 0;
}
