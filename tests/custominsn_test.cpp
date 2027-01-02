// Custom instructions (custominsn.hpp): described in one format for
// several instruction sets, and for one a project describes itself; what
// is wrong with a description said, by its line; each named in what its
// set's objdump printed (GNU's and LLVM's, as they were); the header made
// for assembly and C; their uses found in programs that clang, lld and
// GCC built with that header (tests/custominsn, by its make.sh).
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>

#include "addrsrc.hpp"
#include "custominsn.hpp"
#include "elf.hpp"
#include "insnuse.hpp"

using namespace blit;

static int failed = 0;
static std::string here;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}
static void has(const char* what, const std::string& all, const std::string& part) {
    if (all.contains(part)) return;
    std::printf("FAIL: %s\n    has no   %s\n    in       %s\n", what, part.c_str(), all.c_str());
    ++failed;
}

static std::string slurp(const std::string& path) {
    std::ifstream f(path);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

constexpr u16 kRiscv = 243, kArm = 40, kOr1k = 92, kMips = 8, kNios2 = 113;

static std::string faults(const InsnBook& b) {
    std::string out;
    for (const InsnFault& f : b.faults()) out += (out.empty() ? "" : "\n") + std::to_string(f.line) + (f.error ? " " : "? ") + f.says;
    return out;
}
static InsnBook book(const std::string& insns, const std::string& more = {}) {
    InsnBook b;
    (void)b.read("{\"instructions\": [\n" + insns + "\n]" + more + "}");
    return b;
}
// One instruction's text, from its word.
static std::string said(const InsnBook& b, u16 machine, u64 word, u32 bits = 32, u64 pc = 0) {
    const CustomInsn* c = b.find(machine, word, bits);
    return c ? c->text(word, pc) : "none";
}

static void described() {
    InsnBook b;
    if (!b.read(slurp(here + "/instructions.json"))) check("the project's file reads", faults(b), "");
    check("nothing is wrong with it", faults(b), "");
    // The words that clang and GCC made of the header.
    check("RISC-V", said(b, kRiscv, 0x02e5052b), "fir.step a0, a0, a4");
    check("another of its own", said(b, kRiscv, 0x0400000b), "picorv32.retirq");
    check("a named value", said(b, kRiscv, 0x0001010b), "picorv32.getq sp, q2");
    check("a scaled constant, a mode", said(b, kRiscv, 0x0205152b), "fir.gain a0, a0, 0, clip");
    check("Arm Thumb, in the same format", said(b, kArm, 0xee400002), "fir.step r0, r0, r2");
    check("OpenRISC", said(b, kOr1k, 0x716ba800), "l.fir r11, r11, r21");
    check("a set's own only", said(b, kArm, 0x02e5052b), "none");
    check("nothing of the set's", said(b, kRiscv, 0x00a50533), "none");
    check("a length of its own", said(b, kRiscv, 0x02e5052b, 16), "none");
    // Bytes, by each set's order.
    u64 word = 0;
    check("little-endian halves, the low first", b.find(kRiscv, true, std::string_view("\x2b\x05\xe5\x02", 4), &word) ? std::to_string(word) : "none", std::to_string(0x02e5052b));
    check("little-endian halves, the high first", b.find(kArm, true, std::string_view("\x40\xee\x02\x00", 4), &word) ? std::to_string(word) : "none", std::to_string(0xee400002));
    check("big-endian", b.find(kOr1k, false, std::string_view("\x71\x6b\xa8\x00", 4), &word) ? std::to_string(word) : "none", std::to_string(0x716ba800));
    check("cut short", b.find(kOr1k, false, std::string_view("\x71\x6b\xa8", 3), &word) ? "found" : "none", "none");
}

static void operands() {
    const InsnBook b = book(R"j({"set": "riscv", "syntax": "lx {rd}, {imm}({rs1})", "encoding": "imm:12 rs1 010 rd 0001011", "operands": {"imm": "signed"}},
        {"set": "riscv", "syntax": "br {rs1}, {to}", "encoding": "to[12] to[10:5] 00000 rs1 011 to[4:1] to[11] 0001011", "operands": {"to": "pc"}},
        {"set": "riscv", "syntax": "acc {rd}, {rs1}", "encoding": "0000000 00000 rs1 100 rd 0001011", "operands": {"rd": "x inout"}},
        {"set": "riscv", "syntax": "acc.zero {rd}", "encoding": "0000000 00000 00000 100 rd 0001011"},
        {"set": "riscv", "syntax": "n {rd}, {n}", "encoding": "00000 n:7 00000 101 rd 0001011", "operands": {"n": "unsigned+1"}},
        {"set": "riscv", "syntax": "c.x {rs1}", "encoding": "100 rs1 1 00000 00"},
        {"set": "riscv", "syntax": "wide {rd}, {imm}", "encoding": "imm:32 00000000000000000000 rd 0111111"})j");
    check("their faults", faults(b), "");
    check("a signed one, in brackets", said(b, kRiscv, 0xffc5250bu), "lx a0, -4(a0)");
    check("a branch, its pieces out of order", said(b, kRiscv, 0xfe053c8bu, 32, 0x100), "br a0, 0xf8");
    check("the narrower of two", said(b, kRiscv, 0x0000450bu) + "; " + said(b, kRiscv, 0x0005c50bu), "acc.zero a0; acc a0, a1");
    check("one more than its bits", said(b, kRiscv, 0x0070550bu), "n a0, 8");
    check("a short one", said(b, kRiscv, 0x8a80, 16) + "; " + said(b, kRiscv, 0x8a80, 32), "c.x a0; none");
    check("a long one", said(b, kRiscv, 0x000004d20000053full, 64), "wide a0, 1234");
}

static void wrong() {
    const auto of = [](const std::string& insns, const std::string& more = {}) { return faults(book(insns, more)); };
    check("too few bits", of(R"j({"set": "riscv", "syntax": "a {rd}", "encoding": "rd 0001011"})j"), "2 a: its encoding has 12 bits: RISC-V's instructions have 64, 48, 32 or 16");
    check("a set there is none of", of(R"j({"set": "vax", "syntax": "a", "encoding": "00000000"})j"), "2 a: no instruction set vax (there are riscv, thumb, openrisc, mips, nios2; another is described under \"sets\")");
    has("an operand that is not in its encoding", of(R"j({"set": "riscv", "syntax": "a {rx}", "encoding": "0000000 rs2 rs1 000 rd 0001011"})j"), "rx");
    has("a width needed", of(R"j({"set": "riscv", "syntax": "a {imm}", "encoding": "imm rs1 000 rd 0001011", "operands": {"imm": "signed"}})j"), "imm needs its width: imm:12, or imm[11:0]");
    has("bits twice", of(R"j({"set": "riscv", "syntax": "a {imm}", "encoding": "imm[11:5] rs2 rs1 000 imm[5:1] 0001011", "operands": {"imm": "signed"}})j"), "imm has the same bits twice");
    has("one left out in the middle", of(R"j({"set": "riscv", "syntax": "a {imm}", "encoding": "imm[11:5] rs2 rs1 000 imm[3:0] 0 0001011", "operands": {"imm": "signed"}})j"), "imm's bits are not all in it: 11 of its 12 from imm[11] to imm[0]");
    has("a kind there is none of", of(R"j({"set": "riscv", "syntax": "a {imm}", "encoding": "imm:12 rs1 000 rd 0001011", "operands": {"imm": "float"}})j"), "imm is \"float\", which is none of: f, x, xc, unsigned, signed, pc");
    has("the length its first bits say", of(R"j({"set": "riscv", "syntax": "a", "encoding": "00000000000000000000000000000001"})j"), "has 16, not 32");
    has("outside the room its set leaves", of(R"j({"set": "riscv", "syntax": "a {rd}", "encoding": "0000000 00000 00000 000 rd 0110011"})j"), "2? a: outside the room RISC-V leaves for custom instructions (custom-0, custom-1, custom-2, custom-3)");
    // Two that a word may be.
    const std::string two = of(R"j({"set": "riscv", "syntax": "a {rd}, {rs1}", "encoding": "0000000 00000 rs1 000 rd 0001011"},
        {"set": "riscv", "syntax": "b {rd}, {rs2}", "encoding": "0000000 rs2 00000 000 rd 0001011"})j");
    has("two that overlap", two, "a");
    has("where", two, "3");
    InsnBook b;
    check("not JSON", b.read("{\n\"instructions\": [,]}") ? "read" : faults(b).substr(0, 2), "2 ");
    has("a set without its machine", of("", R"j(, "sets": [{"id": "toy"}])j"), "the set toy: no \"machine\"");
}

// What an instruction does, for the teaching core (rvcore.hpp).
static void modelled() {
    const auto of = [](const std::string& model, const std::string& operands = "rs2 rs1 000 rd") {
        return book(R"j({"set": "riscv", "syntax": "a", "encoding": "0000000 )j" + operands + R"j( 0001011", "model": )j" + model + "}");
    };
    const auto says = [&](const std::string& model, const std::string& operands = "rs2 rs1 000 rd") {
        const InsnBook b = of(model, operands);
        std::string out = b.insns().size() == 1 ? "" : "left out; ";
        for (const InsnFault& f : b.faults())
            if (f.error) out += f.says;
        if (b.insns().size() == 1 && b.insns()[0].model.there) out += b.insns()[0].model.gives + " in " + std::to_string(b.insns()[0].model.cycles);
        return out;
    };
    check("a value alone", says("\" rs1 + rs2_u \""), "rs1 + rs2_u in 1");
    check("and its cycles", says(R"j({"gives": "rs1 / (rs2 - rs1)", "cycles": 4})j"), "rs1 / (rs2 - rs1) in 4");
    check("one that writes nothing", says(R"j({"cycles": 2})j", "rs2 rs1 000 00000"), " in 2");
    // A wrong one is said, and the instruction is still known.
    check("a name it has not", says("\"rs1 + rs3\""), "a: its model, \"rs1 + rs3\": \"rs3\" is not understood");
    check("rd is not read", says("\"rd + 1\""), "a: its model, \"rd + 1\": \"rd\" is not understood");
    check("nothing for what it writes", says(R"j({"cycles": 2})j"), "a: its model does not say what it writes: \"model\": \"rs1 + rs2\"");
    check("a value for nothing", says("\"rs1\"", "rs2 rs1 000 00000"), "a: its model gives a value, and it writes no register");
    check("no time", says(R"j({"gives": "rs1", "cycles": 0})j"), "a: its model's \"cycles\" are 1 to 1000");
}

// A set of the project's own, of 24-bit instructions in bytes.
static void own_set() {
    const InsnBook b = book(R"j({"set": "toy", "syntax": "mac {d}, {s}", "encoding": "1010 d s 0000 00000001"})j",
                            R"j(, "sets": [{"id": "toy", "title": "Toy", "machine": 4242, "unit": 8, "first": "high", "lengths": [["1-------", 24], ["--------", 8]],
        "registers": {"r": {"names": "a0 a1 a2 a3 a4 a5 a6 a7 b0 b1 b2 b3 b4 b5 b6 b7"}}, "fields": {"d": "r inout", "s": "r"}, "directives": {"24": ".toy {value}"}, "defined": "__toy__"}])j");
    check("a set of the project's own", faults(b), "");
    check("its instruction", said(b, 4242, 0xa1f001, 24), "mac a1, b7");
    u64 word = 0;
    check("in memory", b.find(4242, false, std::string_view("\xa1\xf0\x01", 3), &word) ? "found" : "none", "found");
    const std::string h = insn_header(b);
    has("its header, for its own compilers", h, "#if defined(__toy__)");
    has("its directive", h, ".toy (0xa00001 | (.Lblit_r_\\d << 16) | (.Lblit_r_\\s << 12))");
}

