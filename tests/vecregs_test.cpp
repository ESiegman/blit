// The CPU's vector registers as lanes (vecregs.hpp): what gdb and lldb said
// of them on x86-64, Arm (NEON, and SVE at 256 bits), a big-endian Arm and
// RISC-V's V, recorded (tests/vecregs/: `grow(a, b)` or its result, with a =
// {1, 2, 3, 4} and b = {0.5, 0.25, 2, 8}, or the result {1.5, 2.5, 9, 36}),
// each architecture through the same code.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "vecregs.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string file(const std::string& name) {
    std::ifstream in("tests/vecregs/" + name);
    std::stringstream s;
    s << in.rdbuf();
    if (!in) std::printf("FAIL: %s cannot be read\n", name.c_str()), ++failed;
    return s.str();
}

static VecRegs read(const std::string& name) {
    VecRegs r;
    std::string why;
    const std::string said = file(name);
    if (name.ends_with(".gdb")) {
        if (!vec_read_gdb(said, &r, &why)) check(name, why, "read");
        return r;
    }
    const std::string hex = "(lldb) " + std::string(kVecLldbHex) + "\n", bytes = "(lldb) " + std::string(kVecLldbBytes) + "\n", all = "(lldb) " + std::string(kVecLldbAll) + "\n";
    const size_t a = said.find(hex), b = said.find(bytes), c = said.find(all);
    if (a == std::string::npos || b == std::string::npos || c == std::string::npos) return check(name, "not as recorded", "read"), r;
    if (!vec_read_lldb(said.substr(c), said.substr(a, b - a), said.substr(b, c - b), &r, &why)) check(name, why, "read");
    return r;
}

static std::string banks(const VecRegs& r) {
    std::string s, low;
    for (const VecBank& b : vec_banks(r))
        if (b.name.ends_with(" bits")) low += " " + std::to_string(b.size * 8);
        else s += (s.empty() ? "" : ", ") + b.name + " " + std::to_string(b.size * 8);
    return s + (low.empty() ? "" : "; low" + low) + (r.big ? " (big-endian)" : "");
}
static std::string lanes(const VecRegs& r, const std::string& reg, const char* type) {
    const LaneType* t = lane_type(type);
    if (!t) return "no such type";
    for (const VecReg& v : r.regs) {
        if (v.name != reg) continue;
        std::string s;
        for (size_t i = 0; i + t->size <= v.bytes.size() && i < 16 * t->size; i += t->size) s += (s.empty() ? "" : " ") + lane_text(*t, std::string_view(v.bytes).substr(i, t->size), r.big);
        return s;
    }
    return "no such register";
}
static std::string lane(const char* type, const std::string& bytes, bool big = false) { return lane_text(*lane_type(type), bytes, big); }

