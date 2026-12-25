// A hardware handoff (src/editor/handoff.hpp) read, both kinds, into the one
// model: the processors, their memories, peripherals, registers, clocks and
// interrupts; the bare-metal project made from it (softproj.hpp): its
// headers, its memory map, its run configurations; a newer handoff laid over
// a project that was changed by hand; a Zynq's ps7_init.tcl as gdb's
// commands (psinit.hpp); an entry put in a list of run.json. The samples
// (tests/handoff) are written by hand in the layout Vivado and LiteX write.
// tests/drive/handoff.py builds the projects and runs them.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "build.hpp"
#include "handoff.hpp"
#include "json.hpp"
#include "memmap.hpp"
#include "psinit.hpp"
#include "softcore.hpp"
#include "softproj.hpp"

using namespace blit;

namespace {

int failed = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::fprintf(stderr, "FAIL %s\n  got  %s\n  want %s\n", what.c_str(), got.c_str(), want.c_str());
}
void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

std::string dir;
std::string file(const std::string& name) {
    std::ifstream f(dir + "/" + name, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    if (!f) check("reading " + name, false);
    return s.str();
}
bool has(const std::string& text, const std::string& what) { return text.find(what) != std::string::npos; }
void want(const std::string& what, const std::string& text, const std::vector<std::string>& all) {
    for (const std::string& w : all) check(what + ": " + w, has(text, w));
}

Handoff read(const std::string& name) {
    Handoff h;
    std::string why;
    const bool ok = name.ends_with(".hwh") ? handoff_hwh(file(name), &h, &why) : handoff_read(name, file(name), {"gateware/top.bit", "software/bios.bin"}, &h, &why);
    check(name + " is read", ok ? "" : why, "");
    return h;
}

std::string memories(const HandoffCore& c) {
    std::string out;
    for (const HandoffMemory& m : c.memories) out += (out.empty() ? "" : " ") + m.name + "@" + mem_hex(m.base) + "+" + mem_size(m.size) + (m.writable ? "" : "ro") + (m.set_up ? "*" : "");
    return out;
}
std::string peripheral(const HandoffCore& c, const std::string& name) {
    const HandoffPeripheral* p = c.peripheral(name);
    return !p ? "none" : p->type + "@" + mem_hex(p->base) + " irq " + std::to_string(p->irq) + " " + std::to_string(p->hz) + " Hz, " + std::to_string(p->registers.size()) + " registers";
}

using Files = std::map<std::string, std::string>;
SoftUpdate update(const SoftProject& p, Files* at) {
    const SoftUpdate u = softproj_update(p, [&](const std::string& path, std::string* t) {
        const auto it = at->find(path);
        return it != at->end() && (*t = it->second, true);
    });
    for (const auto& [path, text] : u.write) (*at)[path] = text;
    for (const std::string& path : u.remove) at->erase(path);
    return u;
}
SoftProject made(const Handoff& h, SoftAsk ask = {.name = "app", .folder = "sw", .source = "../design.xsa", .core = "", .board = ""}) {
    SoftProject p;
    std::string why;
    check("a project of " + h.design, softproj_make(h, ask, &p, &why) ? "" : why, "");
    return p;
}
std::string text(const SoftProject& p, const std::string& path) {
    const SoftFile* f = p.file(path);
    check("it has " + path, f != nullptr);
    return f ? f->text : "";
}
std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " | ") + s;
    return out;
}

