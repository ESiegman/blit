// Bytes as values (bytevalues.cpp): a struct's fields listed and laid over
// rows, its bit-fields and its padding, what is past the end; and the numbers
// and times that the bytes at a place are.
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "bytevalues.hpp"
#include "hexrows.hpp"

using namespace blit;

static int failed = 0;
static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL %s\n--- got\n%s\n--- want\n%s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

static StructLayout laid(const std::string& decl, const StructAbi& abi = {}) {
    StructLayout s;
    std::string why;
    if (!struct_parse(decl, &s, &why, abi)) check(decl, why, "a struct");
    return s;
}
static std::string bytes_of(std::initializer_list<int> list) {
    std::string out;
    for (const int b : list) out += static_cast<char>(b);
    return out;
}

// "offset.bit+bits" or "offset+bytes" a field, then the size.
static std::string places(const std::string& decl, const StructAbi& abi = {}) {
    const StructLayout s = laid(decl, abi);
    std::string out;
    for (const StructField& f : s.fields) out += std::to_string(f.offset) + (f.bits ? "." + std::to_string(f.bit) : "") + "+" + (f.bits ? std::to_string(f.bits) + "b" : std::to_string(f.bytes())) + " ";
    return out + "= " + std::to_string(s.size);
}

// Where C compilers put bit-fields (what clang makes of each on a 64-bit machine).
static void bit_places() {
    check("side by side", places("struct { u32 a:3; u32 b : 5, c:24; }"), "0.0+3b 0.3+5b 1.0+24b = 4");
    check("one that would cross its type's unit: the next", places("struct { u8 x; u32 a:3; u32 b:30; u16 c; }"), "0+1 1.0+3b 4.0+30b 8+2 = 12");
    check("into the next unit", places("struct { u8 x; u32 a:3; u32 b:20; u32 c:2; }"), "0+1 1.0+3b 1.3+20b 4.0+2b = 8");
    check("one of no bits ends the unit", places("struct { u32 a:3; u32 :0; u32 b:1; u8 y; }"), "0.0+3b 4.0+1b 5+1 = 8");
    check("one with no name takes room", places("struct { u8 x; u32 :5; u8 y; }"), "0+1 2+1 = 3");
    check("types of two sizes", places("struct { u8 a:4; u16 b:9; u8 c:3; }"), "0.0+4b 0.4+9b 1.5+3b = 2");
    check("packed: no gaps", places("struct packed { u8 x; u32 a:3; u32 b:30; u64 c:40; u8 z; }"), "0+1 1.0+3b 1.3+30b 5.1+40b 11+1 = 12");
    check("of 64 bits", places("struct { u64 a:33; u32 b:31; int c:5; }"), "0.0+33b 4.1+31b 8.0+5b = 16");
    StructLayout s;
    std::string why;
    for (const char* const no : {"struct { u32 a:33; }", "struct { u32 a:0; }", "struct { u32 a:WIDE; }", "struct { float a:3; }", "struct { u32 *a:3; }", "struct { u32 a:; }"}) check(no, struct_parse(no, &s, &why) ? "laid" : "refused", "refused");
}

// An array, two bit-fields and padding in three places.
static const char* const kRecord = "struct rec { u8 tag; u16 v[3]; u32 mode:3; int step:9; u64 len; u8 end; }";
static const std::string kBytes = bytes_of({0x07, 0xee, 1, 0, 2, 0, 3, 0, 0xfd, 0x0f, 0, 0, 0, 0, 0, 0, 0x10, 0, 0, 0, 0, 0, 0, 0, 0x55, 0, 0, 0, 0, 0, 0, 0});

static void listing() {
    StructLayout s = laid(kRecord);
    check("the fields, the padding between and after them", struct_page(s, "at 0x0", kBytes).text,
          "struct rec at 0x0 (32 bytes)\n"
          "+0x0000    u8       tag        0x07 (7)\n"
          "+0x0001    1 byte   (padding)  ee\n"
          "+0x0002    u16[3]   v          {0x0001 (1), 0x0002 (2), 0x0003 (3)}\n"
          "+0x0008.0  u32:3    mode       0x5 (5)\n"
          "+0x0008.3  int:9    step       -1 (0x1ff)\n"
          "+0x000a    6 bytes  (padding)  00 00 00 00 00 00\n"
          "+0x0010    u64      len        0x0000000000000010 (16)\n"
          "+0x0018    u8       end        0x55 (85)\n"
          "+0x0019    7 bytes  (padding)  00 00 00 00 00 00 00\n");
    const StructPage p = struct_page(s, "at 0x0", kBytes);
    std::string runs;
    for (size_t i = 0; i < 6; ++i) runs += std::to_string(p.off[i]) + ":" + std::to_string(p.style[i]) + " ";
    check("its colours", runs, "0:3 29:4 40:0 69:4 80:4 103:4 ");
    s.big_endian = true;
    // (The other order: the bit-fields from each byte's highest bit, as a big-endian machine's compiler fills them.)
    const std::string big = struct_page(s, "at 0x0", kBytes).text;
    check("big-endian: a number, an array, bit-fields",
          std::to_string(big.contains("rec at 0x0 (32 bytes, big-endian)")) + std::to_string(big.contains("{0x0100 (256), 0x0200 (512), 0x0300 (768)}")) + std::to_string(big.contains("mode       0x7 (7)")) + std::to_string(big.contains("step       -48 (0x1d0)")), "1111");
    s.big_endian = false;
    const std::string cut = struct_page(s, "over 17 bytes selected", std::string_view(kBytes).substr(0, 17)).text;
    check("past the end, one wording", cut.substr(cut.find("+0x0010")), "+0x0010    u64      len        (past the end)\n+0x0018    u8       end        (past the end)\n+0x0019    7 bytes  (padding)  (past the end)\n");
    check("no name", struct_title(laid("struct { u8 a; }"), "at 0x4"), "struct at 0x4 (1 bytes)");
}

