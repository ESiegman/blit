#pragma once
// Batch jobs: a scheduler's four calls (submit a script, list the jobs,
// cancel one, where its output goes), so that another scheduler (Flux) is
// one more class. Slurm's runs sbatch, squeue, scontrol and scancel in a
// login shell on the machine of the folder given (a worker's calls: they
// wait for the program, and for a connection to another machine).
#include <memory>
#include <stop_token>
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

struct SchedJob {
    std::string id;         // "48211"; an array's task "48211_3"
    std::string array;      // its array's id ("48211"); "" for a job that is not one
    std::string task;       // its task's number, or the tasks still waiting ("[4-10]")
    std::string name;
    std::string state;      // as squeue says it: RUNNING, PENDING, COMPLETED...
    std::string out, err;   // where its output goes (scontrol's StdOut=, StdErr=)
};

class Scheduler {
public:
    virtual ~Scheduler() = default;
    // The script at `path` (in folder `dir`, either of them ssh://... for
    // another machine) submitted: its job's id.
    virtual bool submit(const std::string& dir, const std::string& path, std::string* id, std::string* why) = 0;
    // The user's jobs the scheduler still has. (Asked to stop, this and show()
    // give up at once: false.)
    virtual bool list(const std::string& dir, std::vector<SchedJob>* out, std::string* why, const std::stop_token& stop) = 0;
    virtual bool cancel(const std::string& dir, const std::string& id, std::string* why) = 0;
    // A signal ("QUIT") sent to a running job's steps (not its batch script).
    virtual bool signal(const std::string& dir, const std::string& id, const std::string& sig, std::string* why) = 0;
    // What it knows of one job, the queue having let it go or not: its state
    // and where its output goes; the state kJobEndUnknown for one it has
    // forgotten, whose end its accounts do not say either. False when it
    // could not be asked.
    virtual bool show(const std::string& dir, const std::string& id, SchedJob* out, const std::stop_token& stop) = 0;
};

inline constexpr const char* kJobEndUnknown = "ENDED";  // (a state of blit's own)
std::unique_ptr<Scheduler> slurm_scheduler();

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
