// A board made from its devicetree for Renode (simboard.hpp), on the Arm
// and the RISC-V board of tests/boardsim: the devices, their places and
// their interrupts, what a project's own rows change, what an older Renode
// lacks left out, and QEMU's machine for a board.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "dtfind.hpp"
#include "fsio.hpp"
#include "simboard.hpp"

using namespace blit;

static int failed = 0;
static std::string g_dir;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void has(const std::string& what, const std::string& text, const std::string& part) {
    if (text.contains(part)) return;
    // (The entry it is about, not the board.)
    const size_t at = text.find("\n" + part.substr(0, part.find(':') + 1));
    std::printf("FAIL: %s\n    expected in it %s\n    got      %s\n", what.c_str(), part.c_str(), at == std::string::npos ? "none" : text.substr(at, text.find("\n\n", at) - at).c_str());
    ++failed;
}
static std::string hex(u64 v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(v));
    return b;
}

static DtTree tree(const std::string& name) {
    const DtLoaded l = dt_load(dt_source_of(g_dir + "/" + name), {});
    check(name + " is read", l.ok ? "" : l.why, "");
    return l.tree;
}
static DtTree text_tree(const std::string& text) {
    DtTree t;
    std::string why;
    const std::string path = std::string(std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp") + "/simboard_test.dts";
    check("written", fs_write(path, text, &why) ? "" : why, "");
    const DtLoaded l = dt_load(dt_source_of(path), {});
    check("read", l.ok ? "" : l.why, "");
    return l.tree;
}
static std::string joined(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : "; ") + x;
    return s;
}

static void arm() {
    const DtTree t = tree("arm.dts");
    const SimBoard b = sim_board(t, {&sim_models()}, {});
    check("why", b.why, "");
    check("title", b.title, "Test board, Arm");
    check("clock", std::to_string(b.clock), "80000000");
    has("processor", b.repl, "cpu: CPU.CortexM @ sysbus\n    cpuType: \"cortex-m4f\"\n    nvic: nvic\n");
    has("its interrupts", b.repl, "nvic: IRQControllers.NVIC @ sysbus 0xE000E000\n    systickFrequency: 80000000\n    -> cpu@0\n");
    has("flash", b.repl, "flash0: Memory.MappedMemory @ sysbus 0x8000000\n    size: 0x100000\n");
    has("a serial port", b.repl, "uart4: UART.STM32F7_USART @ sysbus 0x40004C00\n    frequency: 80000000\n    IRQ -> nvic@52\n");
    has("two interrupts", b.repl, "    EventInterrupt -> nvic@31\n    ErrorInterrupt -> nvic@32\n");
    has("a port", b.repl, "gpioc: GPIOPort.STM32_GPIOPort @ sysbus <0x48000800, +0x400>\n");
    has("clocks that are ready", b.repl, "if at == 0x0: v = v & ~0x20000 | (regs.get(0x0, 0) >> 16 & 0x1) << 17");
    has("a sensor blit has no model of", b.repl, "hts221: Mocks.DummyI2CSlave @ i2c1 0x5F\n");
    check("missing", joined(b.missing), "hts221 (st,hts221)");
    check("memories", b.memories.size() == 2 ? b.memories[0].name + (b.memories[0].keeps ? " keeps, " : ", ") + b.memories[1].name + (b.memories[1].keeps ? " keeps" : "") : "?", "flash0 keeps, sram0");
    const SimPart* p = b.of(dt_named(t, "hts221"));
    check("on its bus", p ? p->path + " " + hex(static_cast<u64>(p->address)) : "none", "sysbus.i2c1.hts221 0x5f");
    check("QEMU's machine", sim_qemu_machine(t, {&sim_models()}), "b-l475e-iot01a");

    check("an alias", t.title(dt_named(t, "sw0")), "user_button");
    check("chosen", t.title(dt_named(t, "zephyr,console")), "usart1");
    check("a path", t.title(dt_named(t, "/soc/serial@40004c00")), "uart4");
    check("no name", std::to_string(dt_named(t, "sw9")), "-1");
    const std::vector<DtReg> r = dt_regs(t, dt_named(t, "gpioc"));
    check("a node's registers", r.empty() ? "" : hex(r[0].base) + " " + hex(r[0].size), "0x48000800 0x400");

    // A thermometer both simulators have a model of.
    const DtTree warm = tree("thermo-arm.dts");
    has("a sensor", sim_board(warm, {&sim_models()}, {}).repl, "tmp108: Sensors.TMP108 @ i2c1 0x48\n");
}

