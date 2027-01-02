#pragma once
// The Recent Runs feed (appruns.cpp shows it): every build, flash,
// simulation, benchmark and test run from blit, and every sweep, MPI run,
// regression, check and profile (finishedruns.hpp), kept in the project's
// state.db (blitstate.hpp's feed table) with its commit and branch, its
// times, how it ended and the end of its output; the numbers measured at
// each commit (telemetry: a build's time and warnings, the program's size,
// a firmware's regions, an FPGA's resources and timing, benchmarks, energy,
// line coverage), each with its spread where its runs say one; and
// "what changed": one commit's numbers and runs set against another's, as a
// pure function, by the rule every comparison by commit has
// (numberchange.hpp). The commit is read from git's own files, no git run.
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "numberchange.hpp"

namespace blit {

class StateDb;

// A run as the feed keeps it. `kind`: "build", "flash", "sim", "bench",
// "test" or "run" (feed_kind), "sweep", "mpi", "check" or "profile". `log`:
// the end of its output (feed_get only).
struct FeedRun {
    i64 id = 0;
    std::string kind, name, cmd, dir, commit, branch, summary, log;
    i64 started = 0, ended = 0;  // (seconds since 1970)
    int status = 0;
    bool stopped = false;
    u32 errors = 0, warnings = 0;
    double seconds = 0;  // (how long it ran, measured: finer than ended - started)
    // One that is no command in a terminal: what sort of it runs it again
    // (RunMaker's name: "" a command), and what that is told, as JSON.
    std::string maker, ask;
    bool pinned = false;   // never dropped, nor its files
    u32 files = 0;         // the files kept with it (runresults.hpp), and their bytes
    u64 bytes = 0;
};

// A number measured at a commit: "build time: app" 12.5 "s". Its name stays
// the same from one commit to the next, and says what number_rule tells it by.
struct FeedMetric {
    std::string name;
    double value = 0;
    std::string unit;
    double error = -1;                 // (Measured's: its standard error, -1 not known)
    std::vector<double> samples = {};  // (its runs', where it is of several: samples_kept's are kept)
};
inline Measured measured(const FeedMetric& m) { return {m.value, m.error, m.samples}; }

// The commit checked out in the repository `dir` is in (its full hash) and
// the branch (empty: detached), read from git's files: a worktree's .git
// file, HEAD, a loose ref or packed-refs. Empty commit: not in git, or a
// branch with no commit yet.
// `moved`: when HEAD last did (seconds since 1970; 0: not known), by a
// commit, a checkout or a pull.
struct GitHead {
    std::string commit, branch;
    i64 moved = 0;
};
GitHead git_head_read(const std::string& dir);

// What kind of run a task's run is, by its kind (BuildTask::kind), name and command.
std::string feed_kind(std::string_view task_kind, std::string_view name, std::string_view cmd);
// How it ended, in a few words: "ok", "exit 2 · 3 errors, 1 warning", "stopped".
std::string feed_summary(const FeedRun& r);
// The numbers a run itself gives (a build's time, warnings and errors).
std::vector<FeedMetric> feed_run_metrics(const FeedRun& r);

// The most output kept with a run (its end).
inline constexpr size_t kFeedLogBytes = 64u << 10;

// A run kept (its id set), with the numbers it gives (feed_run_metrics).
bool feed_add(StateDb& db, FeedRun& r, std::string* why = nullptr);
// Numbers measured at `commit` (run_id 0: by no run of the feed's; such a
// one's with no commit are not kept, a run's are).
bool feed_metrics_add(StateDb& db, const std::string& commit, const std::string& branch, i64 run_id, i64 at, const std::vector<FeedMetric>& m, std::string* why = nullptr);
// The newest runs first, `most` at most (their logs left out).
std::vector<FeedRun> feed_recent(StateDb& db, size_t most);
// One run, its log with it.
std::optional<FeedRun> feed_get(StateDb& db, i64 id);
// The last run of a kind (of task `name`; "" whichever), its log with it, those
// stopped left out; `ended`: the one that ended then (0: any), `before`: an
// earlier one than that run (its id; 0: any).
std::optional<FeedRun> feed_last(StateDb& db, const std::string& kind, const std::string& name, i64 ended = 0, i64 before = 0);
// The sizes in bytes a build gave: its program's, and those measured at its
// commit from its end until the next build of any task ended.
std::vector<FeedMetric> feed_sizes_of(StateDb& db, const FeedRun& r);
// The commits anything was kept at, the most recently seen first.
std::vector<std::string> feed_commits(StateDb& db);
// A commit's numbers, the last measured of each name; and its runs, oldest first.
std::vector<FeedMetric> feed_metrics_of(StateDb& db, const std::string& commit);
std::vector<FeedRun> feed_runs_of(StateDb& db, const std::string& commit);
// The commit recorded before `commit` (by when each was last seen): "" none.
std::string feed_commit_before(const std::vector<std::string>& commits, const std::string& commit);

// The project a run in `dir` is of: the folder open (`folder`, null: none)
// if dir is in it, else dir itself (its state.db is the one kept in).
std::string feed_root(const std::string& dir, const std::string* folder);

// Numbers kept at the commit checked out in `root` (a worker's call, one
// that may wait for another machine where `root` is on one: its HEAD is
// read there, and this machine's state.db of the project is written); `at`:
// the commit they were measured at, where that was read before (whether they
// were kept: not at no commit).
void feed_keep_metrics(const std::string& root, const std::vector<FeedMetric>& m);
bool feed_keep_metrics(const std::string& root, const GitHead& at, const std::vector<FeedMetric>& m);

// The command of a run kept, to be run again now. What it names in the
// folder a blit had for its own temporary files (`tmp`'s neighbour, gone
// since that blit quit: private_tmp) is named in this one's, `tmp`; tests'
// commands name the folder of blit's pytest modules there, or in blit's
// folder on another machine: *plugins is that one, to be written again
// ("" none).
std::string feed_command_again(std::string cmd, const std::string& tmp, std::string* plugins);

// The environment a run configuration sets may have a secret in it: a run is
// kept with whose environment it had and the names of its variables, never
// their values, which are the configuration's as it is when the run is
// started again.
struct KeptEnv {
    std::string config;             // the run configuration's (a task's) name
    std::vector<std::string> vars;  // its variables' names, in order
};
KeptEnv kept_env(const std::string& config, const std::vector<std::string>& env);  // (env: "NAME=value")
std::string kept_env_json(const KeptEnv& k);                   // `"config":"app","vars":["A","B"]`, for a run's `ask`
KeptEnv kept_env_read(const std::string& ask);
// The values now: `env` is the configuration's (null: it is gone). False and
// why where one is no longer there; true, and in *said what has changed,
// where it sets others too.
bool kept_env_now(const KeptEnv& k, const std::vector<std::string>* env, std::vector<std::string>* now, std::string* said);
// The environment of the one of that name that sets them all, else of the
// first of that name (null: none has it). Any build tasks: theirs is a layer above.
template <class Tasks>
const std::vector<std::string>* kept_env_of(const Tasks& tasks, const KeptEnv& k) {
    const std::vector<std::string>* first = nullptr;
    std::vector<std::string> now;
    std::string said;
    for (const auto& t : tasks) {
        if (t.name != k.config) continue;
        if (kept_env_now(k, &t.env, &now, &said)) return &t.env;
        if (!first) first = &t.env;
    }
    return first;
}
// A command that gives such variables to `env`, each value of `env`'s taken
// out of it ('TOKEN=\u2026'); "" where one is in it in another way too. And put back.
std::string command_without_values(std::string cmd, const std::vector<std::string>& env);
std::string command_with_values(const std::string& cmd, const std::vector<std::string>& env);

// "What changed" from `base` to `commit`.
struct FeedDelta {
    std::string name, unit;
    double before = 0, now = 0;
    bool had = false, has = false;  // measured at the base, at the commit
    NumberVerdict verdict = NumberVerdict::kSame;  // (of one measured at both)
};
struct FeedStatusChange {
    std::string kind, name;
    int before = 0, now = 0;  // (each the last run's: 0 went well)
    bool had = false, has = false;
};
struct FeedDigest {
    std::string commit, base;
    std::vector<FeedDelta> metrics;        // each name measured at either, by name (in two units: each its own)
    std::vector<FeedStatusChange> runs;    // each task run at either whose outcome changed, or that is new or gone
    u32 runs_now = 0, runs_before = 0, failed_now = 0, failed_before = 0;
};
FeedDigest feed_digest(const std::string& commit, const std::vector<FeedMetric>& now, const std::vector<FeedRun>& runs_now, const std::string& base,
                       const std::vector<FeedMetric>& before, const std::vector<FeedRun>& runs_before);
// The digest as a page of Markdown.
std::string feed_digest_markdown(const FeedDigest& d);

}  // namespace blit
