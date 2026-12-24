#pragma once
// MATLAB's parallel pool and batch jobs (Parallel Computing Toolbox), as the
// MATLAB blit keeps running tells of them (blit_session's 'parallel',
// matlabsession.cpp): its answers read, what the pool's worker processes
// take of the machine, the "MATLAB jobs" tab's page, and where a failed
// task's error is in the project's files. A cluster is whatever the profile
// chosen says it is (this machine, MATLAB Job Scheduler, Slurm ...): MATLAB
// answers for each alike, and nothing here asks which one it is.
// Nothing here knows of windows or processes: text in, data out.
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A frame of an error's stack: a function, its file as the worker had it, the line (from 1).
struct MlFrame {
    std::string name, file;
    int line = 0;
};

struct MlTask {
    i64 id = 0;
    std::string error;  // its message ("": it did not fail)
    std::string host;   // the worker's machine ("" not said)
    std::vector<MlFrame> stack;
};

struct MlJob {
    i64 id = 0;
    std::string name, type, state, user;  // (MATLAB's words: independent, pool, spmd; pending, queued, running, finished, failed ...)
    i64 submitted = 0, started = 0, finished = 0;  // seconds since 1970, 0 not yet
    int tasks = 0, done = 0, running = 0, failed = 0;
    std::vector<MlTask> failures;  // (the first of those that failed)
    // Nothing of it changes any more.
    bool over() const { return state == "finished" || state == "failed"; }
    // MATLAB calls a job whose task failed "finished".
    bool went_wrong() const { return state == "failed" || failed > 0; }
};

struct MlWorker {
    std::string host;
    i64 pid = 0;
    double cpu = -1;   // a processor's share, 1 a whole one (-1 not known)
    i64 rss_kb = -1;
};

// A parfeval call the pool has: running, or waiting for a worker.
struct MlPoolCall {
    std::string function;
    bool running = false;
    i64 started = 0;
};

struct MlPool {
    bool there = false;
    std::string profile;
    int workers = 0;
    int busy = -1;           // 1 it has work, 0 none, -1 this MATLAB does not say
    int idle_minutes = 0;    // it stops after so long with no work (0: it does not)
    bool threads = false;    // its workers are threads of MATLAB's own process
    bool here = false;       // its workers' processes are on MATLAB's machine
    std::vector<MlWorker> list;
    std::vector<MlPoolCall> calls;
    int waiting = 0;         // calls waiting for a worker, all of them
};

struct MlParallel {
    bool heard = false;
    std::string missing;                // the toolbox it takes that is not installed ("" none)
    bool unlicensed = false;            // installed, but the license has none for it
    std::vector<std::string> profiles;  // the cluster profiles
    std::string standard, profile;      // MATLAB's default one; the one the jobs are of
    bool local = false;                 // that one's jobs run on MATLAB's machine
    bool takes_jobs = true;             // (a profile of threads takes none)
    std::string root;                   // MATLAB's own folder
    MlPool pool;
    std::vector<MlJob> jobs;            // the newest first
    int older = 0;                      // jobs before those, left out
    std::string error;                  // why the cluster did not answer
    const MlJob* job(i64 id) const;
};

// blit_session's answer. A job that `before` had whole already comes as its
// number alone, and is taken from there.
bool matlab_parallel_read(const std::string& json, const MlParallel& before, MlParallel* out);
// The jobs that need not be told of again, as the question takes them: "3,4,9".
std::string matlab_parallel_known(const MlParallel& p);
// The jobs that ended between two answers of one profile.
std::vector<MlJob> matlab_jobs_ended(const MlParallel& before, const MlParallel& now);

// What processes have used so far, asked of their machine with sh: Linux's
// /proc, else ps. (One that is gone is left out.)
struct MlUsed {
    double cpu_s = 0;
    i64 rss_kb = 0;
};
std::string worker_use_script(const std::vector<MlWorker>& workers);
std::map<i64, MlUsed> worker_use_read(std::string_view out);
// The workers' share since the last look, `seconds` ago (before empty: only their memory).
void worker_use_take(std::vector<MlWorker>* workers, const std::map<i64, MlUsed>& before, const std::map<i64, MlUsed>& now, double seconds);

// The tab: a row for each line, what the keys act on.
struct MlJobsPage {
    struct Row {
        enum Kind : u8 { kNone, kPool, kJob, kTask } kind = kNone;
        i64 job = 0, task = 0;  // their numbers
    };
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    std::vector<Row> rows;
};
// (running: the command MATLAB is running, "" none; asked: an answer is on its way.)
MlJobsPage matlab_jobs_page(const MlParallel& p, const std::string& running, bool asked, i64 now);

// Where a task's error is: the frames of its stack that are not MATLAB's own
// (`root`: MATLAB's folder), the innermost first; for a file MATLAB could
// not read as code, the place its message names.
std::vector<MlFrame> matlab_task_places(const MlTask& t, std::string_view root);
// Of the project's files with a frame's file name, the one it is: a worker
// may have run a copy of it in a folder of its own, so the one whose path
// ends most alike ("" of none).
std::string matlab_place_pick(std::string_view file, const std::vector<std::string>& found);

// A .m file as something to send: what it is, the outputs it gives, and the
// name it is called by from which folder (a package's: pkg.fn, from the
// folder +pkg is in).
struct MlRunFile {
    enum Kind : u8 { kScript, kFunction, kClass } kind = kScript;
    int outputs = 0;
    std::string name, folder;
};
MlRunFile matlab_file_read(std::string_view path, std::string_view source);

}  // namespace blit
