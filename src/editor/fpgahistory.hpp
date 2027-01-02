#pragma once
// An FPGA project's builds by commit: each run's timing and resources, and
// what each module used (moduleuse.hpp), kept in the project's state.db
// (blitstate.hpp's fpga_runs table) at the commit its sources were
// (sourcestate.hpp); and the trend those make over the project's history,
// with the commit that made each number worse and the modules that grew in
// it. A commit is set against the nearest ones before it, by the history's
// parents, that were built: where commits between were not, any of them
// may be the one, and those are named. Knows no window.
#include <string>
#include <string_view>
#include <vector>

#include "moduleuse.hpp"
#include "numberchange.hpp"
#include "runfeed.hpp"
#include "sourcestate.hpp"

namespace blit {

class StateDb;
struct FpgaResults;

// A build kept.
struct FpgaRun {
    i64 id = 0;
    std::string task;    // its name
    std::string commit;  // its sources' ("": of no commit yet)
    SourceState sources;
    i64 at = 0;          // when it ended (seconds since 1970)
    std::vector<FeedMetric> numbers;
    bool modules = false;  // (what each module used is kept with it: fpga_run_modules)
};

// What is followed of a build: each kind of resource ("LUT", ... the sum of
// that kind's), "WNS" and "WHS" (ns), "Fmax CLOCK" (MHz), "power" (W).
// What the results do not say of resources is taken from the modules' top.
std::vector<FeedMetric> fpga_run_numbers(const FpgaResults& r, const ModuleUse& modules);

bool fpga_run_add(StateDb& db, FpgaRun& r, const ModuleUse& modules, std::string* why = nullptr);
bool fpga_run_settled(StateDb& db, i64 id, const std::string& commit);  // (its commit known now)
std::vector<FpgaRun> fpga_runs_of(StateDb& db);                         // every task's, the oldest first
bool fpga_run_modules(StateDb& db, i64 id, ModuleUse* out);             // (false: none kept with it)

// ---------------------------------------------------------------- the trend

struct TrendMetric {
    std::string name, unit;
    bool more_is_worse = true;
    bool resource = false;   // a kind of resource (then `kind`)
    UseKind kind = UseKind::kLut;
};

constexpr u32 kTrendNone = ~0u;

struct TrendPoint {
    std::string commit;  // "": what is not committed yet, on `base`
    std::string base;
    std::string author, subject;
    i64 at = 0;          // committed (or, not committed, run)
    i64 run = 0;         // FpgaRun::id, the last there
    std::vector<double> value;  // by metric (NaN: not said)
    std::vector<u32> before;    // the nearest points before it by history, the first parent's first
    std::vector<std::string> between;  // commits since `before[0]`, not built, the newest first
};

// A number made worse at a point, and never as good again since.
struct TrendStep {
    u32 metric = 0, point = 0, from = 0;
    double before = 0, now = 0;
    // The commits it may have been: the point's own, and those between that
    // were not built (first the point's); `touch`: whether each changed any of
    // the design's files (known once asked: trend_suspects).
    std::vector<std::string> suspects;
    std::vector<char> touch;
    std::vector<ModuleGrowth> grown;  // (a resource's, where both runs said)
};

struct FpgaTrend {
    std::string task;
    std::vector<TrendMetric> metrics;
    std::vector<TrendPoint> points;  // by history, the oldest first
    std::vector<TrendStep> worse;    // the worst step of each metric, in the metrics' order
    u32 elsewhere = 0;               // runs of commits neither before nor after the one checked out
    u32 unsettled = 0;               // runs of sources that no commit has
};

// `history` as history_read gives it, `head` the commit checked out.
FpgaTrend fpga_trend(const std::string& task, const std::vector<FpgaRun>& runs, const std::vector<HistoryCommit>& history, const std::string& head);
// Whether `now` is another than `before` by enough to say, by the rule
// every comparison by commit has (numberchange.hpp: 2 in 100 and at least 1
// of a resource; 2 in 100 of a clock or the power; 0.05 ns of slack, or
// slack that met timing and no longer does); and whether it is worse.
NumberVerdict trend_verdict(const TrendMetric& m, double before, double now);
bool trend_worse(const TrendMetric& m, double before, double now);
// Which of its suspects changed the design (`files`: commits_files' for them).
void trend_suspects(TrendStep* s, const std::vector<std::vector<std::string>>& files);
bool design_file(std::string_view path);  // (a source, a constraint, a memory's contents, a build's script)

// "523", "98.1 MHz", "+0.412 ns"; and a change: "+120 (+29.8%)".
std::string trend_value(const TrendMetric& m, double v);
std::string trend_change(const TrendMetric& m, double before, double now);

// The tab's text, its colours (as PanelHost::view_fill takes them) and
// each line's point (kTrendNone: none) and commit ("": the point's).
// `grown`: by point, in words, the modules that grew at it.
struct TrendText {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<u32> point;
    std::vector<std::string> commit;
};
TrendText fpga_trend_text(const FpgaTrend& t, const std::vector<HistoryCommit>& history, const std::vector<std::string>& grown, size_t tasks);

// The trend of a project's runs, all of it read (a worker's call): the runs
// whose sources a commit has now are put at it, the modules that grew at
// each point and the commits that changed the design found.
struct TrendRead {
    std::string why;  // ("": read)
    FpgaTrend trend;
    std::vector<HistoryCommit> history;
    std::vector<std::string> grown;  // by point, in words
    std::vector<std::string> tasks;  // those with runs, the last run first
};
// `task`: the one to show, where it has runs; else the last one run.
TrendRead fpga_trend_read(StateDb& db, const GitRunner& git, const std::string& task);
// The runs with their modules, the last first, at their commits (settled as above).
std::vector<FpgaRun> fpga_runs_settled(StateDb& db, const GitRunner& git, std::vector<HistoryCommit>* history);
// "1a2b3c4d Widen the MAC", "1a2b3c4d and changes not committed", "Dec 22 14:05".
std::string fpga_run_where(const FpgaRun& r, const std::vector<HistoryCommit>& history);

}  // namespace blit
