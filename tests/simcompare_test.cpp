// A simulator and a board compared (simcompare.hpp), with neither: the
// configuration, a record written and read, what differs and what is left
// out, the tab's text; and what a gdb server says of its registers (gdbtarget.hpp).
#include <algorithm>
#include <cstdio>
#include <map>
#include <string>

#include "gdbtarget.hpp"
#include "simcompare.hpp"
#include "strutil.hpp"
#include "svd.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n--- expected\n%s\n--- got\n%s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : "|") + x;
    return s;
}

static const char* const kSvd = R"(<device><name>T</name><size>32</size><access>read-write</access><peripherals>
<peripheral><name>TIM2</name><baseAddress>0x40000000</baseAddress><registers>
 <register><name>CR1</name><addressOffset>0</addressOffset><fields>
  <field><name>CEN</name><bitOffset>0</bitOffset><bitWidth>1</bitWidth></field>
  <field><name>DIR</name><bitOffset>4</bitOffset><bitWidth>1</bitWidth><enumeratedValues>
   <enumeratedValue><name>Up</name><value>0</value></enumeratedValue><enumeratedValue><name>Down</name><value>1</value></enumeratedValue></enumeratedValues></field>
  <field><name>CKD</name><bitOffset>8</bitOffset><bitWidth>8</bitWidth></field></fields></register>
 <register><name>CNT</name><addressOffset>0x24</addressOffset></register></registers></peripheral>
<peripheral><name>RNG</name><baseAddress>0x50000000</baseAddress><registers>
 <register><name>CR</name><addressOffset>0</addressOffset></register><register><name>DR</name><addressOffset>4</addressOffset></register></registers></peripheral>
</peripherals></device>)";

static void config() {
    CompareConfig c;
    std::string why;
    check("a configuration", compare_config_read(R"({ "simulator": "qemu:mps2-an385", "points": ["main", "UART0_Handler x3"], "leave_out": "TIM2.CNT", "within_ms": 500 })", &c, &why) ? "" : why, "");
    check("its sides", c.simulator + ", " + c.board, "qemu:mps2-an385, probe");
    check("its lists", joined(c.points) + ", " + joined(c.leave_out), "main|UART0_Handler x3, TIM2.CNT");
    c.leave_out = {"a", "b", "c", "d", "e \"f\""}, c.svd = "chip.svd", c.registers = {"core"}, c.reset = "-", c.board_name = "fw", c.program = "fw.elf", c.devicetree = {"b.dts", "o.overlay"};
    CompareConfig again;
    check("written and read", compare_config_read(compare_config_text(c), &again, &why) ? "" : why, "");
    check("the same again", compare_config_text(again), compare_config_text(c));
    check("a new one", compare_config_text({}), "{\n  \"board\": \"probe\",\n  \"points\": [],\n  \"registers\": [],\n  \"leave_out\": [],\n  \"within_ms\": 10000\n}\n");
    for (const auto& [text, want] : std::map<std::string, std::string>{{"{ \"point\": 1 }", "\"point\" is not known: simulator, board, board_config, reset, points, registers, leave_out, devicetree, program, svd and within_ms are"},
                                                                      {"[]", "not an object, { \"points\": [...] }"},
                                                                      {"{ \"points\": [1] }", "\"points\" is a list of texts"},
                                                                      {"{ \"board\": 1 }", "\"board\" is a text"},
                                                                      {"{ \"within_ms\": 0 }", "\"within_ms\" is a number of milliseconds"}}) {
        why.clear();
        (void)compare_config_read(text, &c, &why);
        check(text, why, want);
    }
    for (const auto& [text, name, times] : {std::tuple{"UART0_Handler x3", "UART0_Handler", 3u}, {"main", "main", 1u}, {" app.c:42 x2 ", "app.c:42", 2u}, {"a x", "a x", 1u}, {"x3", "x3", 1u}, {"f x0", "f", 1u}}) {
        const ComparePointSaid p = compare_point_said(text);
        check(text, p.name + " " + std::to_string(p.times), std::string(name) + " " + std::to_string(times));
    }
    const std::vector<std::string> some = {"UART0", "TIM*.CR1", "core"};
    check("registers wanted", std::string(compare_wanted(some, "UART0", "DR") ? "1" : "0") + (compare_wanted(some, "TIM2", "CR1") ? "1" : "0") + (compare_wanted(some, "TIM2", "CNT") ? "1" : "0") + (compare_wanted({}, "TIM2", "CNT") ? "1" : "0"), "1101");
}

