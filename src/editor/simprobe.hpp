#pragma once
// A SystemVerilog design made one that can be stopped at a line, by any
// simulator: a call of blit's put before each statement of its sources (as
// their compiler sees them: svpre.hpp), which the simulator makes as it gets
// there (simdbg/blit_simdbg.c is what it calls). No simulator's own debugger is
// needed, only a way to call C: DPI, or VPI where there is none. What
// each call is of (its file and line, the process, function or task it is
// in, the variables in sight there) is kept in a ProbeDesign, with what
// the debugger shows of the modules. Knows no simulator and no window.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "svpre.hpp"

namespace blit {

// A process, or a function or a task.
struct ProbeOwner {
    enum class Kind : u8 { kProcess, kAssign, kFunction, kTask };
    Kind kind = Kind::kProcess;
    std::string name;    // a function's or a task's; a process's block's, where it has a name
    std::string shown;   // "always_ff @(posedge clk)"
    std::string module;  // it is in ("" none: a class's outside any)
    u32 file = 0, line = 0;
    u32 first = 0;       // its first site
    u32 clocked = ~0u;   // the site it is first at after an edge it waits for (~0: it waits for none)
    struct Edge {
        std::string signal;
        bool rising = true;
    };
    std::vector<Edge> edges;  // what a process waits for, clocks and resets alike
    bool sub() const { return kind == Kind::kFunction || kind == Kind::kTask; }
};

struct ProbeLocal {
    std::string name, type;
    bool bits = false;  // (a vector; else shown as the simulator's %p does)
};

// A statement: before it the simulation can stop. Its number is its place in ProbeDesign::sites.
struct ProbeSite {
    u32 file = 0, line = 0, last = 0, col = 0;  // (last: the line it ends on, an if's or a loop's the one its condition does)
    u32 owner = 0;
    std::vector<ProbeLocal> locals;
    std::vector<u32> calls;  // the owners it calls
};

struct ProbeModule {
    std::string name;
    u32 file = 0, line = 0;
    std::vector<std::pair<std::string, std::string>> ports;  // name, direction
    std::vector<std::string> parameters;
    struct Instance {
        std::string name, type;
        u32 line = 0;
    };
    std::vector<Instance> instances;
    const Instance* instance(std::string_view name) const;  // (null: none of that name)
    std::map<std::string, std::string> types;                // its signals declared with a type of the design's
    std::map<std::string, std::vector<std::pair<u64, std::string>>> enums;  // the types that name their values
};

struct ProbeDesign {
    std::vector<std::string> files;
    std::vector<ProbeSite> sites;
    std::vector<ProbeOwner> owners;
    std::vector<ProbeModule> modules;

    const ProbeModule* module(std::string_view name) const;
    // What a signal of that module calls the value it has ("" nothing: it is not an enumeration's).
    std::string_view named(const ProbeModule& m, const std::string& signal, u64 value) const;
    // Where a breakpoint on a line of a file stops: the statement that
    // starts on it, else the innermost it is part of, else the next in the
    // same process, function or module. -1: none; `why` says it.
    i64 at(std::string_view path, u32 line, std::string* why) const;
    // Every site that starts on the line `at` found.
    std::vector<u32> beside(u32 site) const;
    // The module an instance's path is of ("tb.dut", "tb.gen[0].u"), and the line it
    // is instanced on in the one above (0: the top, or not known). Null: not known.
    const ProbeModule* of(std::string_view path, const std::string& top, u32* line = nullptr) const;
};

struct ProbeSource {
    std::string path;
    SvPre read;
    bool left = false;     // not to be written in: given to the simulator as it is
    std::string why;       // (and why)
    bool assigns = true;   // (its continuous assignments stopped at too)
    std::string text;      // made: the source with the calls in it
};

// How the calls are made.
enum class ProbeCall : u8 { kDpi, kVpi };

// The sources written with their calls, together (a function a constant is
// made with gets none, wherever it is called). A source that cannot be
// read as statements is left.
// `waves`: the module that is told to dump all of the design, and to where ("": none is).
struct ProbeWaves {
    std::string top, file;
};
void sv_probe(std::vector<ProbeSource>* sources, ProbeCall call, ProbeDesign* out, const ProbeWaves& waves = {});

// VHDL's: the same of its sources, nothing written in them (its simulators
// that can be stopped have a debugger of their own). Names are in lower case.
struct ProbeText {
    std::string path, text;
};
void vhdl_probe(const std::vector<ProbeText>& sources, ProbeDesign* out);

// The package a design of ProbeCall::kDpi needs compiled before it.
std::string_view probe_package();

}  // namespace blit
