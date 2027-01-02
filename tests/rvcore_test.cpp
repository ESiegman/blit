// The teaching core (src/editor/rvcore.hpp): programs assembled and run an
// instruction at a time, held against GCC's words and QEMU's registers
// (tests/rvcore/make.sh); what the steps cost in its pipeline, by each way to
// guess a branch; its state gone back over, changed by hand and reset; the
// project's own instructions by their models; and its page.
#include <algorithm>
#include <cstdio>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "custominsn.hpp"
#include "fsio.hpp"
#include "rvasm.hpp"
#include "rvcore.hpp"
#include "rvinsn.hpp"
#include "rvpage.hpp"
#include "rvtiming.hpp"
#include "strutil.hpp"

using namespace blit;

static int failures = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("%s:\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
}
static void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }
static void has(const std::string& what, const std::string& text, const std::string& part) {
    if (text.find(part) != std::string::npos) return;
    ++failures;
    std::printf("%s: no \"%s\" in\n%s\n", what.c_str(), part.c_str(), text.c_str());
}

static std::string slurp(const std::string& path) {
    std::string out;
    if (!fs_read(path, &out)) check(path + " is there", false);
    return out;
}

static std::string faults(const RvProgram& p) {
    std::string out;
    for (const RvFault& f : p.faults) out += (out.empty() ? "" : "; ") + std::to_string(f.line) + ": " + f.says;
    return out;
}

static RvCore core_of(const std::string& text, std::shared_ptr<const InsnBook> book = nullptr) {
    RvCore c;
    RvProgram p = rv_assemble(text, book.get());
    check("it assembles: " + text.substr(0, 40), faults(p), "");
    c.load(std::move(p), std::move(book));
    return c;
}

// As make.sh writes QEMU's: a step's address, its word, the register it changed.
static std::string trace(const RvCore& c) {
    std::string out;
    for (const RvStep& s : c.steps()) {
        if (s.kind == RvStep::kByHand) continue;
        out += hex_u64(s.pc, 4).substr(2) + " " + hex_u64(s.word, 8).substr(2);
        if (s.wrote && s.now != s.was) out += std::string(" ") + rv_register(s.wrote) + "=" + hex_u64(s.now, 8).substr(2);
        out += "\n";
    }
    return out;
}

// All there is of its state.
static std::string state(const RvCore& c) {
    std::string out = hex_u64(c.pc());
    for (u32 i = 0; i < 32; ++i) out += " " + hex_u64(c.reg(i));
    for (u32 at = 0; at < kRvMemory; at += 4)
        if (const u32 v = c.word(at)) out += " " + hex_u64(at) + ":" + hex_u64(v);
    return out;
}

static void same_lines(const std::string& what, const std::string& got, const std::string& want) {
    const std::vector<std::string_view> g = str_lines(got), w = str_lines(want);
    for (size_t i = 0; i < std::max(g.size(), w.size()); ++i) {
        const std::string a(i < g.size() ? g[i] : "(nothing)"), b(i < w.size() ? w[i] : "(nothing)");
        if (a != b) return check(what + ", line " + std::to_string(i + 1), a, b);
    }
}

static RvTiming timed(const RvCore& c, RvPredict p) { return rv_time(std::span(c.steps()).first(c.at()), p); }

// ---------------------------------------------------------------- what a program does

