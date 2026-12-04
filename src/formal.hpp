#pragma once
// Formal runs (SymbiYosys's .sby files): their tasks, each a test in the
// Tests tab, and how a task's run went, read from the folder sby writes it
// in (its status file and its log).
#include <string>
#include <string_view>
#include <vector>

#include "tests.hpp"

namespace blit {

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
};
SbyOutcome sby_outcome(std::string_view status, std::string_view log);

}  // namespace blit
