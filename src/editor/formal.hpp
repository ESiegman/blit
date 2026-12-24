#pragma once
// Formal runs (SymbiYosys's .sby files, EQY's .eqy equivalence checks): the
// tools that run them (formal_tools: a row each), their tasks, each a test
// in the Tests tab, and how a task's run went, read from the folder the tool
// writes it in. SymbiYosys's are read here (its status file and its log),
// EQY's in eqycheck.hpp.
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "tests.hpp"

namespace blit {

struct Wave;
struct WaveFirst;  // (waveview.hpp)

// An .sby file's [tasks] (none: one run of the file as it is) and its
// [files] (as written there: where the properties' paths are found).
struct SbyFile {
    std::vector<std::string> tasks;
    std::vector<std::string> files;
};
SbyFile sby_read(std::string_view text);

// The folder a task's run is written in: "name_task" beside the file
// ("name" for a file without tasks).
std::string sby_workdir(std::string_view sby_path, std::string_view task);

// A property that failed (or a cover that was reached, cover = true):
// where it is, as the log names the file, and the step.
struct SbyProperty {
    std::string file;
    unsigned line = 0, col = 0;
    std::string name;
    int step = -1;
    bool cover = false;
    std::string said = {};  // the problem in the tool's own terms ("": an assertion that failed)
};
// How a task's run went: PASS, FAIL, ERROR, UNKNOWN or TIMEOUT (the status
// file's first word; else the log's DONE line), as a Tests tab result, with
// the failed properties and the counterexample's trace (as the log names
// it: relative to the folder sby ran in, or to the task's folder).
struct SbyOutcome {
    std::string status;
    TestCase::Result result = TestCase::kNotRun;
    std::string message;
    std::vector<SbyProperty> failed;
    std::vector<std::string> traces;
    std::vector<std::string> trace_names;  // what each is of, where there may be several to choose from (else empty)
};
SbyOutcome sby_outcome(std::string_view status, std::string_view log);

// A file of a run's (its path from the folder the tool ran in), at most
// `most` bytes of it: "" if it is not there.
using FormalRead = std::function<std::string(const std::string& path, u64 most)>;

// A tool whose files are listed as tests and run in their folder, as
// "PROGRAM -f FILE TASK...". Another one is a row of formal_tools().
struct FormalTool {
    std::string_view ends;     // its files' names end with this
    std::string_view program;
    std::string_view what;     // its runs, said of when the program is missing ("the formal runs")
    SbyFile (*read)(std::string_view text);
    std::string (*workdir)(std::string_view file, std::string_view task);  // where a run is written, from the folder it ran in
    std::vector<std::string> results;  // the files in there that say how it went (taken away before a run, so that one that never started is not read as the last)
    SbyOutcome (*outcome)(const std::string& workdir, const FormalRead& read);
    // What a trace of it shows first: its rows and the cursor's time (null:
    // every signal, the cursor at the end, the step that failed).
    WaveFirst (*first)(const Wave& w);
};
std::span<const FormalTool> formal_tools();
const FormalTool* formal_tool(std::string_view file);  // (null: not one's)

}  // namespace blit