static std::string on_row(const StructLayout& s, i64 row, u32 count, std::string_view bytes = kBytes) {
    const StructRow r = struct_row(s, bytes, row, count);
    std::string out;
    for (const StructRow::Run& x : r.runs) out += std::to_string(x.from) + "-" + std::to_string(x.to) + ":" + s.fields[x.field].name + " ";
    for (const auto& [field, said] : r.notes) out += "| " + said + " ";
    return out;
}

static void rows() {
    const StructLayout s = laid(kRecord);
    check("the first row: a byte two bit-fields share is the first one's", on_row(s, 0, 16), "0-1:tag 2-8:v 8-9:mode 9-10:step | tag=0x07 | v={0x0001, 0x0002, 0x0003} | mode=0x5 | step=-1 (0x1ff) ");
    check("the next", on_row(s, 16, 16), "0-8:len 8-9:end | len=0x0000000000000010 | end=0x55 ");
    check("laid from inside a row", on_row(s, -14, 16), "14-15:tag | tag=0x07 ");
    check("and the one after: what goes on from it", on_row(s, 4, 16).substr(0, 29), "0-4:v 4-5:mode 5-6:step 12-16");
    check("before it, after it", on_row(s, -16, 16) + on_row(s, 32, 16), "");
    check("past the end there too", on_row(s, 16, 1, std::string_view(kBytes).substr(0, 17)), "0-1:len | len=(past the end) ");
}

static std::string values(std::string bytes, bool big = false) {
    std::string out;
    for (const ValueRow& r : byte_values({std::move(bytes), 0x40, big, false})) out += r.text + "\n";
    return out;
}

static void numbers() {
    check("none", values({}), "");
    check("eight bytes: each size, in both orders", values(bytes_of({0, 0, 0x80, 0x3f, 0xff, 0xff, 0xff, 0xff})),
          "at 0x40, read little-endian (~ swaps the order)\n"
          "byte    0x00  0  '\\x00'\n"
          "        little-endian                   big-endian\n"
          "16-bit  0x0000                          0x0000\n"
          "u16     0                               0\n"
          "f16     0                               0\n"
          "32-bit  0x3f800000                      0x0000803f\n"
          "u32     1065353216                      32831\n"
          "f32     1                               4.6006e-41 subnormal\n"
          "64-bit  0xffffffff3f800000              0x0000803fffffffff\n"
          "u64     18446744070479937536            141012366262271\n"
          "i64     -3229614080                     141012366262271\n"
          "f64     nan quiet 0x7ffff3f800000       6.96693658089713e-310 subnormal\n"
          "time    2003-10-05 11:26:56 UTC  (u32, little-endian)\n");
    const std::string time = bytes_of({0x65, 0x53, 0xf1, 0x00});
    check("swapped: the other order first", values(time, true).substr(0, 122), "at 0x40, read big-endian (~ swaps the order)\nbyte    0x65  101  'e'\n        big-endian                      little-endian\n");
    check("a time, and which reading it is of", std::to_string(values(time).contains("time    2023-11-14 22:13:20 UTC  (u32, big-endian)\n")) + std::to_string(values(time, true).contains("time    2023-11-14 22:13:20 UTC  (u32, big-endian)\n")), "11");
    check("milliseconds in 64 bits", std::to_string(values(bytes_of({0, 0, 0x01, 0x8b, 0xcf, 0xe5, 0x68, 0x00}), true).contains("time    2023-11-14 22:13:20.000 UTC  (u64, big-endian)\n")), "1");
    const std::string three = values(bytes_of({0xff, 0xfe, 0x01}));
    check("three bytes: the 16-bit ones, then the end", three.substr(three.find("16-bit")), "16-bit  0xfeff                          0xfffe\nu16     65279                           65534\ni16     -257                            -2\nf16     nan quiet 0xff                  nan quiet 0x1fe\n32-bit  (past the end)\n");
    check("a byte with a sign", three.substr(three.find("byte"), 25), "byte    0xff  255  i8 -1\n");
    // (Every word is read as a number, whatever text its digits would make.)
    u64 x = 0x9e3779b97f4a7c15;
    for (int i = 0; i < 20000; ++i) {
        x ^= x << 13, x ^= x >> 7, x ^= x << 17;
        std::string b;
        for (int k = 0; k < 8; ++k) b += static_cast<char>(x >> (8 * k));
        const std::string v = values(b);
        if (v.contains("u64     " + std::to_string(x) + " ") && v.contains("u32     " + std::to_string(static_cast<u32>(x)) + " ")) continue;
        check("a word", v, std::to_string(x));
        break;
    }
}

int main() {
    bit_places();
    listing();
    rows();
    numbers();
    if (!failed) std::printf("bytevalues: ok\n");
    return failed ? 1 : 0;
}