void zynq() {
    Handoff h = read("zynq.hwh");
    check("the design", h.design + " " + h.part + " " + h.tool, "design_1 xc7z020clg400-1 Vivado 2025.2");
    if (h.cores.size() != 1) return check("one core", false);
    const HandoffCore& c = h.cores[0];
    check("the core", c.name + " " + c.type + " " + std::to_string(c.hz), "ps7_cortexa9_0 ps7_cortexa9 666666687");
    check("its memories, the DDR once it is set up", memories(c), "ps7_ram_0@0x00000000+192K ps7_ram_1@0xFFFF0000+0xFE00 ps7_ddr_0@0x00100000+127M* axi_bram_ctrl_0@0x40000000+8K");
    check("a UART that is on", peripheral(c, "ps7_uart_0"), "ps7_uart@0xE0000000 irq 59 100000000 Hz, 0 registers");
    check("one that is off", peripheral(c, "ps7_uart_1"), "none");
    check("a block in the logic", peripheral(c, "axi_gpio_leds"), "axi_gpio@0x41200000 irq -1 100000000 Hz, 7 registers");
    check("its interrupt through the concat, second input", peripheral(c, "axi_gpio_buttons"), "axi_gpio@0x41220000 irq 62 100000000 Hz, 7 registers");
    const std::string page = handoff_page(h, "design.xsa");
    want("the page", page, {"## ps7_cortexa9_0", ", 666.667 MHz", "- axi_gpio_leds at `0x41200000`, 64K: axi_gpio 2.0, with a driver (`axi_gpio.h`)", "there after the processor setup"});

    // With no ps7_init.tcl, OpenOCD could not set it up.
    SoftProject p = made(h);
    check("its run configurations", p.configs.size() == 2 && p.configs[0].first == "app (hw_server)" && p.configs[1].first == "app (QEMU)");
    check("which says why", has(joined(p.notes), "no ps7_init.tcl"));
    h.files.push_back({HandoffFile::kSetup, "ps7_init.tcl", file("ps7_init.tcl"), {}});
    h.files.push_back({HandoffFile::kBitstream, "design_1_wrapper.bit", "bits", {}});
    p = made(h);
    check("with it", p.configs.size() == 3 && p.configs[1].first == "app (OpenOCD)");
    want("OpenOCD's", p.configs[1].second,
         {"\"bitstream\": \"sw/hw/design.bit\"", "\"tool\": \"openfpgaloader\", \"cable\": \"digilent\"", "\"interface\": \"sw/cable.cfg\"", "\"target\": \"target/zynq_7000.cfg\"", "\"load\": true", "\"init\": \"sw/hw/setup.gdb\""});
    want("hw_server's", p.configs[0].second, {"\"tool\": \"xsdb\", \"script\": \"sw/hw/program.tcl\"", "\"preset\": \"hw_server\", \"load\": true, \"port\": 3000", "\"build\": \"Build app\""});
    want("QEMU's", p.configs[2].second, {"\"machine\": \"xilinx-zynq-a9\", \"memory\": \"128M\""});
    for (const auto& [name, entry] : p.configs) {
        json::Doc d;
        check(name + " is JSON", d.parse(entry));
    }
    want("platform.h", text(p, "hw/platform.h"),
         {"#define CPU_HZ 666666687u", "#define AXI_GPIO_LEDS_BASE 0x41200000u", "#define AXI_GPIO_LEDS_GPIO_WIDTH 4\n", "#define AXI_GPIO_BUTTONS_IRQ 62", "#define AXI_GPIO_LEDS_GPIO_TRI_ADDR 0x41200004u",
          "#define AXI_GPIO_LEDS_GIER_GLOBAL_INTERRUPT_ENABLE_MASK 0x80000000u"});
    want("wiring.h", text(p, "hw/wiring.h"),
         {"cadence_uart_putc(PS7_UART_0_BASE, c)", "WIRING_CLOCK_HZ (CPU_HZ / 2)", "axi_gpio_write(AXI_GPIO_LEDS_BASE, 1, bits)", "axi_gpio_read(AXI_GPIO_BUTTONS_BASE, 1)", "arm_gic_irq(PS7_SCUGIC_CPU_0_BASE, call)"});
    want("the memory map", text(p, "memory.memmap"), {"region PS7_DDR_0 rwx at 0x00100000 size 127M", "device AXI_GPIO_LEDS at 0x41200000 size 64K", "section .text in PS7_DDR_0"});
    const MemPlan plan = memmap_plan(memmap_parse(text(p, "memory.memmap")));
    check("which has nothing wrong", plan.problems.empty() ? "" : plan.problems[0].text, "");
    want("the linker script", text(p, "hw/soc.ld"), {"PS7_DDR_0 (rwx)       : ORIGIN = 0x00100000, LENGTH = 127M", "__bss_start", "ENTRY(_start)"});
    want("its registers", text(p, "hw/soc.svd"), {"<name>AXI_GPIO_LEDS</name>", "<addressOffset>0x11c</addressOffset>"});
    check("the registers need no driver to be there", p.file("hw/drivers/axi_gpio.h") && !p.file("hw/drivers/axi_timer.h"));
}

