#pragma once
// "Run the test many times": one test run again and again, one at a time,
// many at once or recorded by rr, to find a failure that comes once in a
// while (a race, a deadlock, a test that depends on its neighbours). Here is
// what needs no window: what the user asked for as a line of text, the
// scripts that make the runs (sh, so that they run on any machine blit
// does), how each test framework is given a seed, the failures they write
// down, the page that shows them, and all of it as it is kept with the
// finished run. appteststress.cpp runs it.
//
// Every run has a number and a seed from it, a folder of its own (TMPDIR and
// the like name it), and a mark in its environment (BLIT_STRESS) by which it
// and whatever it started are found and ended, wherever they went.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "tests.hpp"

namespace blit {

// What is asked for, as one line: "1000 runs, 1 a core, 60 s each, stop at
// first failure"; "100 runs, one at a time, under rr, 60 s each, ...".
struct StressAsk {
    u32 runs = 1000;
    u32 at_once = 1;       // runs at once ...
    bool per_core = true;  // ... for each core of the machine that runs them
    u32 busy = 0;          // processes that only keep a core busy, beside them
    u32 seconds = 60;      // a run still going after this long has failed
    bool first = true;     // stop at first failure, else count them all
    bool rr = false;       // each recorded by rr, its chaos mode on (threads scheduled at random): the failing ones' recordings kept
};
std::string stress_ask_text(const StressAsk& a);
// The line read, its parts in any order, what it leaves out as `out` was.
// False: *why says what could not be read.
bool stress_ask_read(std::string_view text, StressAsk* out, std::string* why);

// The three ways that one question offers.
enum class StressWay : u8 { kOne, kMany, kRr };
StressWay stress_way(const StressAsk& a);
// The question answered by such a line: what it leaves out is as in the way
// it names ("8 at once", "under rr"), or where it names none as in the first
// of those offered.
bool stress_answer_read(std::string_view text, const std::vector<StressAsk>& offered, StressAsk* out, std::string* why);

// Seeds are 1 to this (GoogleTest takes no larger).
inline constexpr u32 kStressSeeds = 99999;
// What each framework calls its seed: arguments of the test's program
// ("Catch2"; a CTest test's program by the framework in it), and the
// environment every run has. `seed` is the shell's word for it, or a number.
std::vector<std::string> stress_seed_args(std::string_view framework, const std::string& seed);
std::vector<std::string> stress_seed_env(const std::string& seed);
// The pytest plugin (blit_seed.py, -p blit_seed) that seeds what pytest's
// tests draw from: random, numpy, Hypothesis, pytest-randomly.
extern const std::string_view kStressPytest;

// The folder each run has to itself, as a word of its command in sh.
inline constexpr std::string_view kRunFolder = "\"$BLIT_RUN_DIR\"";
// What a program is started with for rr to record it, in sh (with StressAsk::rr).
inline constexpr std::string_view kRrRecord = "rr record --chaos -o \"$BLIT_RR_TRACE\" ";

// A CTestTestfile.cmake with these CTest tests alone, each its command with
// `args` after it and the properties that say how it is judged: ctest, run
// on a copy in each run's folder, writes nothing in the build folder (where
// two of it would spoil each other's), and judges as it always does.
std::string stress_ctest_file(const std::vector<const TestCase*>& tests, const std::vector<std::string>& args);

struct StressPlan {
    std::string dir;    // the folder of all of it, where the runs are, as that machine names it
    std::string mark;   // the processes' (one word, no other stress run's)
    StressAsk ask;
    u32 seed = 1;       // the first run's; the next one's is one more
    bool same = false;  // every run has that seed
    bool show = false;  // (one run: its output to the terminal too)
    std::string command;        // one run's, in sh (its seed $BLIT_TEST_SEED, its folder kRunFolder)
    std::string before, after;  // run once each, around them all ("": nothing)
    // With ask.rr: where the failing runs' recordings are put, as that
    // machine names it, and what each one's name begins with (one word).
    std::string rr_dir, rr_name;
};
// The most recordings that the failing runs of one such run leave: the first ones'.
inline constexpr u32 kRrMost = 5;
// The scripts: name and text, to be written in plan.dir. "run.sh" makes the
// runs, exit status 0 once it has, whatever they found (with plan.show, if
// none failed); "sweep.sh" ends whatever is left of
// them (run.sh does so itself; for one that was killed).
std::vector<std::pair<std::string, std::string>> stress_files(const StressPlan& plan);

// How far it is, as run.sh says it to the terminal (an OSC sequence, by way
// of BuildScan) and leaves it in the file "sum" as it ends. Where none was
// made, why is in the file "why".
struct StressCount {
    u32 ended = 0, failed = 0;
    u32 at_once = 0;      // (as many as it makes: a machine's cores counted)
    u32 seconds = 0;      // since the first began
    char how = 'r';       // 'r' running, 'd' done, 's' stopped by the user, 'b' `before` failed, 'n' rr cannot record there
};
bool stress_count_read(std::string_view text, StressCount* out);

struct StressFailure {
    u32 run = 0, seed = 0;
    int code = 0;          // its exit status; -1: still going when its time was up
    std::string output;    // what it said (its start and its end, when long)
    std::string message;   // the failure in one line, by the first of the frameworks' forms found in it
    std::string where;     // "file:line" it names (empty: none)
    std::string recording;  // rr's of that run: its folder's name ("": none was kept)
};
// The file "report" run.sh adds each failure to, as far as it is written.
std::vector<StressFailure> stress_report_read(std::string_view text);
// The failure's line in a test's output, whatever framework or sanitizer
// wrote it, and the place it names.
void stress_message(std::string_view output, int code, std::string* message, std::string* where);
// The failures (their indexes) by what caused them, the commonest cause
// first: the same message by the rule a regression's are grouped by
// (failurecause.hpp), at the same line of a file of the same name.
std::vector<std::vector<size_t>> stress_groups(const std::vector<StressFailure>& failures);

// The share of runs that fail, as a run of `ended` can tell: between these
// two, 95 times in 100 (Wilson's interval).
std::pair<double, double> stress_rate(u32 failed, u32 ended);

struct StressPageRow {
    int failure = -1;  // the line is this failure's
};
struct StressPage {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<StressPageRow> rows;  // a line each
};
struct StressState {
    std::string name;      // the test's
    StressAsk ask;
    u32 seed = 0;          // (every run's, where they are all the same; else 0)
    StressCount count;
    std::vector<StressFailure> failures;
    std::vector<std::pair<u32, std::string>> again;  // (a failure's run, and how it went when run once more)
    std::string why;       // (none was made: what was said of it)
};
StressPage stress_page(const StressState& s);
// The same as text alone, without the keys, then what the first failure of
// each cause said: a finished run's output, as Recent runs keeps it.
std::string stress_log(const StressState& s);
// In one line: "9 of 1000 runs failed (0.9%)", "1000 runs passed".
std::string stress_sum(const StressCount& c);

// Such a run as it is kept with the finished run (JSON, with a version), to
// be shown and its failures run again, debugged or replayed after a restart.
struct StressKept {
    StressState state;
    u32 seed = 1;                       // the first run's
    bool same = false;                  // (every run's)
    std::string framework;              // whose seed it takes (stress_seed_args)
    std::vector<std::string> tests;     // the tests, by test_result_key() ...
    std::vector<std::string> program;   // ... or the program that is no test, and its arguments
    std::string cwd;                    // (where that one runs)
};
// (failures: with them and the counts; else how it was run alone. Of what
// they said, 4 MB is kept: the first ones'.)
std::string stress_kept_json(const StressKept& k, bool failures);
bool stress_kept_read(std::string_view json, StressKept* out, std::string* why);

}  // namespace blit