static void against_qemu(const std::string& here) {
    for (const std::string name : {"sum", "ops"}) {
        RvCore c = core_of(slurp(here + "/" + name + ".s"));
        c.run();
        same_lines(name + "'s steps are QEMU's", trace(c), slurp(here + "/" + name + ".trace"));
        check(name + " ends", c.stop() == RvCore::kEnded);
    }
    RvCore c = core_of(slurp(here + "/sum.s"));
    c.run();
    u32 total = 0;
    check("its total has a name", c.program().find("total", &total));
    check("the sum is stored", std::to_string(c.word(total)), "19");
    check("it says how it ended", c.why(), "The program has returned: a0 is 19");
    size_t branches = 0, loads = 0, stores = 0, calls = 0;
    for (const RvStep& s : c.steps()) branches += s.kind == RvStep::kBranch, loads += s.kind == RvStep::kLoad, stores += s.kind == RvStep::kStore, calls += s.kind == RvStep::kJump && s.wrote == 1;
    check("the program has each kind", std::to_string(branches) + " " + std::to_string(loads) + " " + std::to_string(stores) + " " + std::to_string(calls), "7 5 2 1");
    // The same each time.
    RvCore again = core_of(slurp(here + "/sum.s"));
    again.run();
    check("another run is the same", trace(again) == trace(c) && state(again) == state(c));
}

static void example() {
    RvCore c = core_of(kRvExample);
    c.run();
    check("the example finds the largest", c.why(), "The program has returned: a0 is 41");
}

static void halts() {
    const auto why = [](const std::string& program) {
        RvCore c = core_of(program);
        c.run();
        check("it has halted: " + program, c.stop() == RvCore::kHalted);
        check("and steps no further", !c.step());
        return c.why() + " (" + std::to_string(c.at()) + " steps, pc " + hex_u64(c.pc()) + ")";
    };
    const std::string one = "addi a0, zero, 1\n";
    check("M's", why(one + "mul a0, a0, a0\n"), "Not RV32I: 0x02a50533 is the M extension's (multiply, divide) (1 steps, pc 0x1004)");
    check("zeros", why(one + ".word 0\n"), "Not RV32I: 0x00000000 is a word of zeros, which is no instruction of any RISC-V (1 steps, pc 0x1004)");
    check("C's", why(".word 0x4501\n"), "Not RV32I: 0x00004501 is a 16-bit instruction (the C extension's) (0 steps, pc 0x1000)");
    check("a control register's", why(".word 0xf1402573\n"), "Not RV32I: 0xf1402573 is the Zicsr extension's (control registers) (0 steps, pc 0x1000)");
    has("an atomic", why(".word 0x1005252f\n"), "the A extension's");
    has("RV64's", why(".word 0x0015051b\n"), "RV64I's");
    has("fence.i", why(".word 0x0000100f\n"), "Zifencei");
    has("a custom one with no model", why(".word 0x0200050b\n"), "no model of the project's has it");
    has("a shift that RV32I has not", why(".word 0x02051513\n"), "an extension's");
    has("past the end", why(one), "There is no instruction at 0x1004");
    has("a load from nowhere", why("lui a0, 0x80000\nlw a1, 0(a0)\n"), "load 4 bytes at 0x80000000: the memory ends at 0x10000 (1 steps, pc 0x1004)");
    has("one that is not aligned", why("li a0, 0x4001\nlh a1, 0(a0)\n"), "load 2 bytes at 0x4001: this core does only aligned ones");
    has("a store over the program", why("la a0, .\nsb a0, 0(a0)\n"), "store 1 byte at 0x1000: the program's own instructions are there");
    RvCore c = core_of("li a7, 93\necall\n");
    c.run();
    check("ecall", c.why(), "ecall: the program asks its environment (a7 is 93, a0 is 0), and this core has none");
    c = core_of("x: j x\n");
    c.run();
    check("stays where it is", c.why(), "The program stays here: it jumps to itself");
    // One that never ends is stopped, with its steps kept.
    c = core_of("x: addi a0, a0, 1\n j x\n");
    c.run();
    check("no end", std::to_string(c.at()) + " " + std::to_string(c.reg(10)), std::to_string(kRvMostSteps) + " " + std::to_string(kRvMostSteps / 2));
    has("and said", c.why(), "100000 steps are kept");
    c.reset();
    u32 to = kRvText + 4;
    c.run(&to);
    check("run to a line", std::to_string(c.at()) + " " + hex_u64(c.pc()), "1 0x1004");
    c.run(&to);
    check("and on, to it again", std::to_string(c.at()) + " " + hex_u64(c.pc()), "3 0x1004");
}