void others() {
    const Handoff m = read("microblaze.hwh");
    if (m.cores.size() != 1) return check("a MicroBlaze", false);
    check("a MicroBlaze's memory, once though two buses reach it", memories(m.cores[0]), "dlmb_bram_if_cntlr@0x00000000+128K mig_7series_0@0x50000000+128M");
    check("its interrupts are its controller's", peripheral(m.cores[0], "axi_timer_0"), "axi_timer@0x83C00000 irq 2 62000000 Hz, 3 registers");
    SoftProject p = made(m);
    want("its vectors are where it looks, the program in the DDR", text(p, "memory.memmap"), {"section .vectors in DLMB_BRAM_IF_CNTLR at 0x00000000 keep", "section .text in MIG_7SERIES_0"});
    want("its flags say what it was built with", text(p, "hw/hw.mk"), {"-mlittle-endian -mcpu=v11.0 -mxl-barrel-shift -mno-xl-soft-mul -mxl-multiply-high -mno-xl-soft-div -mxl-pattern-compare", "clang has no MicroBlaze"});
    check("hw_server's port for one", has(p.configs[0].second, "\"port\": 3002"));

    p = made(read("microblazev.hwh"));
    want("a MicroBlaze V's flags", text(p, "hw/hw.mk"), {"-march=rv32imc_zicsr -mabi=ilp32", "clang --target=riscv32-unknown-elf"});
    want("its calls", text(p, "hw/wiring.h"), {"axi_uartlite_putc(AXI_UARTLITE_0_BASE, c)", "axi_timer_now(AXI_TIMER_0_BASE)", "axi_intc_irq(AXI_INTC_0_BASE, call)"});

    const Handoff mp = read("zynqmp.hwh");
    check("a Zynq UltraScale+", mp.cores.size() == 1 && mp.cores[0].type == "psu_cortexa53");
    p = made(mp);
    check("which QEMU has, as nothing of it is in the logic", p.configs.size() == 2 && p.configs[1].first == "app (QEMU)");
    want("its clock is the system's counter", text(p, "hw/wiring.h"), {"arm_system_counter_start(PSU_IOU_SCNTRS_BASE, PSU_IOU_SCNTRS_HZ)"});

    const Handoff l = read("csr.json");
    if (l.cores.size() != 1) return check("a LiteX SoC", false);
    check("LiteX's core", l.cores[0].type + " " + std::to_string(l.cores[0].hz) + " on " + l.board, "litex_vexriscv 100000000 on digilent_arty");
    check("its memories", memories(l.cores[0]), "rom@0x00000000+128Kro sram@0x10000000+8K main_ram@0x40000000+256M");
    check("what each bank is, from its registers", peripheral(l.cores[0], "uart") + ", " + peripheral(l.cores[0], "leds"), "litex_uart@0xF0002800 irq 0 100000000 Hz, 8 registers, litex_gpio_out@0xF0001000 irq -1 100000000 Hz, 1 registers");
    check("its bitstream, beside it", l.file(HandoffFile::kBitstream) && l.file(HandoffFile::kBitstream)->beside == "gateware/top.bit");
    p = made(l, {.name = "app", .folder = "", .source = "csr.json", .core = "", .board = "arty_a7_35t"});
    want("its calls", text(p, "hw/wiring.h"), {"litex_uart_putc(UART_RXTX_ADDR, UART_TXFULL_ADDR, c)", "litex_timer_now(TIMER0_UPDATE_VALUE_ADDR, TIMER0_VALUE_ADDR)", "(REG32(LEDS_OUT_ADDR) = (bits))", "litex_vexriscv_irq(call)"});
    want("its run configuration", p.configs[0].second, {"\"board\": \"arty_a7_35t\"", "\"target\": \"hw/openocd.cfg\"", "\"elf\": \"build/app.elf\""});
    want("its program sent over the serial port", text(p, "hw/hw.mk"), {"litex_term --kernel $< --kernel-adr 0x40000000 $(PORT)"});
}

