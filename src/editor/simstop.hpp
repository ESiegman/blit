#pragma once
// Stopping a simulation at a line, whichever simulator runs it: which can
// and how (a table), where a step goes to next, what the simulators answer
// read, and a signal's value as the Debug tab shows it. Pure: starts no
// program (simdrive.hpp does) and knows no window.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "simprobe.hpp"
#include "svconfig.hpp"

namespace blit {

// How a simulator is stopped.
enum class SimWay : u8 {
    kNone,    // it cannot be
    kVpi,     // blit's calls in the sources (simprobe.hpp), through VPI
    kDpi,     // the same through DPI
    kGhdl,    // GHDL's own debugger of its interpreter
    kVivado,  // Vivado's simulator's Tcl console
};
struct SimStopper {
    std::string_view tool;  // svconfig.hpp's name
    SimWay way = SimWay::kNone;
    std::string_view macros;   // those its compiler defines itself, a space between
    std::string_view options;  // its compiler's, for the calls and what they read
    std::string_view why;      // kNone: why not
};
const std::vector<SimStopper>& sim_stoppers();
// The configuration's. Null, and why: it cannot stop at a line (its
// simulator, or a command of the project's own), with those that can.
const SimStopper* sim_stopper(const SimConfig& c, std::string* why);

// A statement of an instance (or a generate's block in it): "tb.dut", "tb.lane[1]".
struct SimPlace {
    u32 site = 0;
    std::string scope;
    bool operator==(const SimPlace&) const = default;
};
struct SimLocal {
    std::string name, value;  // as the simulator said it
};
struct SimStop {
    SimPlace at;
    std::vector<SimPlace> from;  // a function's or a task's callers, the nearest first
    std::vector<SimLocal> locals;
    u64 time = 0;
    int precision = -12;  // time counts 10^this seconds
    const SimPlace& process() const { return from.empty() ? at : from.back(); }
};
std::string sim_time_text(u64 time, int precision);  // "12.5 ns"
u64 sim_time_ps(u64 time, int precision);

enum class SimGo : u8 { kContinue, kNext, kIn, kOut, kClock };
// What a step from a stop goes on to: the statements to stop at, and which
// of the stops there is the one.
struct SimStep {
    SimGo go = SimGo::kContinue;
    SimStop from;
    bool every = false;       // (any statement: `sites` says nothing)
    std::vector<u32> sites;
    // A clock's: the instance the process must be of ("" any), as it was
    // asked in the process's own, one around it or anywhere.
    std::string scope;
    std::string why;  // it cannot be done
};
SimStep sim_step(const ProbeDesign& d, SimGo go, const SimStop& from);
// Whether the step has got there. A process that waits for a reset too is at
// its clock's edge if the clock has the level that edge leaves: `level`
// gives a signal's of the place's scope (-1: not known).
bool sim_arrived(const ProbeDesign& d, const SimStep& s, const SimStop& now, const std::function<int(const std::string& scope, const std::string& signal)>& level);
// The edge that is a process's clock, of those it waits for (null: none).
const ProbeOwner::Edge* sim_clock(const ProbeOwner& o);

// A signal, a parameter, an instance, as a simulator lists it.
struct SimObject {
    enum class Kind : u8 { kSignal, kParameter, kArray, kInstance, kBlock };
    Kind kind = Kind::kSignal;
    std::string name, type;
    int size = 0, left = 0, right = 0;
    // b0101xz (bits), r1.5, s"text", t (as it is shown), "" none
    std::string value;
};
// "8'h2a (42)", "RUN (1)", "x", "-3".
std::string sim_value_text(std::string_view value, bool is_signed, std::string_view named);
// The value's number (false: it has none, or an x or a z in it).
bool sim_value_number(std::string_view value, u64* out);
bool sim_signed_type(std::string_view type);

// ---- blit_simdbg.c's lines
bool simdbg_object(std::string_view line, SimObject* out);
// A line of a stop taken into `stop`; true: it was the last.
bool simdbg_stop(std::string_view line, SimStop* stop);
std::string simdbg_sites(const ProbeDesign& d);  // its file `sites`

// ---- GHDL's debugger's answers (paths as "tb.dut.p0")
struct GhdlSignal {
    u32 index = 0;
    std::string scope, name, way, value;  // way: "sig", "in", "out"
};
// Whether what it said so far ends with its prompt, which is taken off.
bool ghdl_prompt(std::string* said);
// Where it stopped (false: it did not), and what the design said before.
bool ghdl_stopped(std::string_view said, std::string* output, std::string* file, u32* line, u32* col);
std::vector<GhdlSignal> ghdl_signals(std::string_view said);
struct GhdlProcess {
    std::string path, file;
    u32 line = 0, col = 0;
};
std::vector<GhdlProcess> ghdl_processes(std::string_view said);
bool ghdl_time(std::string_view said, u64* fs);
// What `print` said: the value, or false and why there is none.
bool ghdl_value(std::string_view said, std::string* value, std::string* why);
std::vector<SimLocal> ghdl_locals(std::string_view said);  // (each one's type in place of its value)
std::string ghdl_path(std::string_view path);

// ---- Vivado's simulator's
bool xsim_stopped(std::string_view said, std::string* file, u32* line);
bool xsim_time(std::string_view said, u64* ps);  // current_time's "15 ns"
bool xsim_process(std::string_view scope);  // whether a scope's name is a process's, not an instance's
std::string xsim_value(std::string_view said);   // get_value -radix bin's, as SimObject::value

}  // namespace blit