static CompareValue core(const char* n, u64 v) { return {CompareValue::kCore, n, 32, true, v, 0}; }
static CompareValue reg(const char* n, u64 v, u64 moving = 0) { return {CompareValue::kRegister, n, 32, true, v, moving}; }
static CompareValue irq(const char* n, u64 v) { return {CompareValue::kInterrupt, n, 64, true, v, 0}; }

// The simulator's, and the board's.
static CompareRecord simulator() {
    CompareRecord r{"QEMU 11 (board)", "QEMU", "app.elf 1234", "2026-01-02 03:04:05", {"a note"}, {}, {}};
    r.stops.push_back({"main", 1, 0x100, "app.c:10", true, {core("r3", 1), core("pc", 0x100), irq("UART0", compare_interrupt(true, false, false, 3)), reg("TIM2.CR1", 0x111), reg("TIM2.CNT", 5), reg("RNG.CR", 0), reg("RNG.DR", 0)}});
    r.stops.push_back({"tick", 1, 0x200, "app.c:20", true, {core("r3", 1), core("pc", 0x200), reg("TIM2.CR1", 0x101), reg("TIM2.CNT", 9), reg("RNG.CR", 0), reg("RNG.DR", 0)}});
    r.missed.push_back({"tick", 2, "the program ended"});
    return r;
}
static CompareRecord board() {
    CompareRecord r{"the board (chip, OpenOCD)", "the board", "app.elf 1234", "2026-01-02 03:04:06", {}, {}, {}};
    r.stops.push_back({"main", 1, 0x100, "app.c:10", true, {core("r3", 2), core("pc", 0x100), irq("DMA1", compare_interrupt(true, true, false, 0)), irq("UART0", compare_interrupt(true, true, false, 3)), reg("TIM2.CR1", 0x201), reg("TIM2.CNT", 7), reg("RNG.CR", 4), reg("RNG.DR", 77)}});
    r.stops.push_back({"tick", 1, 0x200, "app.c:20", true, {core("r3", 2), core("pc", 0x200), reg("TIM2.CR1", 0x101), reg("TIM2.CNT", 11, 3), reg("RNG.CR", 4), reg("RNG.DR", 78)}});
    r.stops.push_back({"tick", 2, 0x200, "app.c:20", true, {core("r3", 2)}});
    return r;
}

static std::string text_of(const CompareResult& r, CompareView view = {}) {
    ChipText t;
    compare_text(&t, r, view);
    std::string rows;
    for (const auto& [p, k] : t.rows) rows += std::to_string(p) + "," + std::to_string(k) + " ";
    check("a row a line", std::to_string(t.rows.size()), std::to_string(static_cast<size_t>(std::ranges::count(t.text, '\n'))));
    return t.text;
}

