// The rows of softcore.hpp: each processor, each driver, and the C and the
// assembly they name, which are in the program itself (#embed).
#include "softcore.hpp"
#include "compat.hpp"  // (BLIT_HAS_EMBED)

#include <algorithm>
#include <cstdlib>
#include <map>

namespace blit {

namespace {

std::string_view param(const std::map<std::string, std::string>& p, std::string_view name) {
    const auto it = p.find(std::string(name));
    return it == p.end() ? std::string_view() : std::string_view(it->second);
}

std::string cortex_a9(const HandoffCore&) { return "-mcpu=cortex-a9 -marm -mfpu=vfpv3 -mfloat-abi=hard -mno-unaligned-access"; }
std::string cortex_a53(const HandoffCore&) { return "-mcpu=cortex-a53 -mstrict-align -fno-pic"; }

// A MicroBlaze's options (UG984, table 2-1's parameters, and GCC's
// MicroBlaze options): each says the hardware has it.
std::string microblaze(const HandoffCore& c) {
    std::string f = param(c.params, "C_ENDIANNESS") == "0" ? "-mbig-endian" : "-mlittle-endian";
    if (!c.version.empty()) f += " -mcpu=v" + c.version;
    static constexpr struct {
        std::string_view param, least, flag;
    } kHas[] = {
        {"C_USE_BARREL", "1", "-mxl-barrel-shift"},  {"C_USE_HW_MUL", "1", "-mno-xl-soft-mul"}, {"C_USE_HW_MUL", "2", "-mxl-multiply-high"},
        {"C_USE_DIV", "1", "-mno-xl-soft-div"},      {"C_USE_PCMP_INSTR", "1", "-mxl-pattern-compare"},
        {"C_USE_FPU", "1", "-mhard-float"},          {"C_USE_FPU", "2", "-mxl-float-convert -mxl-float-sqrt"},
    };
    for (const auto& h : kHas)
        if (param(c.params, h.param) >= h.least) (f += ' ') += h.flag;  // (a digit each)
    return f;
}

// A RISC-V's, by the letters of its instruction set.
std::string riscv(int bits, bool m, bool a, bool f, bool d, bool c) {
    const std::string x = std::to_string(bits);
    return "-march=rv" + x + "i" + (m ? "m" : "") + (a ? "a" : "") + (f ? "f" : "") + (d ? "d" : "") + (c ? "c" : "") + "_zicsr -mabi=" + (bits == 64 ? "lp64" : "ilp32") + (d ? "d" : f ? "f" : "") +
           " -mcmodel=medany";
}
std::string microblaze_riscv(const HandoffCore& c) {
    const auto on = [&](std::string_view p) { return param(c.params, p) >= "1"; };
    return riscv(param(c.params, "C_DATA_SIZE") == "64" ? 64 : 32, param(c.params, "C_USE_MULDIV") >= "2", on("C_USE_ATOMIC"), on("C_USE_FPU"), param(c.params, "C_USE_FPU") >= "2", on("C_USE_COMPRESSION"));
}
// LiteX's processors by their variants (each core.py's CPU_VARIANTS and
// GCC_FLAGS), the smallest that every one of a name has.
std::string litex_riscv(const HandoffCore& c) {
    const std::string_view name = std::string_view(c.type).substr(c.type.starts_with("litex_riscv_") ? 12 : 6), variant = param(c.params, "config_cpu_variant");
    const bool wide = param(c.params, "config_cpu_data_width") == "64" || name == "rocket" || name == "naxriscv" || name == "cva6" || name == "blackparrot";
    const bool small = variant.starts_with("minimal") || name == "serv" || name == "femtorv" || name == "firev" || name == "sentinel";
    const bool atomic = wide || name == "vexriscv_smp" || variant.starts_with("linux");
    return riscv(wide ? 64 : 32, !small, atomic, false, false, false);
}

constexpr std::string_view kRiscvFaults =
    "[0] = \"a jump to an address that is not aligned\", [1] = \"an instruction fetched where there is none\", [2] = \"an illegal instruction\", [3] = \"a breakpoint\", "
    "[4] = \"a load that is not aligned\", [5] = \"a load from where there is nothing\", [6] = \"a store that is not aligned\", [7] = \"a store where there is nothing\", [11] = \"an ecall\"";
constexpr SoftCompiler kRiscvCompiler = {"riscv64-unknown-elf- riscv32-unknown-elf- riscv-none-elf- riscv64-elf-", "riscv${XLEN}-unknown-elf"};

// The sources, each as it is in softproj/.
const char kMakefile[] = {
#if BLIT_HAS_EMBED
#embed "softproj/Makefile" suffix(, )
#else
#include "embed/Makefile.inc"
#endif
    0};
const char kCompilerC[] = {
#if BLIT_HAS_EMBED
#embed "softproj/compiler.c" suffix(, )
#else
#include "embed/compiler.c.inc"
#endif
    0};
const char kProgramTcl[] = {
#if BLIT_HAS_EMBED
#embed "softproj/program.tcl" suffix(, )
#else
#include "embed/program.tcl.inc"
#endif
    0};
const char kOpenocdCfg[] = {
#if BLIT_HAS_EMBED
#embed "softproj/openocd.cfg" suffix(, )
#else
#include "embed/openocd.cfg.inc"
#endif
    0};
const char kCableCfg[] = {
#if BLIT_HAS_EMBED
#embed "softproj/cable.cfg" suffix(, )
#else
#include "embed/cable.cfg.inc"
#endif
    0};
const char kBoardC[] = {
#if BLIT_HAS_EMBED
#embed "softproj/board.c" suffix(, )
#else
#include "embed/board.c.inc"
#endif
    0};
const char kBoardH[] = {
#if BLIT_HAS_EMBED
#embed "softproj/board.h" suffix(, )
#else
#include "embed/board.h.inc"
#endif
    0};
const char kMainC[] = {
#if BLIT_HAS_EMBED
#embed "softproj/main.c" suffix(, )
#else
#include "embed/main.c.inc"
#endif
    0};
const char kStartArmv7aS[] = {
#if BLIT_HAS_EMBED
#embed "softproj/start/armv7a.S" suffix(, )
#else
#include "embed/armv7a.S.inc"
#endif
    0};
const char kStartArmv8aS[] = {
#if BLIT_HAS_EMBED
#embed "softproj/start/armv8a.S" suffix(, )
#else
#include "embed/armv8a.S.inc"
#endif
    0};
const char kStartMicroblazeS[] = {
#if BLIT_HAS_EMBED
#embed "softproj/start/microblaze.S" suffix(, )
#else
#include "embed/microblaze.S.inc"
#endif
    0};
const char kStartRiscvS[] = {
#if BLIT_HAS_EMBED
#embed "softproj/start/riscv.S" suffix(, )
#else
#include "embed/riscv.S.inc"
#endif
    0};
const char kDriversArmGicH[] = {
#if BLIT_HAS_EMBED
#embed "softproj/drivers/arm_gic.h" suffix(, )
#else
#include "embed/arm_gic.h.inc"
#endif
    0};
const char kDriversArmGlobalTimerH[] = {
#if BLIT_HAS_EMBED
#embed "softproj/drivers/arm_global_timer.h" suffix(, )
#else
#include "embed/arm_global_timer.h.inc"
#endif
    0};
const char kDriversArmSystemCounterH[] = {
#if BLIT_HAS_EMBED
#embed "softproj/drivers/arm_system_counter.h" suffix(, )
#else
#include "embed/arm_system_counter.h.inc"
#endif
    0};
const char kDriversAxiGpioH[] = {
#if BLIT_HAS_EMBED
#embed "softproj/drivers/axi_gpio.h" suffix(, )
#else
#include "embed/axi_gpio.h.inc"
#endif
    0};
const char kDriversAxiIntcH[] = {
#if BLIT_HAS_EMBED
#embed "softproj/drivers/axi_intc.h" suffix(, )
#else
#include "embed/axi_intc.h.inc"
#endif
    0};
const char kDriversAxiTimerH[] = {
#if BLIT_HAS_EMBED
#embed "softproj/drivers/axi_timer.h" suffix(, )
#else
#include "embed/axi_timer.h.inc"
#endif
    0};
const char kDriversAxiUart16550H[] = {
#if BLIT_HAS_EMBED
#embed "softproj/drivers/axi_uart16550.h" suffix(, )
#else
#include "embed/axi_uart16550.h.inc"
#endif
    0};
const char kDriversAxiUartliteH[] = {
#if BLIT_HAS_EMBED
#embed "softproj/drivers/axi_uartlite.h" suffix(, )
#else
#include "embed/axi_uartlite.h.inc"
#endif
    0};
const char kDriversCadenceUartH[] = {
#if BLIT_HAS_EMBED
#embed "softproj/drivers/cadence_uart.h" suffix(, )
#else
#include "embed/cadence_uart.h.inc"
#endif
    0};
const char kDriversLitexTimerH[] = {
#if BLIT_HAS_EMBED
#embed "softproj/drivers/litex_timer.h" suffix(, )
#else
#include "embed/litex_timer.h.inc"
#endif
    0};
const char kDriversLitexUartH[] = {
#if BLIT_HAS_EMBED
#embed "softproj/drivers/litex_uart.h" suffix(, )
#else
#include "embed/litex_uart.h.inc"
#endif
    0};
const char kDriversLitexVexriscvIrqH[] = {
#if BLIT_HAS_EMBED
#embed "softproj/drivers/litex_vexriscv_irq.h" suffix(, )
#else
#include "embed/litex_vexriscv_irq.h.inc"
#endif
    0};
const char kDriversRiscvCyclesH[] = {
#if BLIT_HAS_EMBED
#embed "softproj/drivers/riscv_cycles.h" suffix(, )
#else
#include "embed/riscv_cycles.h.inc"
#endif
    0};
}  // namespace

const std::vector<SoftCore>& soft_cores() {
    static const std::vector<SoftCore> rows = {
        {"ps7_cortexa9", "Cortex-A9", {"arm-none-eabi-", "armv7a-none-eabihf"}, cortex_a9, "armv7a.S", "arm", "", 0,
         "[1] = \"an undefined instruction\", [2] = \"a supervisor call\", [3] = \"an instruction fetched where there is none\", [4] = \"a load or store where there is nothing\"", "", 3000,
         {{"hw_server", "xsdb", "hw_server", "", false, ""},
          {"OpenOCD", "openfpgaloader", "openocd", "target/zynq_7000.cfg", true, ""},
          {"QEMU", "", "qemu", "xilinx-zynq-a9", false, ""}}},
        {"psu_cortexa53", "Cortex-A53", {"aarch64-none-elf- aarch64-elf- aarch64-linux-gnu-", "aarch64-none-elf"}, cortex_a53, "armv8a.S", "aarch64", "", 0,
         "[1] = \"an instruction, or a load or store, that cannot be\", [2] = \"an error of the system's\"", "", 3001,
         {{"hw_server", "xsdb", "hw_server", "", false, ""}, {"QEMU", "", "qemu", "xlnx-zcu102", false, "psu_ arm_"}}},
        // (Before "microblaze": what it starts with is a name of its own.)
        {"microblaze_riscv", "MicroBlaze V", kRiscvCompiler, microblaze_riscv, "riscv.S", "riscv", "", 0, kRiscvFaults, "riscv_cycles", 3004,
         {{"hw_server", "xsdb", "hw_server", "", false, ""}}},
        {"microblaze", "MicroBlaze", {"mb- microblazeel-xilinx-elf- microblaze-xilinx-elf-", ""}, microblaze, "microblaze.S", "microblaze", ".vectors", 0,
         "[1] = \"a load or store that is not aligned\", [2] = \"an illegal instruction\", [3] = \"an instruction fetched where there is none\", [4] = \"a load or store where there is nothing\", "
         "[5] = \"a division by zero\", [6] = \"the floating point unit\", [7] = \"a privileged instruction\"", "", 3002,
         {{"hw_server", "xsdb", "hw_server", "", false, ""}}},
        {"litex_vexriscv", "VexRiscv", kRiscvCompiler, litex_riscv, "riscv.S", "riscv", "", 0, kRiscvFaults, "litex_vexriscv_irq riscv_cycles", 0,
         {{"OpenOCD", "openfpgaloader", "openocd", "hw/openocd.cfg", false, ""}}},
        // (Any other RISC-V of LiteX's.)
        {"litex_riscv", "RISC-V", kRiscvCompiler, litex_riscv, "riscv.S", "riscv", "", 0, kRiscvFaults, "riscv_cycles", 0, {{"OpenOCD", "openfpgaloader", "openocd", "hw/openocd.cfg", false, ""}}},
    };
    return rows;
}

const SoftCore* soft_core(std::string_view type) {
    for (const SoftCore& c : soft_cores())
        if (type == c.type) return &c;
    for (const SoftCore& c : soft_cores())
        if (type.starts_with(c.type)) return &c;
    return nullptr;
}

const std::vector<SoftDriver>& soft_drivers() {
    using enum SoftRole;
    const auto out = [](const HandoffPeripheral& p) { return param(p.params, "C_ALL_INPUTS") != "1"; };
    const auto out2 = [](const HandoffPeripheral& p) { return param(p.params, "C_IS_DUAL") == "1" && param(p.params, "C_ALL_INPUTS_2") != "1"; };
    const auto in = [](const HandoffPeripheral& p) { return param(p.params, "C_ALL_INPUTS") == "1"; };
    const auto in2 = [](const HandoffPeripheral& p) { return param(p.params, "C_IS_DUAL") == "1" && param(p.params, "C_ALL_INPUTS_2") == "1"; };
    constexpr std::string_view kLights = "led", kSwitches = "sw btn button push dip";
    static const std::vector<SoftDriver> rows = {
        {"ps7_uart psu_uart", "cadence_uart", kConsole, "cadence_uart_start(${N}_BASE, ${N}_HZ)", "cadence_uart_putc(${N}_BASE, c)", "cadence_uart_getc(${N}_BASE)", 0, nullptr, ""},
        {"axi_uartlite", "axi_uartlite", kConsole, "axi_uartlite_start(${N}_BASE)", "axi_uartlite_putc(${N}_BASE, c)", "axi_uartlite_getc(${N}_BASE)", 0, nullptr, "usb"},
        {"axi_uart16550", "axi_uart16550", kConsole, "axi_uart16550_start(${N}_BASE, ${N}_HZ)", "axi_uart16550_putc(${N}_BASE, c)", "axi_uart16550_getc(${N}_BASE)", 0, nullptr, "usb"},
        {"litex_uart", "litex_uart", kConsole, "", "litex_uart_putc(${N}_RXTX_ADDR, ${N}_TXFULL_ADDR, c)", "litex_uart_getc(${N}_RXTX_ADDR, ${N}_RXEMPTY_ADDR, ${N}_EV_PENDING_ADDR)", 0, nullptr, ""},
        // (The debug module's UART last: it needs the debugger to be read.)
        {"mdm mdm_riscv", "axi_uartlite", kConsole, "axi_uartlite_start(${N}_BASE)", "axi_uartlite_putc(${N}_BASE, c)", "axi_uartlite_getc(${N}_BASE)", 0,
         [](const HandoffPeripheral& p) { return param(p.params, "C_USE_UART") == "1"; }, ""},

        {"arm_global_timer", "arm_global_timer", kClock, "arm_global_timer_start(${N}_BASE)", "arm_global_timer_now(${N}_BASE)", "(CPU_HZ / 2)", 64, nullptr, ""},
        {"arm_system_counter", "arm_system_counter", kClock, "arm_system_counter_start(${N}_BASE, ${N}_HZ)", "arm_system_counter_now()", "arm_system_counter_hz()", 64, nullptr, ""},
        {"axi_timer", "axi_timer", kClock, "axi_timer_start(${N}_BASE)", "axi_timer_now(${N}_BASE)", "${N}_HZ", 32, nullptr, ""},
        {"litex_timer", "litex_timer", kClock, "litex_timer_start(${N}_EN_ADDR, ${N}_LOAD_ADDR, ${N}_RELOAD_ADDR)", "litex_timer_now(${N}_UPDATE_VALUE_ADDR, ${N}_VALUE_ADDR)", "CPU_HZ", 32, nullptr, ""},
        {"", "riscv_cycles", kClock, "", "riscv_cycles_now()", "CPU_HZ", 32, nullptr, ""},

        {"axi_gpio", "axi_gpio", kOut, "axi_gpio_direction(${N}_BASE, 1, 0)", "axi_gpio_write(${N}_BASE, 1, bits)", "", 0, out, kLights},
        {"axi_gpio", "axi_gpio", kOut, "axi_gpio_direction(${N}_BASE, 2, 0)", "axi_gpio_write(${N}_BASE, 2, bits)", "", 0, out2, kLights},
        {"litex_gpio_out", "", kOut, "", "(REG32(${N}_OUT_ADDR) = (bits))", "", 0, nullptr, kLights},
        {"axi_gpio", "axi_gpio", kIn, "axi_gpio_direction(${N}_BASE, 1, 0xffffffffu)", "axi_gpio_read(${N}_BASE, 1)", "", 0, in, kSwitches},
        {"axi_gpio", "axi_gpio", kIn, "axi_gpio_direction(${N}_BASE, 2, 0xffffffffu)", "axi_gpio_read(${N}_BASE, 2)", "", 0, in2, kSwitches},
        {"litex_gpio_in", "", kIn, "", "REG32(${N}_IN_ADDR)", "", 0, nullptr, kSwitches},

        {"arm_gic", "arm_gic", kIrq, "arm_gic_start(${N}_BASE, ${arm_gic_cpu}_BASE)", "arm_gic_on(${N}_BASE, n)", "arm_gic_irq(${arm_gic_cpu}_BASE, call)", 192, nullptr, ""},
        {"axi_intc", "axi_intc", kIrq, "axi_intc_start(${N}_BASE)", "axi_intc_on(${N}_BASE, n)", "axi_intc_irq(${N}_BASE, call)", 32, nullptr, ""},
        {"", "litex_vexriscv_irq", kIrq, "litex_vexriscv_irq_start()", "litex_vexriscv_irq_on(n)", "litex_vexriscv_irq(call)", 32, nullptr, ""},
    };
    return rows;
}

std::string_view soft_driver_file(std::string_view type) {
    for (const SoftDriver& d : soft_drivers())
        for (std::string_view types = d.types; !types.empty();) {
            const size_t end = std::min(types.find(' '), types.size());
            if (types.substr(0, end) == type) return !d.file.empty() ? d.file : std::string_view("registers");
            types.remove_prefix(std::min(end + 1, types.size()));
        }
    return {};
}

std::string_view soft_source(std::string_view name) {
    static const std::map<std::string_view, std::string_view> files = {
        {"Makefile", {kMakefile, sizeof kMakefile - 1}},
        {"compiler.c", {kCompilerC, sizeof kCompilerC - 1}},
        {"program.tcl", {kProgramTcl, sizeof kProgramTcl - 1}},
        {"openocd.cfg", {kOpenocdCfg, sizeof kOpenocdCfg - 1}},
        {"cable.cfg", {kCableCfg, sizeof kCableCfg - 1}},
        {"board.c", {kBoardC, sizeof kBoardC - 1}},
        {"board.h", {kBoardH, sizeof kBoardH - 1}},
        {"main.c", {kMainC, sizeof kMainC - 1}},
        {"start/armv7a.S", {kStartArmv7aS, sizeof kStartArmv7aS - 1}},
        {"start/armv8a.S", {kStartArmv8aS, sizeof kStartArmv8aS - 1}},
        {"start/microblaze.S", {kStartMicroblazeS, sizeof kStartMicroblazeS - 1}},
        {"start/riscv.S", {kStartRiscvS, sizeof kStartRiscvS - 1}},
        {"drivers/arm_gic.h", {kDriversArmGicH, sizeof kDriversArmGicH - 1}},
        {"drivers/arm_global_timer.h", {kDriversArmGlobalTimerH, sizeof kDriversArmGlobalTimerH - 1}},
        {"drivers/arm_system_counter.h", {kDriversArmSystemCounterH, sizeof kDriversArmSystemCounterH - 1}},
        {"drivers/axi_gpio.h", {kDriversAxiGpioH, sizeof kDriversAxiGpioH - 1}},
        {"drivers/axi_intc.h", {kDriversAxiIntcH, sizeof kDriversAxiIntcH - 1}},
        {"drivers/axi_timer.h", {kDriversAxiTimerH, sizeof kDriversAxiTimerH - 1}},
        {"drivers/axi_uart16550.h", {kDriversAxiUart16550H, sizeof kDriversAxiUart16550H - 1}},
        {"drivers/axi_uartlite.h", {kDriversAxiUartliteH, sizeof kDriversAxiUartliteH - 1}},
        {"drivers/cadence_uart.h", {kDriversCadenceUartH, sizeof kDriversCadenceUartH - 1}},
        {"drivers/litex_timer.h", {kDriversLitexTimerH, sizeof kDriversLitexTimerH - 1}},
        {"drivers/litex_uart.h", {kDriversLitexUartH, sizeof kDriversLitexUartH - 1}},
        {"drivers/litex_vexriscv_irq.h", {kDriversLitexVexriscvIrqH, sizeof kDriversLitexVexriscvIrqH - 1}},
        {"drivers/riscv_cycles.h", {kDriversRiscvCyclesH, sizeof kDriversRiscvCyclesH - 1}},
    };
    const auto it = files.find(name);
    return it == files.end() ? std::string_view() : it->second;
}

}  // namespace blit