// ---------------------------------------------------------------- what the steps cost

static void predictors(const std::string& here) {
    RvCore c = core_of(slurp(here + "/sum.s"));
    c.run();
    const std::string did = trace(c), is = state(c);
    std::string got;
    for (const RvPredict p : kRvPredicts) {
        const RvTiming t = timed(c, p);
        check("the cycles add up", t.cycles == t.steps + 4 + t.data + t.control + t.busy);
        check("every instruction is in it", t.steps == c.steps().size());
        got += std::to_string(t.cycles) + "=" + std::to_string(t.steps) + "+4+" + std::to_string(t.data) + "+" + std::to_string(t.control) + " " + std::to_string(t.wrong) + "/" + std::to_string(t.branches) + "; ";
        check("and what it did is the same", trace(c) == did && state(c) == is);
    }
    // Worked out by hand. 37 instructions. 3 waits for a value: bltz, for the
    // load before it. Jumps: the call and 3 back to the loop cost 1 each, the
    // first return 2 (nothing comes after the last one): 6. Branches: beqz
    // not taken 3 times, then taken; bltz not, taken, not. Each waited for or
    // guessed wrong costs 2; beqz guessed taken rightly 1; bltz too, but in
    // the cycle it waits for the load anyway.
    check("each way to guess", got,
          "64=37+4+3+20 0/7; "    // none: 6 + 7 x 2
          "54=37+4+3+10 2/7; "    // not taken: 6 + 2 x 2
          "61=37+4+3+17 5/7; "    // taken: 6 + 5 x 2 + 1
          "54=37+4+3+10 2/7; "    // back: both go forward
          "56=37+4+3+12 3/7; "    // the last time: bltz wrong twice
          "54=37+4+3+10 2/7; ");  // a counter
    // A loop's branch, taken 9 times and then not.
    RvCore loop = core_of("li a0, 10\nx: addi a0, a0, -1\nbnez a0, x\nebreak\n");
    loop.run();
    got.clear();
    for (const RvPredict p : kRvPredicts) got += std::to_string(timed(loop, p).wrong) + " " + std::to_string(timed(loop, p).control) + "; ";
    check("a loop", got, "0 18; 9 18; 1 9; 1 9; 2 10; 2 10; ");
    // Taken, not, taken, not: both are wrong each time.
    RvCore flips = core_of("li a0, 9\nx: andi a1, a0, 1\nbnez a1, y\ny: addi a0, a0, -1\nbgez a0, x\nebreak\n");
    flips.run();
    const auto wrong_at = [&](RvPredict p, u32 pc) {
        const RvTiming t = timed(flips, p);
        u32 n = 0;
        for (size_t i = 0; i < t.slots.size(); ++i) n += flips.steps()[i].pc == pc && t.slots[i].wrong;
        return n;
    };
    check("one that alternates", std::to_string(wrong_at(RvPredict::kOneBit, 0x1008)) + " " + std::to_string(wrong_at(RvPredict::kTwoBit, 0x1008)), "10 10");
}

static std::string first_lines(const std::string& text, u32 n) {
    size_t to = 0;
    for (; n && to < text.size(); --n) to = std::min(text.find('\n', to), text.size() - 1) + 1;
    return text.substr(0, to);
}

// The steps' rows of the page: each one's stages, by cycle.
static std::string chart(const RvCore& c, RvPredict p) {
    RvView v;
    v.predict = p, v.wide = false;
    const RvPage page = rv_page(c, timed(c, p), v);
    std::string out;
    for (const RvPage::Spot& s : page.spots) {
        if (s.of != RvPage::Spot::kStep || s.from) continue;
        const std::string line(str_lines(page.text)[s.line]);
        out += std::string(str_trim(line.substr(0, 30))) + " |" + line.substr(30) + "\n";
    }
    return out;
}

