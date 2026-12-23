#pragma once
// The processors and the peripherals blit has bare-metal code for, a row
// each (softcore.cpp): a processor's compilers and their flags, its startup
// code, its faults, and how it is reached with a debugger; a peripheral's
// driver, and what of the board's own calls (board.h: the console, the
// clock, the outputs) it can be. The code itself is C and assembly, in
// src/editor/softproj/. One more processor or driver is one more row, and
// its file. softproj.hpp makes a project from them.
#include <string>
#include <string_view>
#include <vector>

#include "handoff.hpp"

namespace blit {

// How a board is reached: programmed, and its program loaded and debugged,
// a run configuration each.
struct SoftReach {
    std::string_view label;    // "hw_server"
    std::string_view fpga;     // the flash tool that programs the FPGA ("" none does: a simulator)
    std::string_view preset;   // boarddebug.hpp's
    std::string_view target;   // OpenOCD's target script (hw/...: the project's own), or QEMU's machine
    bool setup = false;        // gdb sets the processor system up (hw/setup.gdb): the tool that programs the FPGA does not
    // The peripherals that must be all the board's calls are over, by how
    // their types start, a space between ("": any): QEMU has a processor
    // system and nothing of the logic, and stops a program that asks for it
    // (its Zynq-7000 does not: what is not there reads as 0).
    std::string_view only;
};

// A family of compilers for a processor, in the order looked for.
struct SoftCompiler {
    std::string_view prefixes;  // GCC's, a space between ("riscv64-unknown-elf-")
    std::string_view triple;    // clang's --target ("" it has none)
};

struct SoftCore {
    std::string_view type;     // the handoff's name for it, or what that starts with
    std::string_view label;
    SoftCompiler compiler;
    std::string (*flags)(const HandoffCore& c);
    std::string_view start;    // its startup code's file, under start/
    std::string_view target;   // memmap.hpp's row
    std::string_view vectors;  // the section that must be at `vectors_at` ("" none)
    u64 vectors_at = 0;
    std::string_view faults;   // what board_trap()'s numbers are, a C initializer
    // Its own clock and interrupts, drivers of no peripheral: names of
    // soft_drivers() rows, a space between, had when no peripheral is one.
    std::string_view own;
    int gdb_port = 0;  // where AMD's hw_server serves gdb its kind
    std::vector<SoftReach> reach;
};
const std::vector<SoftCore>& soft_cores();
const SoftCore* soft_core(std::string_view type);

// What a driver can be for the board's own calls.
enum class SoftRole : u8 { kNone, kConsole, kClock, kOut, kIn, kIrq };
struct SoftDriver {
    std::string_view types;  // the peripherals it drives, a space between ("": the processor's own)
    std::string_view file;   // drivers/FILE.h
    SoftRole role = SoftRole::kNone;
    // C, with ${N} for the peripheral's name in platform.h ("AXI_GPIO_0"),
    // and ${TYPE} for the one of another type ("${arm_gic_cpu}"): `start`
    // is run once; `a` and `b` are the role's calls. kConsole: putc of (c),
    // getc; kClock: the count now, its ticks in a second; kOut: of (bits);
    // kIn: the bits; kIrq: one let in, of (n), and the waiting ones given
    // to (call).
    std::string_view start, a, b;
    int n = 0;  // kClock: its bits; kIrq: how many there are
    bool (*fits)(const HandoffPeripheral& p) = nullptr;  // (null: any of its types)
    // Of several that fit, the one whose name, or the board's part it is
    // wired to, has one of these in it, a space between.
    std::string_view rather;
};
// In the order they are taken for a role.
const std::vector<SoftDriver>& soft_drivers();
// The driver a kind of peripheral has ("axi_gpio"), or "".
std::string_view soft_driver_file(std::string_view type);

// A file of src/editor/softproj/ ("start/armv7a.S"), as it is in blit.
std::string_view soft_source(std::string_view name);

}  // namespace blit