// What each objdump printed for them, and what blit shows.
static void disassembled() {
    InsnBook b;
    (void)b.read(slurp(here + "/instructions.json"));
    const auto run = [&](u16 machine, bool little, u64 base, const std::string& bytes, const std::string& out) {
        std::vector<u64> changed;
        const std::string got = insn_disassembly(b, machine, little, out, [&](u64 at) { return at >= base && at - base < bytes.size() ? std::string_view(bytes).substr(static_cast<size_t>(at - base)) : std::string_view(); }, &changed);
        std::string where;
        for (const u64 a : changed) where += " " + std::to_string(a);
        return got + "|" + where;
    };
    const std::string riscv("\x13\x05\x15\x00\x2b\x05\xe5\x02\x67\x80\x00\x00", 12);
    check("GNU's, RISC-V", run(kRiscv, true, 0x78, riscv, "00000078 <filter>:\n  78:\t00150513          \taddi\ta0,a0,1\n  7c:\t02e5052b          \t.insn\t4, 0x02e5052b\n  80:\t00008067          \tret\n"),
          "00000078 <filter>:\n  78:\t00150513          \taddi\ta0,a0,1\n  7c:\t02e5052b          \tfir.step\ta0, a0, a4\n  80:\t00008067          \tret\n| 124");
    check("LLVM's", run(kRiscv, true, 0x78, riscv, "      7c: 02e5052b     \t<unknown>\n      80: 00008067     \tret\n"), "      7c: 02e5052b     \tfir.step\ta0, a0, a4\n      80: 00008067     \tret\n| 124");
    check("without its bytes", run(kRiscv, true, 0x78, riscv, "  7c:\t.insn\t4, 0x02e5052b\n  80:\tret\n"), "  7c:\tfir.step\ta0, a0, a4\n  80:\tret\n| 124");
    const std::string thumb("\x40\xee\x02\x00\x01\x31", 6);
    check("GNU's, Thumb", run(kArm, true, 0x8018, thumb, "    8018:\tee40 0002 \tcdp\t0, 4, cr0, cr0, cr2, {0}\n    801c:\t3101      \tadds\tr1, #1\n"), "    8018:\tee40 0002 \tfir.step\tr0, r0, r2\n    801c:\t3101      \tadds\tr1, #1\n| 32792");
    check("LLVM's, Thumb", run(kArm, true, 0x8018, thumb, "    8018: ee40 0002    \tcdp\tp0, #0x4, c0, c0, c2, #0x0\n"), "    8018: ee40 0002    \tfir.step\tr0, r0, r2\n| 32792");
    // (One that goes through it in halves.)
    check("in halves", run(kArm, true, 0x8018, thumb, "    8018: ee40         \t<unknown>\n    801a: 0002         \tmovs\tr2, r0\n    801c: 3101         \tadds\tr1, #0x1\n"), "    8018: ee400002  \tfir.step\tr0, r0, r2\n    801c: 3101         \tadds\tr1, #0x1\n| 32792");
    check("OpenRISC", run(kOr1k, false, 0x2038, std::string("\x71\x6b\xa8\x00", 4), "    2038:\t71 6b a8 00 \t*unknown*\n"), "    2038:\t71 6b a8 00 \tl.fir\tr11, r11, r21\n| 8248");
    check("none described, the same", insn_disassembly(InsnBook(), kRiscv, true, "  0:\tret\n", {}), "  0:\tret\n");
}