static void hazards() {
    RvCore c = core_of("la a0, n\nlw a1, 0(a0)\nadd a2, a1, a1\nadd a3, a1, a2\nadd a4, a1, a1\nbeqz a0, x\nnop\nx: ebreak\n.data\nn: .word 5\n");
    c.run();
    check("a load's value waited for, the rest forwarded", chart(c, RvPredict::kTaken),
          "1 auipc a0, 0x3 |FDEMW\n"
          "2 mv a0, a0 | FDEMW\n"
          "3 lw a1, 0(a0) |  FDEMW\n"
          "4 add a2, a1, a1 |   FDdEMW\n"
          "5 add a3, a1, a2 |    FfDEMW\n"
          "6 add a4, a1, a1 |      FDEMW\n"
          "7 beq a0, zero, x |       FDEMW\n"
          "8 nop |        \xC3\x97\xC3\x97" "FDEMW\n");
    const RvTiming t = timed(c, RvPredict::kTaken);
    const auto need = [&](size_t i, size_t k) {
        const RvNeed& n = t.slots[i].needs[k];
        return std::string(rv_register(n.reg)) + " step " + std::to_string(n.step + 1) + " from " + std::to_string(n.from) + " waits " + std::to_string(n.waited);
    };
    check("what the load waits for", need(2, 0), "a0 step 2 from 1 waits 0");
    check("the next", need(3, 0) + ", " + need(3, 1), "a1 step 3 from 2 waits 1, a1 step 3 from 2 waits 1");
    check("the one after", need(4, 0) + ", " + need(4, 1), "a1 step 3 from 0 waits 0, a2 step 4 from 1 waits 0");
    check("from the registers", need(5, 0), "a1 step 3 from 0 waits 0");
    check("whose stalls they are", std::to_string(t.data) + " " + std::to_string(t.control), "1 2");
    // A change by hand is no instruction: it takes no cycle, and nothing waits for it.
    std::string why;
    c.seek(3);
    check("set", c.set("a1 = 9", &why));
    c.run();
    check("used", std::to_string(c.reg(12)), "18");
    check("no wait for it", std::to_string(timed(c, RvPredict::kTaken).data), "0");
}

// ---------------------------------------------------------------- back, by hand, reset

static void history(const std::string& here) {
    RvCore c = core_of(slurp(here + "/sum.s"));
    const std::string first = state(c);
    std::vector<std::string> states = {first};
    while (c.step()) states.push_back(state(c));
    const size_t all = c.at();
    bool same = true;
    for (size_t i = all; i-- > 0;) same = same && c.back() && state(c) == states[i];
    check("back, step by step", same && !c.back());
    for (size_t i = 1; i <= all; ++i) same = same && c.step() && state(c) == states[i];
    check("and on again", same && c.steps().size() == all);
    c.seek(5);
    check("to a step", state(c) == states[5] && c.steps().size() == all);

    std::string why;
    check("a register", c.set("t3 = -2", &why) && c.reg(28) == 0xfffffffe);
    check("the steps gone back over are given up", std::to_string(c.steps().size()), "6");
    check("a word, by its name", c.set(" count = 2", &why) && c.set("0x4000 = list + 1", &why) && c.word(0x4000) == 0x4001);
    check("where it goes on", c.set("pc = sum", &why) && c.pc() == 0x1034);
    for (int i = 0; i < 4; ++i) (void)c.back();
    check("taken back as steps are", state(c) == states[5]);
    const auto refused = [&](const char* typed) {
        const std::string was = state(c);
        const size_t n = c.steps().size();
        why.clear();
        check(std::string("refused: ") + typed, !c.set(typed, &why) && state(c) == was && c.steps().size() == n);
        return why;
    };
    check("x0", refused("zero = 1"), "x0 is always 0");
    check("no =", refused("a0"), "what to set, and its value: a0 = 5, 0x4000 = 7 or pc = main");
    check("no value", refused("a0 = nowhere"), "there is no label or name \"nowhere\"");
    check("too large", refused("a0 = 0x100000000"), "0x100000000 has more than 32 bits");
    check("no word's", refused("0x4001 = 1"), "0x4001 is not a word's address: a multiple of 4");
    check("past the end", refused("0x10000 = 1"), "the memory ends at 0x10000");
    check("no such thing", refused("q7 = 1"), "\"q7\" is no register, address or label");
    check("pc out of the program", refused("pc = 0x4000"), "the program has no instruction at 0x4000");

    // An instruction put in by hand, that this core has not: it halts, and goes on once it is put right.
    c.reset();
    check("the program changed in memory", c.set("main = 0x02a50533", &why));
    c.run();
    check("halts at it", c.stop() == RvCore::kHalted && c.pc() == 0x1000);
    check("put right", c.set("main = 0xff010113", &why) && c.stop() == RvCore::kGoing);
    c.run();
    check("and it runs", c.stop() == RvCore::kEnded);

    c.reset();
    check("reset is as it was loaded", state(c) == first && c.steps().empty() && !c.at() && c.stop() == RvCore::kGoing);
    c.run();
    check("and runs the same again", state(c) == states[all] && c.steps().size() == all);
}

