#pragma once
// A simulation's log read (appsv.cpp shows it): each line's severity (UVM's
// UVM_INFO, UVM_WARNING, UVM_ERROR and UVM_FATAL, and the simulators' own
// errors and warnings), the place in the sources it names (UVM's
// file(line), Questa's tb.sv(12), Verilator's tb.sv:12, Xcelium's
// (./tb.sv,12), VCS's "tb.sv", 12), its time, and UVM's component and id;
// a log made ready to be compared with another (its times, seeds, dates and
// run times masked); and the assertions a run's output says failed (or
// passed), each assertion's failures counted, with when it first failed.
// Knows no window.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

enum class LogSev : u8 { kNone, kInfo, kWarning, kError, kFatal };

struct LogLine {
    LogSev sev = LogSev::kNone;
    bool uvm = false;          // a UVM report's line
    std::string file;          // as written ("" none)
    u32 line = 0;
    std::string time;          // as written: "100", "50 ns" ("" none)
    std::string component, id; // UVM's
};
LogLine log_line(std::string_view line);

// What a line says of how the run goes: the one place that knows the marks
// of UVM, the simulators and VHDL's libraries. The log's view colours by it
// (log_line), and a regression's verdict counts by it (svregress.hpp).
struct LogMark {
    enum Kind : u8 {
        kLine,    // a line of its own
        kCount,   // UVM's summary's ("UVM_ERROR :    2"), a severity only where it counts some
        kAlert,   // OSVVM's or UVVM's alert, which a test may expect: its end then says that it passed
        kPassed,  // the library's report at the end: the test passed,
        kFailed,  // or failed
    };
    LogSev sev = LogSev::kNone;
    Kind kind = kLine;
    bool test_failed = false;  // (an error only because it says "TEST FAILED", whatever it was printed with)
};
LogMark log_mark(std::string_view line);
std::string_view log_sev_name(LogSev s);  // "info", "warning", "error", "fatal"

// A place in the sources a line names: tb.sv(12), tb.sv:12, (./tb.sv,12),
// "tb.sv", 12 (a source's name ends .sv .svh .v .vh .vhd .vhdl .c .cc .cpp
// .h). False if none.
bool log_place(std::string_view line, std::string* file, u32* at);

// A log with what differs from run to run masked, a line at a time: the
// times (@ 100, 50 ns, Time: 50 ns), the seeds, the date and the clock,
// and the run times and memory a simulator reports at its end.
std::string log_masked(std::string_view text);

// The assertions a run's output speaks of.
struct AssertRow {
    std::string name;   // its label: a_valid
    std::string path;   // its scope in the design: tb.dut.a_valid ("" not said)
    std::string file;   // its place, as written
    u32 line = 0;
    u32 last = 0;       // its statement's last line, where that is another (its $error's line is what a failure may say)
    u32 fails = 0, passes = 0;
    u32 warns = 0;         // failures that are only warnings
    bool counted = false;  // the tool says how often it held after being triggered (passes; 0: never triggered)
    bool cover = false;    // a cover, whose passes are its hits
    bool every = false;    // path stands for every instance (Verilator's "tb.u*.a_valid"): the counts are of all
    bool worded = false;   // named by its scope (path) and its message (name): it has no place in the sources
    u32 at = 0;            // the output's line of its first failure (from 1; 0: none)
    std::vector<std::string> times;  // each failure's time, as written ("50 ns", "50")
    std::string message;             // its first failure's message
};
// Verilator's "%Error: tb.sv:12: Assertion failed in TOP.tb.a_valid",
// Questa's "** Error: ..." with "Time: ... Scope: ... File: ... Line: ..."
// under it, GHDL's "tb.vhd:12:5:@50ns:(assertion error): ...", Xcelium's "*E,ASRTST
// (./tb.sv,12): (time 50 NS) Assertion tb.a_valid has failed", VCS's
// "\"tb.sv\", 12: tb.a_valid: started at 30ns failed at 50ns" (and its
// "succeeded"), and $error's "ERROR: tb.sv:12: ..." with "Time: ..." under
// it (Icarus). In the order each first failed (those that never did last).
// The counts a simulator prints at its end are svchecks.hpp's.
std::vector<AssertRow> assert_rows(std::string_view output);

}  // namespace blit