static void riscv() {
    const DtTree t = tree("riscv.dts");
    const SimBoard b = sim_board(t, {&sim_models()}, {});
    check("why", b.why, "");
    has("processor", b.repl, "cpu: CPU.RiscV32 @ sysbus\n    cpuType: \"rv32imac_zicsr_zifencei\"\n");
    has("its timer", b.repl, "    timeProvider: clint\n");
    has("the timer's lines", b.repl, "clint: IRQControllers.CoreLevelInterruptor @ sysbus 0x2000000\n    frequency: 32768\n    0 -> cpu@3\n    1 -> cpu@7\n");
    has("the controller", b.repl, "plic: IRQControllers.PlatformLevelInterruptController @ sysbus 0xC000000\n    numberOfSources: 52\n    numberOfContexts: 1\n    0 -> cpu@11\n");
    has("a pin's own interrupt", b.repl, "    18 -> plic@26\n");
    has("a serial port", b.repl, "uart1: UART.SiFive_UART @ sysbus 0x10023000\n    IRQ -> plic@4\n");
    check("missing", joined(b.missing), "");
    check("QEMU's machine", sim_qemu_machine(t, {&sim_models()}), "sifive_e");
}

static void own_rows() {
    SimModels own;
    std::string why;
    check("read", sim_models_read(R"({
        "parts": [
            { "device": ["st,stm32-uart"], "kind": "uart", "renode": "UART.MyUart", "with": { "speed": 9600 }, "irq": "IRQ" },
            { "device": ["st,hts221"], "kind": "sensor", "renode": "Sensors.MyHumidity" }
        ],
        "machines": [ { "board": ["test,arm-board"], "qemu": "my-machine" } ]
    })", &own, &why) ? "" : why, "");
    const DtTree t = tree("arm.dts");
    const SimBoard b = sim_board(t, {&own, &sim_models()}, {});
    has("a project's own model", b.repl, "uart4: UART.MyUart @ sysbus 0x40004C00\n    speed: 9600\n    IRQ -> nvic@52\n");
    has("its sensor", b.repl, "hts221: Sensors.MyHumidity @ i2c1 0x5F\n");
    check("nothing is missing", joined(b.missing), "");
    check("its machine", sim_qemu_machine(t, {&own, &sim_models()}), "my-machine");

    const auto wrong = [](const std::string& text, const std::string& part) {
        SimModels m;
        std::string w;
        if (sim_models_read(text, &m, &w) || !w.contains(part)) check(text, w.empty() ? "read" : w, part);
    };
    wrong("{", "not JSON");
    wrong(R"({ "devices": [] })", "\"devices\" is not known here");
    wrong(R"({ "parts": [ { "renode": "UART.X" } ] })", "\"device\" is missing");
    wrong(R"({ "parts": [ { "device": ["a,b"], "kind": "toaster" } ] })", "toaster");
    wrong(R"({ "parts": [ { "device": ["a,b"], "stub": { "ready": ["0x00[2]"] } } ] })", "\"ready\" is written as");
}

static void leave_out() {
    const std::string board =
        "// A board.\n"                                                  // 1
        "\n"                                                             // 2
        "// /cpus/cpu@0\n"                                               // 3
        "cpu: CPU.CortexM @ sysbus\n"                                    // 4
        "    nvic: nvic\n"                                               // 5
        "\n"                                                             // 6
        "// /soc/rng@50060800, 0x400 bytes\n"                            // 7
        "rng: Miscellaneous.STM32_New_RNG @ sysbus 0x50060800\n"         // 8
        "    -> nvic@80\n";                                              // 9
    check("the line of an error", std::to_string(sim_error_line("Error E04: Could not resolve type: 'Miscellaneous.STM32_New_RNG'.\nAt /tmp/x/board.repl:8:6:\nrng: Misc")), "8");
    check("no line", std::to_string(sim_error_line("Something else went wrong")), "0");
    std::string repl = board, lost;
    check("left out", sim_leave_out(&repl, 8, &lost) ? lost : "no", "rng (Miscellaneous.STM32_New_RNG)");
    if (repl.contains("STM32_New_RNG") || !repl.contains("cpu: CPU.CortexM")) check("the rest stays", repl, "no rng");
    has("registers in its place", repl, "0x50060800");
    repl = board;
    check("a line of its own", sim_leave_out(&repl, 9, &lost) ? lost : "no", "rng: -> nvic@80");
    has("the device stays", repl, "rng: Miscellaneous.STM32_New_RNG @ sysbus 0x50060800\n");
    repl = board;
    check("not the processor", sim_leave_out(&repl, 4, &lost) ? "out" : "kept", "kept");
}

static void no_board() {
    const SimBoard b = sim_board(text_tree("/dts-v1/;\n/ {\n\tcompatible = \"a,b\";\n\taliases {\n\t\tone = \"two\";\n\t\ttwo = \"one\";\n\t};\n};\n"), {&sim_models()}, {});
    if (b.why.empty()) check("a tree with no processor", "a board", "none");
    // Two aliases of each other are no node, and no end of a loop either.
    check("a ring of aliases", std::to_string(dt_named(text_tree("/dts-v1/;\n/ {\n\taliases {\n\t\tone = \"two\";\n\t\ttwo = \"one\";\n\t};\n};\n"), "one")), "-1");
}

int main(int argc, char** argv) {
    g_dir = std::filesystem::absolute(argc > 1 ? argv[1] : "tests/boardsim").string();
    arm();
    riscv();
    own_rows();
    leave_out();
    no_board();
    if (!failed) std::printf("ok\n");
    return failed ? 1 : 0;
}