static void header() {
    InsnBook b;
    (void)b.read(slurp(here + "/instructions.json"));
    const std::string h = insn_header(b);
    check("where it goes", b.header(), "custom_insn.h");
    has("said to be blit's", h, "Written by blit from .blit/instructions.json");
    for (const char* set : {"#if defined(__riscv)", "defined(__thumb__)", "defined(__or1k__)"}) has("each set's part", h, set);
    has("a macro", h, ".macro fir.step rd, rs1, rs2\n    .insn 4, (0x0200002b | (.Lblit_x_\\rd << 7) | (.Lblit_x_\\rs1 << 15) | (.Lblit_x_\\rs2 << 20))\n.endm");
    has("Thumb's directive", h, ".inst.w (0xee400000 | ");
    has("a function", h, "static inline unsigned long fir_step(unsigned long rs1, unsigned long rs2)");
    has("a macro, for a constant", h, "#define fir_gain(rs1, gain, mode)");
    has("its values' names", h, "enum { fir_gain_wrap = 0, fir_gain_clip = 1 };");
    has("a constant's range", h, "fir.gain: gain is 0 to 252");
    has("and its step", h, "fir.gain: gain goes by 4");
    for (const u16 m : {kRiscv, kArm, kOr1k, kMips, kNios2, u16{0}}) {
        InsnBook first;
        if (!first.read(insn_first_text(m)) || first.insns().size() != 1 || !first.faults().empty()) check("one to begin with", std::to_string(m) + ": " + faults(first), "");
    }
}

