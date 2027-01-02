#pragma once
// Benchmark results, read from what the tools write: Google Benchmark's
// JSON (--benchmark_format=json, --benchmark_out), hyperfine's
// --export-json, pytest-benchmark's --benchmark-json, and blit's own
// bench tool's JSONL (bench/run.sh: a line a case, or a measure of a file's,
// its timings' means; a file with "before" and "after" sides is two runs). Two runs compared,
// each benchmark's change said only where it is beyond the noise, by the
// rule every comparison by commit has (numberchange.hpp): a Mann-Whitney U
// test where both have each run's time (as Google Benchmark's compare.py
// does) and more than such runs vary by, else a band from their spread.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct FeedMetric;  // (runfeed.hpp)

struct BenchRow {
    BenchRow() = default;
    BenchRow(std::string called, std::string in) : name(std::move(called)), unit(std::move(in)) {}
    std::string name;
    std::string unit;              // "ns", "us", "ms", "s", or the tool's own
    double value = 0;              // its mean, in unit
    double stddev = -1;            // (-1: not known)
    u32 n = 0;                     // the runs it is of (0: not known)
    std::vector<double> samples;   // each run's, in unit (empty: not known)
};

struct BenchRun {
    std::string tool;  // "google benchmark", "hyperfine", "pytest-benchmark", "blit bench"
    std::vector<BenchRow> rows;
    std::vector<std::string> failed;  // the benchmarks that said they failed, each once: they have no row, as their times are none
};

// What a file says (several runs where it holds several: blit's bench
// tool's sides, before first). False, with why, if it is none of those.
bool bench_read(std::string_view text, std::vector<BenchRun>* runs, std::vector<std::string>* names, std::string* why);

struct BenchChange {
    std::string name, unit;
    double base = 0, now = 0;  // means (NaN: missing on that side)
    double change = 0;         // (now - base) / base, as a fraction
    int verdict = 0;           // -1 faster, 1 slower, 0 within the noise (or not comparable)
    std::string how;           // "U p=0.003", "U p=0.003, band 9.1%", "band 2.1%", "only in the base", ...
};

// Those that failed, in words, for a message: " (2 failed: BM_a, BM_b)"; "" for none.
std::string bench_failed_words(const BenchRun& run);

// A run's benchmarks as numbers kept at a commit ("bench: BM_fft"), each
// with its runs' times or their error, for "What changed" to tell them by.
std::vector<FeedMetric> bench_metrics(const BenchRun& run);

// Each benchmark of the base against the same name in the new run (lower is better).
std::vector<BenchChange> bench_compare(const BenchRun& base, const BenchRun& now);

// blit --bisect-bench BASE RESULTS COMMAND...: what git bisect run runs to
// have benchmark results decide (appgit.cpp's "Bisect run…"). RESULTS is
// taken away, COMMAND run, and what it wrote compared with BASE: 1 (bad)
// where any benchmark is slower beyond the noise, 0 (good) where none is,
// 125 (skip) where the command failed or wrote nothing readable, where a
// benchmark of the base's failed and none is slower, or where no benchmark
// is in both. Said on the standard output, for git's.
int bench_bisect(int argc, char** argv);

}  // namespace blit
