#pragma once
// Firmware run against the RTL before there is a bitstream: the firmware is
// built for this machine, unchanged, and each volatile read and write at
// one of the design's registers is a transfer on the design's bus in a
// simulator. This is what is known of it with no window: the project's
// co-simulations (.blit/cosim.json), a module's bus, interrupts, clocks and
// resets found by its ports' names (kBuses: a row a bus), the bench that
// connects them, and the two shell scripts that build both sides and run
// them. The simulator is one of svconfig.hpp's: those with DPI are given
// blit's C source, Icarus the same as a VPI module.
//
// What runs in the two processes is src/editor/cosim/: blit_cosim.c beside
// the firmware (called by the compiler's instrumentation, cosim_flags),
// blit_cosim_sim.c and blit_cosim.sv in the simulator, two named pipes
// between. The design's clock runs only for what the firmware does, so a
// firmware stopped in its debugger is a design stopped at the same moment.
//
//   { "active": "timer",
//     "configs": [
//       { "name": "timer",
//         "design": { "simulator": "verilator", "files": ["rtl/timer.sv", "cosim/timer_cosim.sv"],
//                     "top": "timer_cosim", "stop": "dut.count == 3" },
//         "firmware": { "sources": ["fw/main.c", "fw/timer.c"], "incdirs": ["fw"] },
//         "registers": [{ "base": "0x40000000", "size": "0x1000" }],
//         "interrupts": [{ "line": 0, "handler": "timer_isr" }] } ] }
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "hdlindex.hpp"
#include "namedconfigs.hpp"
#include "regspace.hpp"
#include "svconfig.hpp"

namespace blit {

struct CosimWindow {
    u64 base = 0, size = 0;
};
struct CosimIrq {
    int line = 0;
    std::string handler;
    bool edge = false;  // (run once each time the line rises, not for as long as it is high)
};
struct Cosim {
    std::string name;
    // The design: its simulator, sources (none: the project's), top (the
    // bench's module) and options, as a simulation configuration has them;
    // the condition in it that stops the firmware ("": none).
    SimConfig design;
    std::string stop;
    // The firmware: its sources, built by blit with `compiler` (C++ ones
    // with `cxx`); or a command of the project's own that makes `program`,
    // with {cflags} and {libs} put in.
    std::vector<std::string> sources, incdirs, defines, cflags, ldflags;
    std::string compiler = "cc", cxx = "c++";
    std::string build, program, args;
    std::vector<CosimWindow> registers;  // (none: where the project's register maps are)
    std::vector<CosimIrq> interrupts;
};
struct Cosims {
    std::vector<Cosim> configs;
    std::string active;
};
bool cosims_read(std::string_view json, Cosims* out, std::string* why);
std::string cosims_text(const Cosims& c);
inline constexpr NamedKind<Cosims> kCosims{{".blit/cosim.json"}, cosims_read, cosims_text};  // (the file itself: namedconfigs.hpp)
const Cosim* cosim_find(const Cosims& c, std::string_view name = {});  // ("": the active one, else the first; null: none)

// What of the project's own a run of it runs (as sim_config_runs has it).
std::string cosim_runs(const Cosim& c);

// ---------------------------------------------------------------- a module's ports

// A bus's signal, as blit's master names it, and the names a design has for
// it: without the bus's own prefix and an _i or _o at the end, a space
// between. `out`: driven by the design. `must`: with none, it is not the bus.
struct CosimSignal {
    std::string_view name, spelled;
    bool out = false, must = false;
};
struct CosimBus {
    std::string_view title;   // "AXI"
    std::string_view master;  // the module of blit_cosim.sv
    std::string_view address, data;  // the signals that say how wide they are
    std::span<const CosimSignal> signals;
};
std::span<const CosimBus> cosim_buses();

struct CosimPort {
    std::string name;
    u32 width = 1;
    bool known = true;  // (false: its range could not be worked out)
};
struct CosimPorts {
    const CosimBus* bus = nullptr;
    std::string prefix;                                    // "s_axi_"
    std::vector<std::pair<std::string_view, CosimPort>> signals;  // the bus's name for each, and the port
    std::vector<CosimPort> clocks, irqs, inputs, outputs;  // (inputs, outputs: the others)
    std::vector<std::pair<CosimPort, bool>> resets;        // (true: active high)
    u32 data = 32, address = 32;
    bool words = false, stalls = false;                    // Wishbone's: its address counts words; it has a stall
    const CosimPort* signal(std::string_view name) const;
};
// False: it has no bus blit knows as a slave's.
bool cosim_ports(const HdlModule& m, CosimPorts* out);

// The bench: the clock, the reset, the module and blit's master for its
// bus. It is the project's to change.
std::string cosim_bench(const HdlModule& m, const CosimPorts& p, const std::string& name);

// ---------------------------------------------------------------- the firmware's sources

// The functions of a C source that look like interrupt handlers (no
// arguments, isr, irq or handler in their names); whether it has a main;
// the addresses its macros give as bases, the likely first.
std::vector<std::string> cosim_handlers(std::string_view source);
bool cosim_has_main(std::string_view source);
std::vector<u64> cosim_bases(std::string_view source);
// Which handler each interrupt port is for, by its name (-1: none told).
std::vector<int> cosim_match(const std::vector<CosimPort>& irqs, const std::vector<std::string>& handlers);
// "0x40000000" or "0x40000000+0x1000" (or a range, "0x40000000-0x40000fff"),
// several with a comma between. A base alone: a page of 4 KB.
bool cosim_windows_read(std::string_view text, std::vector<CosimWindow>* out);
// Where a design's register maps are, one run of addresses each.
std::vector<CosimWindow> cosim_windows(const RegSpace& space);

// ---------------------------------------------------------------- a run

// The flags that put the calls of blit_cosim.c in the firmware, for a
// compiler by what its --version says.
std::string cosim_flags(std::string_view version);

struct CosimFile {
    std::string name, text;
};
// What a run needs written in its folder: blit's sources, the
// configuration's own C, the stop condition, the design's list, build.sh
// (both sides) and run.sh (both, or the design alone with the word
// "design" after the waves' path; the firmware is then the debugger's to
// start). `dir`: that folder, whole.
struct CosimRun {
    std::vector<CosimFile> files;
    std::string build, run;  // the scripts' paths
    std::string program;     // the firmware, built
    std::string waves;       // the dump the bench writes
};
// False, and why: a simulator that cannot (VHDL's), nothing to build.
bool cosim_run(const Cosim& c, const std::string& root, const std::string& dir, FileList design, const std::vector<CosimWindow>& windows, CosimRun* out, std::string* why);

// What the debugger said the design's time is, asked of blit_cosim_sync(), in picoseconds (0: not known).
extern const std::string_view kCosimSync;  // the expression it is asked
u64 cosim_time_read(std::string_view answer);
// A time as it is said: "215 ns", "1.25 us".
std::string cosim_time_text(u64 ps);

}  // namespace blit