// ---------------------------------------------------------------- the project's own

static void models() {
    auto book = std::make_shared<InsnBook>();
    (void)book->read(R"json({"instructions": [
      {"set": "riscv", "syntax": "fir.step {rd}, {rs1}, {rs2}", "encoding": "0000001 rs2 rs1 000 rd 0001011", "model": {"gives": "(rs1 * rs2) >> 8", "cycles": 3}},
      {"set": "riscv", "syntax": "mac {rd}, {imm}({rs1})", "encoding": "imm[11:0] rs1 010 rd 0001011", "operands": {"rd": "x inout", "imm": "signed"}, "model": "rd + rs1 * imm"},
      {"set": "riscv", "syntax": "mul {rd}, {rs1}, {rs2}", "encoding": "0000001 rs2 rs1 000 rd 0110011", "model": "rs1 * rs2"},
      {"set": "riscv", "syntax": "divu {rd}, {rs1}, {rs2}", "encoding": "0000001 rs2 rs1 101 rd 0110011", "model": "rs1_u / rs2_u"},
      {"set": "riscv", "syntax": "hint {n}", "encoding": "n:12 00000 011 00000 0001011", "model": {"cycles": 5}},
      {"set": "riscv", "syntax": "told {rd}", "encoding": "000000000000 00000 100 rd 0001011"}]})json");
    std::string bad;
    for (const InsnFault& f : book->faults())
        if (f.error) bad += f.says + "; ";
    check("the models read", bad, "");
    RvCore c = core_of("li a0, -512\nli a1, 3\nfir.step a2, a0, a1\nadd a3, a2, a2\nmac a3, -2(a1)\nmac a3, 4, a1\nmul a4, a0, a1\ndivu a5, a0, a1\nhint 7\nebreak\n", book);
    c.run();
    const auto i = [&](u32 n) { return std::to_string(static_cast<i32>(c.reg(n))); };
    check("signed", i(12), "-6");
    check("with what it was, as its syntax or its header's macro has it", i(13), "-6");
    check("one of another extension's", i(14), "-1536");
    check("unsigned", std::to_string(c.reg(15)), "1431655594");
    check("ended", c.why(), "ebreak: the program stops here");
    const RvTiming t = timed(c, RvPredict::kTwoBit);
    check("its cycles", std::to_string(t.busy), "6");
    check("its result waited for until it has it", first_lines(chart(c, RvPredict::kTwoBit), 5),
          "1 li a0, -512 |FDEMW\n"
          "2 li a1, 3 | FDEMW\n"
          "3 fir.step a2, a0, a1 |  FDEeeMW\n"
          "4 add a3, a2, a2 |   FDddEMW\n"
          "5 mac a3, -2(a1) |    FffDEMW\n");
    const auto halts = [&](const std::string& program) {
        RvCore h = core_of(program, book);
        h.run();
        check("halted: " + program, h.stop() == RvCore::kHalted);
        return h.why();
    };
    check("no model", halts("told a0\n"), "told at 0x1000 has no \"model\" that works in .blit/instructions.json: what it does is not known");
    check("one that cannot be worked out", halts("divu a0, a0, zero\n"), "divu's model, \"rs1_u / rs2_u\": division by zero");
    check("its operands", faults(rv_assemble("fir.step a0, a1\nmac a0, 5000(a1)\nhint -1\n", book.get())),
          "1: it is written fir.step {rd}, {rs1}, {rs2}; 2: 5000 does not fit imm; 3: -1 does not fit n");
}