void newer() {
    const SoftProject before = made(read("zynq.hwh")), after = made(read("zynq-newer.hwh"));
    Files at;
    const SoftUpdate first = update(before, &at);
    check("a new project is all of its files", first.write.size() == before.files.size() && first.notes.empty());
    check("made again, nothing", update(before, &at).write.empty());

    // The user's own changes, then the newer hardware.
    at["src/main.c"] = "#include \"board.h\"\nint main(void) {\n    return REG32(AXI_GPIO_BUTTONS_BASE); // AXI_GPIO_LEDS_BASE\n}\n";
    at["hw/wiring.h"] += "/* mine */\n";
    at.erase("Makefile");
    std::string& map = at["memory.memmap"];
    map.replace(map.find("stack_size = 8K"), 15, "stack_size = 1M");
    map.replace(map.find("size 127M"), 9, "size 64M \"half\"");
    const Files mine = at;
    const SoftUpdate u = update(after, &at);
    check("what the hardware changed", joined(u.changes),
          "axi_gpio_leds moved from 0x41200000 to 0x41210000 | new: axi_timer_0 (axi_timer) at 0x42800000 | new: ps7_ttc_0 (ps7_ttc) at 0xF8001000 | gone: axi_gpio_buttons (axi_gpio) | axi_bram_ctrl_0 is now at 0x40000000 size 16K");
    check("the user's code is not touched", at["src/main.c"] == mine.at("src/main.c") && !at.contains("Makefile"));
    check("a file of hw they changed is kept, the new one beside it", joined(u.kept) + ": " + (at["hw/wiring.h"] == mine.at("hw/wiring.h") ? "kept" : "lost") + (has(at["hw/wiring.h.new"], "AXI_GPIO_LEDS") ? ", new" : ""), "hw/wiring.h: kept, new");
    want("the rest is the new hardware's", at["hw/platform.h"], {"#define AXI_GPIO_LEDS_BASE 0x41210000u", "#define AXI_TIMER_0_IRQ 61"});
    check("with a driver for what is new", at.contains("hw/drivers/axi_timer.h"));
    want("the map has the user's sizes and the hardware's new addresses", map,
         {"stack_size = 1M", "region PS7_DDR_0 rwx at 0x00100000 size 64M \"half\"", "device AXI_GPIO_LEDS at 0x41210000", "region AXI_BRAM_CTRL_0 rwx at 0x40000000 size 16K", "device AXI_TIMER_0 at 0x42800000"});
    check("and not what is gone", !has(map, "BUTTONS"));
    want("its script follows it", at["hw/soc.ld"], {"LENGTH = 64M", "stack_size = 1M"});
    std::string uses;
    for (const auto& [line, name] : softproj_uses(at["src/main.c"], u.gone)) uses += std::to_string(line) + " " + name;
    check("where the code names what is gone", uses, "3 AXI_GPIO_BUTTONS_BASE");
    check("again, nothing is left to do", update(after, &at).write.empty());

    // Back: the timer's driver goes; a region whose sections are the user's stays, said.
    map.replace(map.find("section .rodata in PS7_DDR_0"), 28, "section .rodata in AXI_BRAM_CTRL_0");
    Handoff less = read("zynq.hwh");
    std::erase_if(less.cores[0].memories, [](const HandoffMemory& m) { return m.name == "axi_bram_ctrl_0"; });
    const SoftUpdate back = update(made(less), &at);
    check("a driver no longer needed goes", joined(back.remove), "hw/drivers/axi_timer.h");
    check("a region still used stays, and is said", has(joined(back.notes), "still puts sections in AXI_BRAM_CTRL_0") && has(map, "region AXI_BRAM_CTRL_0"));

    SoftAsk ask;
    check("what a project was made from", softproj_ask(at["hw/handoff.json"], &ask) && ask.name == "app" && ask.source == "../design.xsa" && ask.core == "ps7_cortexa9_0" && ask.folder == "sw");
    check("and what is none", !softproj_ask("{}", &ask) && !softproj_ask("no", &ask));
}

void refused() {
    Handoff h;
    std::string why;
    check("not a design", !handoff_hwh("<a/>", &h, &why) && has(why, "not one of Vivado's"));
    check("a file of no kind", !handoff_read("x.json", "{}", {}, &h, &why) && !why.empty());
    check("a zip that is not one", !handoff_read("x.xsa", "PK\x03\x04 and no more", {}, &h, &why) && !why.empty());
    h = read("microblaze.hwh");
    SoftProject p;
    check("a processor it has not", !softproj_make(h, {.name = "a", .folder = "", .source = "x", .core = "cpu9", .board = ""}, &p, &why) && has(why, "microblaze_0 (microblaze)"));
    h.cores[0].type = "z80";
    check("a processor blit has no code for", !softproj_make(h, {}, &p, &why) && has(why, "microblaze_0 (z80)"));
    h.cores.clear();
    check("no processor", !softproj_make(h, {}, &p, &why) && has(why, "no processor"));
}

