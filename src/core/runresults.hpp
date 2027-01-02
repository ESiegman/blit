#pragma once
// The result files of finished runs (the Recent Runs feed's, runfeed.hpp):
// a sweep's table, an MPI run's output, a profile. A run that makes some
// has them copied into one folder beside the project's state.db, so that
// each is opened again from the list of runs and from no list of its own.
//
// The project's results take so much at most (build.results_mb). When more
// come, the oldest run's go first; a run that is pinned keeps its own,
// whatever comes. What a run was (its command, its commit, how it ended,
// the end of its output, and the names and sizes of the files it had) stays
// when its files have gone. Files are only ever let go by the limit, with
// their run, or by results_clean, which the user asks for.
//
// Workers' calls, all of them: they read and write files.
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

class StateDb;

// A file a run made, to be kept: `from` copied (wherever it is), or `text`,
// or what `make` makes there (on the worker that keeps it: a large one).
// `moved`: `from` is a file or a whole folder of this machine's (a recording)
// that goes there in place of a copy. It stays where it is if the run's files
// are not kept, or if there is no room with it: the others are kept then.
struct RunResult {
    std::string name;  // ("sweep.csv": what it is called where it is kept)
    std::string from = {}, text = {};
    std::function<std::string()> make = {};
    bool moved = false;
};

// One that was kept with a run, or was to be.
struct RunFile {
    enum State : int {
        kKept = 0,
        kLetGo = 1,     // it went, for room or as it was asked to
        kUnfinished = 2,  // it is being written, or blit ended while it was
        kNoRoom = 3,    // it was never kept: larger than the limit, or what is pinned leaves too little
    };
    i64 id = 0, run = 0;
    std::string name, path;  // (path: in full)
    u64 bytes = 0;
    State state = kKept;
};

// What a project's results come to.
struct ResultsUse {
    u64 limit = 0, kept = 0, pinned = 0;  // in bytes (pinned: of those kept)
    u32 runs = 0, pinned_runs = 0;        // that have any
    u64 strays = 0;                       // of files in the folder that are no run's, or were not written whole
    bool over() const { return pinned > limit; }  // (only what is pinned can be)
};

// The folder they are kept in: beside the project's state.db.
std::string results_folder(const StateDb& db);

// A run's files kept, then the oldest of others' let go where that is more
// than `limit`. False, and why: they were not kept (there is no room, one
// could not be read or written, it was stopped), which the run then says.
// (One `moved` left out for room: false too, and the others are kept.)
// Nothing else is let go for a run whose own files are not kept.
bool results_keep(StateDb& db, i64 run, std::vector<RunResult> files, u64 limit, const std::stop_token& stop, std::string* why);
// A run's, in the order it gave them.
std::vector<RunFile> results_of(StateDb& db, i64 run);
// A run pinned, or no more.
bool run_pin(StateDb& db, i64 run, bool pinned, std::string* why = nullptr);

// Kept under `limit` again: the files of runs the feed has dropped go, then
// the oldest runs' that are not pinned. The bytes let go.
u64 results_trim(StateDb& db, u64 limit, std::string* why = nullptr);
ResultsUse results_use(StateDb& db, u64 limit);

// What the user may have deleted. Never what is pinned.
enum class ResultsClean : u8 {
    kStrays,  // files of no run, or not written whole
    kOld,     // of runs that ended more than 30 days ago, and the strays
    kAll,     // every run's that is not pinned, and the strays
};
// The bytes that would go; and gone.
u64 results_cleanable(StateDb& db, ResultsClean which, i64 now);
u64 results_clean(StateDb& db, ResultsClean which, i64 now, std::string* why = nullptr);

// In words, for under a run's heading: "sweep.csv (1.2 KB)", "profile (12
// MB, let go for room)".
std::string run_file_words(const RunFile& f);

}  // namespace blit