static void uses() {
    InsnBook b;
    (void)b.read(slurp(here + "/instructions.json"));
    const auto of = [&](const char* name) {
        std::string why;
        const std::shared_ptr<const Elf> elf = Elf::read_file(here + "/" + name, &why);
        if (!elf) return why;
        const AddrSource source(elf);
        const InsnUses u = insn_uses(b, *elf, &source);
        std::string out = u.why + std::to_string(u.count);
        for (const InsnUse& x : u.uses) out += "\n" + x.function + "+" + std::to_string(x.into) + " " + x.path.substr(x.path.rfind('/') + 1) + ":" + std::to_string(x.line) + " " + b.insns()[x.insn].text(x.word, x.addr);
        return out;
    };
    check("RISC-V's", of("riscv.elf"), "51\nirq_entry+0 start_riscv.S:10 picorv32.setq q2, sp\nirq_entry+44 start_riscv.S:19 picorv32.getq sp, q2\nirq_entry+48 start_riscv.S:20 picorv32.retirq\n"
                                "reset+8 start_riscv.S:23 picorv32.maskirq zero, zero\nfilter+28 fw.c:18 fir.step a0, a0, a3");
    check("Thumb's", of("thumb.elf"), "23\nfilter+24 fw.c:18 fir.step r0, r0, r2");
    check("OpenRISC's", of("or1k.elf"), "33\nfilter+28 fw.c:18 l.fir r11, r11, r21");
    // (Asked by address, as a simulation does.)
    std::string why;
    const std::shared_ptr<const Elf> elf = Elf::read_file(here + "/riscv.elf", &why);
    check("its code at an address", elf ? std::to_string(static_cast<u8>(insn_code_at(*elf, 0x10)[0])) + " " + std::to_string(insn_code_at(*elf, 0x9000).size()) : why, "11 0");
}

int main(int argc, char** argv) {
    here = argc > 1 ? argv[1] : "tests/custominsn";
    described();
    operands();
    wrong();
    modelled();
    own_set();
    disassembled();
    header();
    uses();
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("custominsn: all passed\n");
    return failed ? 1 : 0;
}