void setup() {
    std::string out, why;
    check("ps7_init.tcl is read", psinit_gdb(file("ps7_init.tcl"), &out, &why) ? "" : why, "");
    want("as gdb's commands", out,
         {"if $silicon == 0\n  blit_mask_write 0xf8000738 0x00003fff 0x000016e1\nend\n", "if $silicon >= 2\n  set {unsigned int}0xf8000008 = 0x0000df0d\n  blit_mask_write 0xf8000738", "blit_mask_poll 0xf800010c 0x00000001", "monitor sleep 1\n"});
    check("the pins first, the logic let in last", out.find("0xf8000738 0x00003fff 0x000016e1\n  blit") < out.find("0xf8000110") && out.find("0xf8000110") < out.find("0xf8006000") && out.find("0xf8006000") < out.find("0xf8000900"));
    check("what it does not know is said", !psinit_gdb("proc ps7_pll_init_data_3_0 {} {\n    dance 0x1\n}\n", &out, &why) && has(why, "dance 0x1"));
    check("another script", !psinit_gdb("puts hello\n", &out, &why) && !why.empty());
}

void lists() {
    std::string t, why;
    check("into nothing", json_list_add(&t, "tasks", "{1}", &why) ? t : why, "{ \"tasks\": [\n  {1}\n] }\n");
    check("after another", json_list_add(&t, "tasks", "{2}", &why) ? t : why, "{ \"tasks\": [\n  {1}\n,\n  {2}\n] }\n");
    t = "[ ]";
    check("a list alone", json_list_add(&t, "tasks", "{}", &why) ? t : why, "[ \n  {}\n]");
    t = "{ \"a\": \"]\", \"tasks\": [ \"x]\" ] }";
    check("a bracket in a string", json_list_add(&t, "tasks", "1", &why) ? t : why, "{ \"a\": \"]\", \"tasks\": [ \"x]\" ,\n  1\n] }");
    t = "{ \"tasks\": [ { \"label\": \"a\", \"command\": \"mine\" } ] }";
    const std::vector<std::pair<std::string, std::string>> two = {{"a", "{ \"label\": \"a\" }"}, {"b", "{ \"label\": \"b\" }"}};
    check("one of two is there", json_list_add_new(&t, "tasks", "label", two, &why) == 1 && t == "{ \"tasks\": [ { \"label\": \"a\", \"command\": \"mine\" } ,\n  { \"label\": \"b\" }\n] }");
    check("both are there", json_list_add_new(&t, "tasks", "label", two, &why) == 0);
    std::string bad = "{ tasks";
    check("not JSON: left as it is", json_list_add_new(&bad, "tasks", "label", two, &why) == -1 && bad == "{ tasks" && has(why, "not JSON"));
    t = "{}";
    check("no list", !json_list_add(&t, "tasks", "1", &why) && has(why, "tasks"));
}

// Every row has its code, and each kind is one with a file.
void rows() {
    for (const SoftCore& c : soft_cores()) {
        check(std::string(c.type) + "'s startup code", !soft_source("start/" + std::string(c.start)).empty());
        check(std::string(c.type) + "'s target", memmap_target(c.target) != nullptr);
    }
    for (const SoftDriver& d : soft_drivers()) check(std::string(d.file) + "'s code", d.file.empty() || !soft_source("drivers/" + std::string(d.file) + ".h").empty());
    check("a MicroBlaze V is not a MicroBlaze", soft_core("microblaze_riscv") != soft_core("microblaze"));
    check("any RISC-V of LiteX's", soft_core("litex_riscv_vexriscv_smp") != nullptr && soft_core("litex_mor1kx") == nullptr);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    dir = argv[1];
    zynq();
    others();
    newer();
    refused();
    setup();
    lists();
    rows();
    if (failed) return std::fprintf(stderr, "%d failed\n", failed), 1;
    std::puts("handoff: ok");
    return 0;
}
