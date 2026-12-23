#pragma once
// Regressions (appsv.cpp runs them): a regression file says which tests
// run, with which seeds, in which simulation configurations (svconfig.hpp),
// on how many workers at once, and where (a farm's submit command). Each
// test × seed × configuration is a job; a job's log says how it went (the
// simulator's exit status, UVM's report, the usual words for a failure),
// and its first error, made general (numbers, hex, paths, times and seeds
// masked), is what its failure is grouped by. A run is kept as JSON in the
// project's .blit/regress/, and two runs compared job by job. Knows no
// window and runs nothing.
//
// The file is JSON or YAML (the plain part of YAML: maps and lists, by
// indentation or in brackets, scalars quoted or not, # comments):
//
//   name: nightly
//   workers: 4
//   configs: [questa, vcs]        # none: the active configuration
//   seeds: [1, 2]                 # or "count: 5", that many seeds made up
//   timeout: 600                  # seconds a job may take
//   submit: "bsub -I -q normal {cmd}"
//   tests:
//     - uart_smoke
//     - name: uart_stress
//       seeds: [7, 11, 13]
//       plusargs: [+BURST=16]
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// The plain part of YAML as JSON text (false, and why, where it is not that).
bool yaml_json(std::string_view yaml, std::string* json, std::string* why);

struct RegressTest {
    std::string name;
    std::vector<std::string> seeds, plusargs, configs;
    u32 count = 0;
};

struct RegressSpec {
    std::string name;
    std::vector<RegressTest> tests;
    std::vector<std::string> configs, seeds;
    u32 count = 0, workers = 0, timeout = 0;
    std::string submit;
};

// A regression file read (yaml: it is YAML, not JSON); false and why.
bool regress_read(std::string_view text, bool yaml, RegressSpec* out, std::string* why);

enum class JobState : u8 { kWaiting, kRunning, kPassed, kFailed, kStopped };

struct RegressJob {
    std::string id;  // "uart_smoke.7.questa": its log's name, and what two runs are compared by
    std::string test, seed, config;
    std::vector<std::string> plusargs;
    JobState state = JobState::kWaiting;
    int status = 0;          // the exit status
    double seconds = 0;
    std::string error;       // its first error's line, as the log has it
    u32 error_line = 0;      // (its line in the log, from 1)
    std::string cause;       // that line made general (regress_cause)
    std::string log;         // its log's whole path
};

// The jobs: each test, for each of its seeds (its own, else the file's;
// `count` made up from `base`, the same for the same base), in each
// configuration (its own, the file's, else `active`).
std::vector<RegressJob> regress_jobs(const RegressSpec& s, const std::string& active, u64 base);

// What a job's log and exit status say: passed or failed, and the first
// error. Failed: a status other than 0, UVM_ERROR or UVM_FATAL reported
// (UVM's summary's counts, else the lines), or a simulator's error or
// fatal line (Questa's "** Error", Xcelium's "*E,", VCS's "Error-[",
// Verilator's "%Error", "$fatal", "TEST FAILED", "Assertion failed", GHDL's
// "(assertion error)"), or an alert of OSVVM's or UVVM's, unless their
// report at its end says that the test passed (alerts it expected).
struct LogVerdict {
    bool passed = true;
    std::string error;
    u32 line = 0;
    u32 errors = 0, fatals = 0, warnings = 0;
};
LogVerdict regress_judge(std::string_view log, int status);

// A failure's first error made general, for grouping: UVM's place and time
// and component left off (its id and message kept), and in what is left,
// hex, numbers, paths and times as <h>, <n>, <path> and <t>.
std::string regress_cause(std::string_view error);

// The failures grouped by cause, the largest group first: each the cause and its jobs (indexes).
std::vector<std::pair<std::string, std::vector<size_t>>> regress_clusters(const std::vector<RegressJob>& jobs);

// A run as kept (JSON), and read back.
struct RegressRun {
    std::string name, file, started;  // its regression's name and file; when it started ("2026-12-07 09:30:12")
    double seconds = 0;
    std::vector<RegressJob> jobs;
};
std::string regress_run_json(const RegressRun& r);
bool regress_run_read(std::string_view json, RegressRun* out);

// Two runs compared, job by job (by id): what failed now and passed then,
// what passed now and failed then, what fails in both, and the jobs only
// one of them has.
struct RegressDiff {
    std::vector<std::string> broke, fixed, still, added, gone;
};
RegressDiff regress_compare(const RegressRun& was, const RegressRun& now);

std::string_view job_state_name(JobState s);

}  // namespace blit
