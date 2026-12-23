#pragma once
// Assertions against seeds in one grid (appsvmatrix.cpp shows it): what
// each job of a regression says of each assertion (svchecks.hpp) put in
// rows, an assertion each, with a cell for each job: failed, only warned
// of, held (and how often it was triggered), never triggered, or not said.
// Those that failed come first, then those no seed ever triggered. Also
// what a results file that blit did not write is a run of: its test and
// its seed, from its name, its folder and what its log says. Knows no
// window and no simulator by name.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "svchecks.hpp"
#include "svregress.hpp"

namespace blit {

struct CheckCell {
    enum State : u8 {
        kNone,    // the job has no results (yet)
        kUnsaid,  // nothing says whether it was triggered: it did not fail
        kHeld,
        kNever,
        kWarned,
        kFailed,
    } state = kNone;
    bool named = false;  // the job's results name the assertion
    u32 count = 0;  // the failures, the warnings, or the times it was triggered
    u32 at = 0;     // its first failure's line in the job's log (0: not there)
    std::string time, message;  // its first failure's
};

struct CheckRow {
    AssertRow what;  // its name, path and place (its counts are the cells')
    std::vector<CheckCell> cells;
    u32 failed = 0, warned = 0, held = 0, never = 0;  // in how many jobs
    // Never triggered in any job that says so, and held or failed in none.
    bool untriggered() const { return never > 0 && !held && !failed && !warned; }
};

struct CheckMatrix {
    std::vector<CheckRow> rows;
    u32 failed = 0, untriggered = 0;  // rows
};

// The grid of the jobs' results (null: a job without any).
CheckMatrix check_matrix(const std::vector<const CheckResults*>& jobs);

// Its count in a cell: "", "7", "1.2k", "35k", "4M".
std::string cell_count(u32 n);

// A results file as a job, `path` from the folder's: "uart/seed_7/run.log"
// is uart with the seed 7, unless the log says another (+UVM_TESTNAME=,
// -sv_seed, +ntb_random_seed=, ...).
RegressJob results_job(const std::string& path, std::string_view text);
// The files of one folder (their names, and the folders from the one opened
// before them) as jobs: all one run's, or, where they are logs of several
// tests or seeds, a job for each of those. Each job's files, its log first.
struct ResultsJob {
    RegressJob job;
    std::vector<size_t> files;
};
std::vector<ResultsJob> results_jobs(const std::vector<std::string>& paths, const std::vector<std::string>& texts);

}  // namespace blit
