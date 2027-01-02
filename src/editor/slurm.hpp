#pragma once
// Batch jobs: a scheduler as blit uses one (submit a script, list the jobs of
// one's own, cancel one, where its output goes, the nodes it runs on), so
// that another is one more class, and a row of schedulers(). Slurm's runs
// sbatch, squeue, scontrol and scancel in a login shell on the machine of the
// folder given (a worker's calls: they wait for the program, and for a
// connection to another machine); HTCondor's is condor.hpp's.
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

struct SchedJob {
    std::string id;         // "48211"; an array's task "48211_3"; HTCondor's "7.0"
    std::string array;      // its array's id ("48211"), its cluster's ("7"); "" for a job that is not one of several
    std::string task;       // its task's number, or the tasks still waiting ("[4-10]")
    std::string name;
    std::string state;      // in its scheduler's word: RUNNING, PENDING, IDLE, COMPLETED...
    std::string out, err;   // where its output goes (scontrol's StdOut=, StdErr=), where that is known whole
    std::string nodes;      // the nodes it runs on, as its scheduler lists them ("n[1-2]", "slot1@far"; jobnodes.hpp reads it)
    std::string dir;        // the folder it works in
};

class Scheduler {
public:
    virtual ~Scheduler() = default;
    virtual const char* scheme() const = 0;   // its jobs' nodes' (hops.hpp): "slurm"
    virtual const char* name() const = 0;     // "Slurm"
    virtual const char* submits() const = 0;  // the program that reads the file submitted: "sbatch"
    // The script at `path` (in folder `dir`, either of them ssh://... for
    // another machine) submitted: its job's id.
    virtual bool submit(const std::string& dir, const std::string& path, std::string* id, std::string* why) = 0;
    // The user's own jobs the scheduler still has, submitted from blit or not.
    // kMissing: it is not on that machine. (Asked to stop, this and show()
    // give up at once.)
    enum class Listed : u8 { kYes, kFailed, kMissing };
    virtual Listed list(const std::string& dir, std::vector<SchedJob>* out, std::string* why, const std::stop_token& stop) = 0;
    virtual bool cancel(const std::string& dir, const std::string& id, std::string* why) = 0;
    // A signal ("QUIT") sent to a running job's steps (not its batch script), by one that signals().
    virtual bool signals() const { return false; }
    virtual bool signal(const std::string&, const std::string&, const std::string&, std::string* why) { return *why = std::string(name()) + " sends a job's steps no signal", false; }
    // What it knows of one job, the queue having let it go or not: its state
    // and where its output goes; the state kJobEndUnknown for one it has
    // forgotten, whose end its accounts do not say either. False when it
    // could not be asked.
    virtual bool show(const std::string& dir, const std::string& id, SchedJob* out, const std::stop_token& stop) = 0;
    // Its state as its own list writes it short (RUNNING: "R"), and whether a job in it is still in the queue.
    virtual std::string short_state(const std::string& state) const = 0;
    virtual bool live(const std::string& state) const = 0;
    // Whether jobs submitted together, `n` of them seen, are one row; and that row's name for them ("48211_%a", "7.*").
    virtual bool folds(size_t n) const = 0;
    virtual std::string folded_id(const std::string& id) const = 0;
};

// Every scheduler blit knows, Slurm's first.
std::vector<std::shared_ptr<Scheduler>> schedulers();

inline constexpr const char* kJobEndUnknown = "ENDED";  // (a state of blit's own)
std::unique_ptr<Scheduler> slurm_scheduler();

// For a scheduler's own class: a command run in a login shell in `dir` (on its
// machine), what it printed (and its errors, unless they are left out) in
// `out`, no blank at its end; false when it failed. And the path on that machine of `path`.
bool sched_run(const std::string& dir, const std::string& command, std::string* out, bool errors = true, const std::stop_token& stop = {});
std::string sched_path(const std::string& path);
// A command that lists, its program asked for first: kYes, what it said in `out`; else why not.
Scheduler::Listed sched_list(const std::string& dir, const std::string& program, const std::string& command, std::string* out, std::string* why, const std::stop_token& stop);

// (The parts that read what Slurm's programs print, for the tests.)
// (What a login shell's files print before it, or after, is passed over.)
bool slurm_parse_squeue_json(const std::string& text, std::vector<SchedJob>* out);
// sacct -n -P -X -o JobID,State's lines for a job, or an array's tasks: how
// it ended, the first that did not complete for an array; "" when it has none.
std::string slurm_parse_sacct(const std::string& text, const std::string& id);
bool slurm_parse_scontrol(const std::string& text, SchedJob* out);
std::string slurm_parse_sbatch(const std::string& text);  // "" when it did not say a job's id
// RUNNING -> R, PENDING -> PD, as squeue's short form says them.
std::string slurm_short_state(const std::string& state);
// Whether the state is one a job is still in the queue for.
bool slurm_live(const std::string& state);
// The script's #SBATCH lines that come after its first command, which
// sbatch takes no notice of: their line numbers (from 1).
std::vector<u32> slurm_late_directives(const std::string& script);

}  // namespace blit