int main() {
    // The same values on each, from each debugger, wherever they are kept.
    const std::string half(" 0 0 0 0");
    VecRegs r = read("x86-64.gdb");
    check("x86-64, gdb: banks", banks(r), "zmm0\xE2\x80\x93zmm2 512; low 256 128");
    check("x86-64, gdb: a", lanes(r, "zmm0", "f32"), "1 2 3 4" + half + half + half);
    check("x86-64, gdb: b in 512 bits", lanes(r, "zmm1", "f32"), "0.5 0.25 2 8" + half + half + half);
    r = read("x86-64.lldb");
    check("x86-64, lldb: banks", banks(r), "ymm0\xE2\x80\x93ymm2 256, xmm0\xE2\x80\x93xmm2 128");
    check("x86-64, lldb: a", lanes(r, "ymm0", "f32"), "1 2 3 4" + half);
    check("x86-64, lldb: a as hex", lanes(r, "xmm0", "x32"), "3f800000 40000000 40400000 40800000");
    for (const char* n : {"arm-neon.gdb", "arm-neon.lldb"}) {
        r = read(n);
        check(std::string(n) + ": banks", banks(r), "v0\xE2\x80\x93v2 128");
        check(std::string(n) + ": the result", lanes(r, "v0", "f32"), "1.5 2.5 9 36");
        check(std::string(n) + ": b", lanes(r, "v1", "f32"), "0.5 0.25 2 8");
    }
    r = read("arm-sve.gdb");
    check("SVE, gdb: banks", banks(r), "z0\xE2\x80\x93z2 2048, p0\xE2\x80\x93p2 256, v0\xE2\x80\x93v2 128, zt0 512; low 1024 512");
    check("SVE, gdb: the result", lanes(r, "z0", "f32").substr(0, 12), "1.5 2.5 9 36");
    r = read("arm-sve.lldb");
    check("SVE, lldb: banks", banks(r), "z0\xE2\x80\x93z2 256, v0\xE2\x80\x93v2 128, p0\xE2\x80\x93p2 32, zt0 512");
    check("SVE, lldb: the result", lanes(r, "z0", "f32"), "1.5 2.5 9 36" + half);
    for (const char* n : {"riscv-v.gdb", "riscv-v.lldb"}) {
        r = read(n);
        check(std::string(n) + ": banks", banks(r), "v0\xE2\x80\x93v2 128");
        check(std::string(n) + ": the result", lanes(r, "v1", "f32"), "1.5 2.5 9 36");
        check(std::string(n) + ": b", lanes(r, "v2", "f32"), "0.5 0.25 2 8");
    }
    r = read("arm-big-endian.gdb");
    check("big-endian: banks", banks(r), "v0\xE2\x80\x93v2 128 (big-endian)");
    check("big-endian: b", lanes(r, "v1", "f32"), "0.5 0.25 2 8");

    // lldb's word on the byte order: the program counter's bytes.
    std::string why;
    VecRegs big;
    vec_read_lldb("      v1 = {0x3f 0x00 0x00 0x00 0x3e 0x80 0x00 0x00}\n", "      pc = 0x0000000000400760  f\n", "      pc = 0000000000400760   f\n", &big, &why);
    check("lldb, big-endian", lanes(big, "v1", "f32") + banks(big), "0.5 0.25v1 64 (big-endian)");
    // Without vector registers, or without an answer: said why.
    check("none, gdb", std::to_string(vec_read_gdb("{\"big\": false, \"regs\": []}\n", &r, &why)) + why, "0This target has no vector registers, or they cannot be read in this frame");
    check("none, lldb", std::to_string(vec_read_lldb("General Purpose Registers:\n       r0 = 0x00000000\n", "pc = 0x0", "pc = 00", &r, &why)) + why, "0This target has no vector registers, or they cannot be read in this frame");
    check("refused, lldb", std::to_string(vec_read_lldb("error: invalid thread\n", "", "", &r, &why)) + why, "0error: invalid thread");
    check("refused, gdb", std::to_string(vec_read_gdb("Error occurred in Python: No frame is currently selected.\n", &r, &why)) + why, "0Error occurred in Python: No frame is currently selected.");

    // A lane as each type.
    check("i8", lane("i8", "\xFF"), "-1");
    check("u8", lane("u8", "\xFF"), "255");
    check("i16", lane("i16", std::string("\x00\x80", 2)), "-32768");
    check("i16, big-endian", lane("i16", std::string("\x80\x01", 2), true), "-32767");
    check("u64", lane("u64", std::string(8, '\xFF')), "18446744073709551615");
    check("i64", lane("i64", std::string(8, '\xFF')), "-1");
    check("f64", lane("f64", std::string("\x18\x2D\x44\x54\xFB\x21\x09\x40", 8)), "3.141592654");
    check("f16", lane("f16", std::string("\x00\x3E", 2)), "1.5");
    check("f16, its least", lane("f16", std::string("\x01\x00", 2)), "5.9605e-08");
    check("f16, infinite", lane("f16", std::string("\x00\xFC", 2)), "-inf");
    check("bf16", lane("bf16", std::string("\xC0\x3F", 2)), "1.5");
    check("f32, no number", lane("f32", std::string("\x00\x00\xC0\x7F", 4)), "nan");
    check("x128", lane("x128", std::string("\x01", 1) + std::string(15, '\0')), "00000000000000000000000000000001");
    std::string fit;
    for (const LaneType* t : lane_types_for(4)) fit += std::string(fit.empty() ? "" : " ") + t->name;
    check("what fits 32 bits", fit, "f32 f16 bf16 i8 i16 i32 u8 u16 u32 x8 x16 x32");
    check("in words", lane_type_words(*lane_type("f32"), 32), "f32 \xC2\xB7 8 lanes, floats");

    // A wide bank's low part, where the debugger has no name for it.
    r = read("x86-64.gdb");
    ViewText low;
    vec_text(&low, r, vec_banks(r)[2], *lane_type("f32"), {}, "");
    check("the low 128 bits", low.text.substr(low.text.find("\n\n") + 2, low.text.rfind("zmm2") - low.text.find("\n\n") - 2),
          "lane             0             1             2             3\nzmm0             1             2             3             4\nzmm1           0.5          0.25             2             8\n");

    // The tab: a lane a column, those that changed since the last stop in the accent.
    r = read("x86-64.lldb");
    ViewText t;
    std::string was = r.regs[0].bytes;
    std::map<std::string, std::string> before;
    for (const VecReg& v : r.regs) before[v.name] = v.bytes;
    before["xmm1"][5] ^= 1;
    std::vector<VecCell> cells;
    vec_text(&t, r, vec_banks(r)[1], *lane_type("f32"), before, "thread 1, grow", &cells);
    std::string marked;
    for (size_t i = 0; i < t.off.size(); ++i) {
        const std::string run = t.text.substr(t.off[i], (i + 1 < t.off.size() ? t.off[i + 1] : t.text.size()) - t.off[i]);
        if (t.style[i] == 3) marked += "[" + run + "]";
    }
    check("the tab's first lines", t.text.substr(0, t.text.find("\n\n")),
          "Vector registers xmm0\xE2\x80\x93xmm2 \xC2\xB7 128 bits, f32 \xC2\xB7 4 lanes, floats \xC2\xB7 thread 1, grow\n"
          "t: the lanes' type \xC2\xB7 b: other registers \xC2\xB7 in the accent: changed since the last stop");
    check("what changed", marked.find("0.25") != std::string::npos ? "0.25" : marked, "0.25");
    // (Where each lane is in the text: what a place in it is of.)
    std::string where;
    for (const VecCell& c : cells)
        if (const std::string v = t.text.substr(c.from, c.to - c.from); v == "0.25") where += r.regs[c.reg].name + " lane " + std::to_string(c.lane) + ";";
    check("a lane's place", where, "xmm1 lane 1;");
    check("what did not", marked.find("0.5") == std::string::npos ? "" : marked, "");
    if (failed) return std::printf("%d failed\n", failed), 1;
    std::printf("ok\n");
    return 0;
}