// ---------------------------------------------------------------- the assembler

static void assembler() {
    const auto wrong = [](const std::string& text) { return faults(rv_assemble(text)); };
    check("each at its line", wrong("addi a0, a0, 2048\n\nfrob a1\nadd a0, a1\nadd q1, a1, a2\nlw a0, 4(a9)\n"),
          "1: addi takes -2048 to 2047, not 2048; 3: RV32I has no instruction \"frob\", and no model in the project's .blit/instructions.json has that name; "
          "4: add is written add rd, rs1, rs2; 5: \"q1\" is no register of RV32I (x0 to x31, or a0, t1, sp...); 6: \"a9\" is no register of RV32I (x0 to x31, or a0, t1, sp...)");
    check("no such label", wrong("j nowhere\n"), "1: there is no label or name \"nowhere\"");
    check("twice", wrong("x: nop\nx: nop\n"), "2: the label x is there twice");
    check("too far", wrong("beq a0, a1, x\n.space 8000\nx: nop\n"), "1: beq reaches 4096 bytes either way: this is 8004 away");
    check("no room", wrong("nop\n.data\n.space 1000000000000\n.space 4\n"), "3: the data take more than the 36864 bytes this core has for them");
    check("nothing", wrong("# only words\n"), "1: there are no instructions here");
    check("a directive", wrong("nop\n.macro x\n"), "2: the directive .macro is not one this assembler knows");
    has("another processor's", wrong("movl %eax, %ebx\n"), "1: RV32I has no instruction \"movl\", and");
    const RvProgram p = rv_assemble("/* over\n lines */ .data\na: .byte '#', ';', '\\n', -1 # said\nb: .half 1, 0xffff; c: .ascii \"x;#\\\"\"\n len = . - c\n.text\n li a0, len\n li a1, c\n lui a2, %hi(c)\n1: bnez a0, 1b\n");
    check("it assembles", faults(p), "");
    check("its data", p.data, std::string("#;\n\xff\x01\x00\xff\xff" "x;#\"", 12));
    RvCore c;
    c.load(p, nullptr);
    // (A name made from addresses takes li two instructions: it may move.)
    for (int n = 0; n < 4; ++n) (void)c.step();
    check("its values", hex_u64(c.reg(10)) + " " + hex_u64(c.reg(11)), "0x4 0x4008");
    check("the lines its words are of", std::to_string(p.lines.size()) + " " + std::to_string(p.lines[0]) + " " + std::to_string(p.lines[2]) + " " + std::to_string(p.lines[4]), "6 7 8 9");
}

// ---------------------------------------------------------------- the page

