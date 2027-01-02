#pragma once
// "Benchmark commands": commands timed against each other. Each has a few
// runs that are not timed (warm-up), then runs that are, the commands taking
// turns so that a machine that slows down slows them all. A run far from the
// others is marked an outlier, a command whose runs differ too much is
// marked noisy, and the commands are put in order by their medians, one said
// to be slower only beyond the noise (numberchange.hpp's rule).
// The results are written as hyperfine writes its own, so whatever reads
// those reads these, and hyperfine's are read here too. Those kept at
// earlier commits are set against a new run, so that a slowdown shows.
//
// The timing itself is a program apart (cmdbenchrun.cpp: blit
// --bench-commands), run in the build's terminal by appcmdbench.cpp; all
// else here is pure (tests/cmdbench_test.cpp).
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct FeedMetric;  // (runfeed.hpp)

// What a benchmark is asked to do.
struct CmdBenchPlan {
    std::vector<std::string> commands;  // each run by sh
    u32 warmup = 3;                     // runs of each that are not timed
    u32 runs = 10;                      // the fewest timed runs of each
    double seconds = 3;                 // and more of them, until they took this long
    std::string out;                    // the file its results are written to ("": none)
};

// A command's timed runs.
struct CmdTimes {
    std::string command;
    std::vector<double> times;     // each run's, in seconds, in the order they ran
    double user = -1, system = -1; // the CPU time of a run, on average (-1: not known)
};

struct CmdBench {
    std::vector<CmdTimes> commands;  // in the order they were given
    i32 warmup = -1;                 // (-1: not known: hyperfine does not write it)
    double shell = -1;               // how long sh takes to run nothing (-1: not known)
};

// The arguments after `blit --bench-commands`; false with why.
bool cmdbench_args(const std::vector<std::string>& args, CmdBenchPlan* plan, std::string* why);
// The arguments that say it.
std::vector<std::string> cmdbench_argv(const CmdBenchPlan& plan);

// The timed runs a command is to have, by how long one of its takes.
u32 cmdbench_runs(const CmdBenchPlan& plan, double one);
// Whose turn it is: the command with the smallest part of its runs done (the
// first of several); -1: all are.
int cmdbench_next(const std::vector<u32>& done, const std::vector<u32>& wanted);

// What a command's runs say.
struct CmdStats {
    double median = 0, mean = 0, low = 0, high = 0;
    double spread = 0;             // their standard deviation, as a part of the mean
    std::vector<size_t> outliers;  // the runs far from the rest (from 0)
    bool noisy = false;            // they differ too much for a small change to show
    bool cold = false;             // the first run is the only outlier, and a slow one: a cache was filling
};
CmdStats cmdbench_stats(const std::vector<double>& times);

// A command against another.
struct CmdAgainst {
    double ratio = 1;  // its median over the other's
    double p = 1;      // how likely the two are the same (1: too few runs to say)
    bool few = false;  // too few runs to be sure
    int verdict = 0;   // 1 slower, -1 faster, 0 not told apart
};
// (together: timed in turn, in one benchmark, and too few runs tell nothing;
// else at two times, by numberchange.hpp's rule: the difference has to be
// more than twice what either's runs usually vary by, and that of too few
// runs more than their means may be off by.)
CmdAgainst cmdbench_against(const CmdTimes& a, const CmdTimes& other, bool together);

// The commands, fastest first, each against the fastest.
struct CmdRank {
    size_t at = 0;  // in CmdBench::commands
    CmdStats stats;
    CmdAgainst against;
};
std::vector<CmdRank> cmdbench_rank(const CmdBench& b);

// The commands' medians as numbers kept at a commit ("bench: make"), each
// with its runs, for "What changed" to tell them by as the page does.
std::vector<FeedMetric> cmdbench_metrics(const CmdBench& b);

// Results as hyperfine writes them (--export-json), and read back; false:
// they are not such results.
std::string cmdbench_json(const CmdBench& b);
bool cmdbench_read(std::string_view text, CmdBench* b);

// Results kept: when and at which commit, from the file's name
// ("2026-12-22-140205-1a2b3c4d5e+dirty.json"; false: not so named).
struct CmdBenchKept {
    std::string when;    // "2026-12-22 14:02"
    std::string commit;  // "" in no commit
    bool dirty = false;  // changes not committed
    std::string power;   // the machine's power state then
    CmdBench bench;
};
bool cmdbench_kept_name(std::string_view file, CmdBenchKept* k);

// A command of `now` against the same one at an earlier commit.
struct CmdSince {
    size_t command = 0;  // in now's
    size_t kept = 0;     // in `kept`
    double was = 0;      // its median then
    CmdAgainst against;  // now against then
};
// Each command's earlier results: `kept` is newest first, and the newest of
// each commit counts (a commit and the changes on top of it are two), but
// not the state `now` is of; ten of each command at most.
std::vector<CmdSince> cmdbench_since(const CmdBenchKept& now, const std::vector<CmdBenchKept>& kept);

// A time as it is read: "812 µs", "12.3 ms", "1.234 s".
std::string cmdbench_time(double seconds);
// The outcome in one line; *slower: a command is slower than at the commit before.
std::string cmdbench_headline(const CmdBenchKept& now, const std::vector<CmdBenchKept>& kept, bool* slower = nullptr);
// The whole of it, as a page of Markdown; and the table the terminal shows.
std::string cmdbench_report(const CmdBenchKept& now, const std::vector<CmdBenchKept>& kept);
std::string cmdbench_table(const CmdBench& b);

// blit --bench-commands [--warmup N] [--runs N] [--seconds S]
// [--export-json FILE] -- COMMAND...: the commands timed, how far it has got
// said as Ninja says it (the status bar shows it), the table at the end.
// 0, or 1 if a command failed or could not be run.
int cmdbench_main(int argc, char** argv);

}  // namespace blit