static void records(const Svd& svd) {
    const CompareRecord a = simulator(), b = board();
    CompareRecord again;
    std::string why;
    for (const CompareRecord* r : {&a, &b}) {
        check("a record read", compare_record_read(compare_record_text(*r), &again, &why) ? "" : why, "");
        check("the same record", again == *r ? "yes" : compare_record_text(again), "yes");
    }
    (void)compare_record_read("hello", &again, &why);
    check("no record", why, "not a record of a comparison");
    (void)compare_record_read("blit compare record 1\nwhat\t1\t2\t3\n", &again, &why);
    check("a line that is none", why, "line 2 is not one of a record's");

    check("a record with itself", text_of(compare_records(a, a, {}, &svd)),
          R"(QEMU 11 (board) and QEMU 11 (board)
app.elf 1234
The same at all 2 points
Neither came to 1 other point
7 values compared
QEMU: a note
QEMU: a note

main  app.c:10  the same

tick  app.c:20  the same

tick (arrival 2)  neither came here
    the program ended
)");
    check("the two", text_of(compare_records(a, b, {}, &svd)),
          R"(QEMU 11 (board) and the board (chip, OpenOCD)
app.elf 1234
They differ at 3 of 3 points
8 values compared, 1 moved while the program stood still
QEMU: a note

RNG reads as zero in QEMU at every point (2 registers): is it there?

main  app.c:10  5 differ
                     QEMU            the board
    core.r3          0x00000001      0x00000002
    interrupt.UART0  on, priority 3  on, priority 3, pending
    interrupt.DMA1   off             on, priority 0, pending
    TIM2.CR1         0x00000111      0x00000201               CKD 1 / 2, DIR Down / Up
    TIM2.CNT         0x00000005      0x00000007

tick  app.c:20  1 differs
    1 as at the point before

tick (arrival 2)  app.c:20  QEMU did not come here
    the program ended
)");
    check("every difference", text_of(compare_records(a, b, {}, &svd), {.whole = true}),
          R"(QEMU 11 (board) and the board (chip, OpenOCD)
app.elf 1234
They differ at 3 of 3 points
8 values compared, 1 moved while the program stood still
QEMU: a note

RNG reads as zero in QEMU at every point (2 registers): is it there?

main  app.c:10  5 differ
                     QEMU            the board
    core.r3          0x00000001      0x00000002
    interrupt.UART0  on, priority 3  on, priority 3, pending
    interrupt.DMA1   off             on, priority 0, pending
    TIM2.CR1         0x00000111      0x00000201               CKD 1 / 2, DIR Down / Up
    TIM2.CNT         0x00000005      0x00000007
    RNG.CR           0x00000000      0x00000004
    RNG.DR           0x00000000      0x0000004d

tick  app.c:20  1 differs
                     QEMU            the board
    core.r3          0x00000001      0x00000002
    RNG.CR           0x00000000      0x00000004
    RNG.DR           0x00000000      0x0000004e

tick (arrival 2)  app.c:20  QEMU did not come here
    the program ended
)");
    const std::vector<std::string> leave = {"RNG.*", "core.r3 at main", "TIM2.CNT", "TIM2.CR1.CKD", "interrupt.*.pending"};
    check("some left out", text_of(compare_records(a, b, leave, &svd)),
          R"(QEMU 11 (board) and the board (chip, OpenOCD)
app.elf 1234
They differ at 3 of 3 points
5 values compared, 1 moved while the program stood still, 7 are left out
QEMU: a note

main  app.c:10  2 differ
                    QEMU        the board
    interrupt.DMA1  off         on, priority 0, pending
    TIM2.CR1        0x00000111  0x00000201               DIR Down / Up

tick  app.c:20  1 differs
    1 as at the point before

tick (arrival 2)  app.c:20  QEMU did not come here
    the program ended
)");
    check("and shown", text_of(compare_records(a, b, leave, &svd), {.left = true}),
          R"(QEMU 11 (board) and the board (chip, OpenOCD)
app.elf 1234
They differ at 3 of 3 points
5 values compared, 1 moved while the program stood still, 7 are left out
QEMU: a note

main  app.c:10  2 differ
                     QEMU            the board
    core.r3          0x00000001      0x00000002               left out
    interrupt.UART0  on, priority 3  on, priority 3, pending  left out
    interrupt.DMA1   off             on, priority 0, pending
    TIM2.CR1         0x00000111      0x00000201               DIR Down / Up
    TIM2.CNT         0x00000005      0x00000007               left out
    RNG.CR           0x00000000      0x00000004               left out
    RNG.DR           0x00000000      0x0000004d               left out

tick  app.c:20  1 differs
                     QEMU            the board
    RNG.CR           0x00000000      0x00000004               left out
    RNG.DR           0x00000000      0x0000004e               left out
    1 as at the point before

tick (arrival 2)  app.c:20  QEMU did not come here
    the program ended
)");
}