static void page(const std::string& here) {
    RvCore c = core_of(slurp(here + "/sum.s"));
    RvView v;
    v.name = "sum.s", v.predict = RvPredict::kNotTaken;
    const auto shown = [&] { return rv_page(c, timed(c, v.predict), v); };
    RvPage p = shown();
    const size_t tall = str_lines(p.text).size();
    has("the model is named", p.text, "sum.s  on the RV32I teaching core, model 1");
    has("where it is", p.text, "\xE2\x96\xB6 main       0x1000  ff010113  addi sp, sp, -16");
    bool same = true;
    while (c.step()) same = same && str_lines(shown().text).size() == tall;
    check("as tall at every step", same);
    // Two columns, a gap between them, whatever a row of the left one says.
    std::string close;
    for (const char* f : {"/sum.s", "/ops.s"}) {
        RvCore w = core_of(slurp(here + f));
        v.wide = true;
        while (w.step() && close.empty())
            for (const RvPredict g : kRvPredicts) {
                v.predict = g;
                const std::string text = rv_page(w, timed(w, g), v).text;
                const auto rows = str_lines(text);
                for (size_t n = 6; n + 2 < rows.size() && close.empty(); ++n) {
                    u32 cell = 0;
                    for (const char ch : rows[n]) {
                        if ((static_cast<unsigned char>(ch) & 0xC0) == 0x80) continue;
                        if ((cell == 60 || cell == 61) && ch != ' ') close = std::string(rows[n]);
                        ++cell;
                    }
                }
            }
    }
    check("the columns are apart", close, "");
    v.predict = RvPredict::kNotTaken;
    c.seek(7);
    c.step(), c.step(), c.step();
    p = shown();
    has("a load", p.text, "loaded 4 bytes at 0x4000: 0x7");
    has("what it changed", p.text, "t2: 0x0 is now 0x7");
    has("what it needed", p.text, "a0 from step 4, in the registers by now");
    (void)c.step();
    p = shown();
    has("a wait", p.text, "t2 from step 10's memory stage, forwarded: waits 1 cycle");
    has("a guess", p.text, "guessed not taken, rightly");
    has("its word's fields", p.text, "opcode [6:0]");
    c.seek(c.steps().size());
    // Each place of it, by what is there.
    p = shown();
    const std::vector<std::string_view> lines = str_lines(p.text);
    const auto find = [&](RvPage::Spot::Of of, u32 value) {
        for (const RvPage::Spot& s : p.spots)
            if (s.of == of && s.value == value && p.at(s.line, s.from) == &s) return std::string(lines[s.line].substr(s.from, s.to - s.from));
        return std::string("none");
    };
    check("a register", find(RvPage::Spot::kRegister, 10), "x10 ");
    check("a word", find(RvPage::Spot::kWord, 0x4010), "00000013");
    check("nothing between", !p.at(0, 0));
    // Halted: said in the heading, in the ink of a fault.
    c = core_of("nop\n.word 0xffffffff\n");
    c.run();
    p = shown();
    has("halted", p.text, "Halted: Not RV32I: 0xffffffff");
    const size_t at = p.text.find("Halted");
    u8 ink = 0;
    for (size_t i = 0; i < p.off.size() && p.off[i] <= at; ++i) ink = p.style[i];
    check("as a fault", ink == RvPage::kBad);
    // The memory shown goes where the program does.
    c = core_of("li a0, 0x5000\naddi sp, sp, -16\nsw a0, 0(a0)\nsw a0, 12(sp)\nebreak\n");
    for (int n = 0; n < 3; ++n) (void)c.step();
    check("it follows a store", hex_u64(rv_memory_follow(c, kRvData)), "0x5000");
    (void)c.step();
    check("but not to the stack, which has a pane", hex_u64(rv_memory_follow(c, 0x5000)), "0x5000");
    p = rv_faults_page(rv_assemble("nop\nbad one\n"), "x.s");
    has("what is wrong", p.text, "line 2  RV32I has no instruction \"bad\"");
    check("its line", p.at(3, 5) && p.at(3, 5)->value == 2);
}

int main(int argc, char** argv) {
    const std::string here = argc > 1 ? argv[1] : "tests/rvcore";
    against_qemu(here);
    example();
    halts();
    predictors(here);
    hazards();
    history(here);
    models();
    assembler();
    page(here);
    if (!failures) std::printf("rvcore: ok\n");
    return failures ? 1 : 0;
}
