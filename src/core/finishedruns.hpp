#pragma once
// Work that is no task's (a sweep, an MPI run, a check, a profile) handed to
// the Recent Runs feed as it ends: what was run and where, the commit it ran
// at, how it ended, its output and the files it made; and, for each sort of
// it, what runs one again and what opens its files.
//
// The contract, beside runningjobs.hpp's (which says what runs now): who
// starts the work calls begin() where it starts, and end() once, however it
// ends. What is asked to run it again is in the run itself (FeedRun::maker
// and ::ask), so that it is there after a restart. A feature keeps no list
// of finished runs of its own.
//
// The main thread's alone.
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "common.hpp"
#include "runfeed.hpp"
#include "runresults.hpp"

namespace blit {

// A run under way, and then over.
struct RunUnderWay {
    FeedRun run;
    std::string dir;                 // where it ran: the project is the one this is in
    std::vector<RunResult> results;  // to be kept with it
    bool head_read = false;          // the commit checked out as it began is in `run`
    // Told, on the main thread, once that is done: its files as its run has them (RunFile::state: whether they are there).
    std::function<void(const std::vector<RunFile>&)> kept = {};
    u64 began_ns = 0;
};
using RunHandle = std::shared_ptr<RunUnderWay>;

// What is done with a run of one sort.
struct RunMaker {
    std::function<void(const FeedRun&)> again;                         // the same once more
    std::function<void(const FeedRun&, const RunFile&)> open = {};  // a file of it shown (none: as any file of its name is)
};

class FinishedRuns {
public:
    // Work that begins in `dir`: `run` has its kind, name, command, maker
    // and what to ask of it (the rest is found out).
    RunHandle begin(const std::string& dir, FeedRun run);
    // It is over: its status, whether it was stopped, its output (log) and,
    // where its exit status does not say enough, its summary.
    void end(const RunHandle& r);
    // One that an earlier blit began and could not hand over: as it is, its
    // times and its commit with it.
    void over(const RunHandle& r);
    // A terminal that one of these runs in: no run of its own in the feed.
    void in_terminal(u64 doc) { terminals_.insert(doc); }
    bool has_terminal(u64 doc) const { return terminals_.contains(doc); }
    // The same by the line it runs, for who is not given the terminal
    // (TaskRunner::run_command): that one run alone.
    void by_line(std::string line) { lines_.insert(std::move(line)); }
    bool take_line(const std::string& line) { return lines_.erase(line) > 0; }
    size_t under_way() const { return under_way_; }  // (begun, and not over)

    void maker(const std::string& id, RunMaker m) { makers_[id] = std::move(m); }
    const RunMaker* maker(const std::string& id) const;

    // The feed's (appruns.cpp): told of both.
    std::function<void(const RunHandle&)> on_begin, on_end;

private:
    std::map<std::string, RunMaker> makers_;
    std::set<u64> terminals_;
    std::set<std::string> lines_;
    size_t under_way_ = 0;
};

// blit's own.
FinishedRuns& finished_runs();

}  // namespace blit