static void left_out(const Svd& svd) {
    const auto mask = [&](const std::vector<std::string>& out, const CompareValue& v, const char* at) { return hex_u64(compare_left_out(out, v, at, &svd)); };
    check("a register", mask({"TIM2.CNT"}, reg("TIM2.CNT", 0), "main"), "0xffffffffffffffff");
    check("another", mask({"TIM2.CNT"}, reg("TIM2.CR1", 0), "main"), "0x0");
    check("a field", mask({"TIM2.CR1.DIR", "TIM2.CR1.CEN"}, reg("TIM2.CR1", 0), "main"), "0x11");
    check("at a point", mask({"TIM2.CR1.DIR at main"}, reg("TIM2.CR1", 0), "main") + mask({"TIM2.CR1.DIR at main"}, reg("TIM2.CR1", 0), "tick"), "0x100x0");
    check("a peripheral", mask({"TIM2.*"}, reg("TIM2.CR1", 0), "main"), "0xffffffffffffffff");
    check("a part of an interrupt", mask({"interrupt.UART0.pending"}, irq("UART0", 0), "main"), "0x2");
    std::vector<std::string> list = {"TIM2.*", "core.r3", "TIM2.CNT at tick"};
    const size_t went = compare_put_back(&list, reg("TIM2.CNT", 0), "main", &svd);
    check("put back", std::to_string(went) + " " + joined(list), "1 core.r3|TIM2.CNT at tick");
}

static void described() {
    const std::map<std::string, std::string> files = {
        {"target.xml", "<?xml version=\"1.0\"?><!DOCTYPE target SYSTEM \"gdb-target.dtd\"><target><xi:include href=\"core.xml\"/><include href=\"csr.xml\"/></target>"},
        {"core.xml", "<feature name=\"org.gnu.gdb.riscv.cpu\"><reg name=\"x0\" bitsize=\"32\" regnum=\"0\"/><reg name=\"ra\" bitsize=\"32\"/><reg name=\"X10\" bitsize=\"32\" regnum=\"10\"/><reg name=\"pc\" bitsize=\"32\" regnum=\"32\"/></feature>"},
        {"csr.xml", "<feature name=\"org.gnu.gdb.riscv.csr\"><reg name=\"mstatus\" bitsize=\"32\" regnum=\"833\"/></feature>"}};
    const auto file = [&](const std::string& name, std::string* text) {
        const auto it = files.find(name);
        return it != files.end() && (*text = it->second, true);
    };
    const auto all = [](const std::vector<GdbReg>& regs) {
        std::string s;
        for (const GdbReg& r : regs) s += (s.empty() ? "" : " ") + r.name + ":" + std::to_string(r.number) + ":" + std::to_string(r.bits) + (r.system ? "s" : "");
        return s;
    };
    check("a server's registers", all(gdb_registers(file)), "zero:0:32 ra:1:32 a0:10:32 pc:32:32 mstatus:833:32s");
    check("none described", all(gdb_registers([](const std::string&, std::string*) { return false; })), "");
    check("Arm's", all(gdb_registers_known(40, false)), "r0:0:32 r1:1:32 r2:2:32 r3:3:32 r4:4:32 r5:5:32 r6:6:32 r7:7:32 r8:8:32 r9:9:32 r10:10:32 r11:11:32 r12:12:32 sp:13:32 lr:14:32 pc:15:32 xpsr:25:32");
    check("RISC-V's", std::to_string(gdb_registers_known(243, true).size()), "33");
}

int main() {
    Svd svd;
    std::string why;
    check("the SVD", svd_read(kSvd, &svd, &why) ? "" : why, "");
    config();
    records(svd);
    left_out(svd);
    described();
    if (!failed) std::puts("ok");
    return failed ? 1 : 0;
}
