#pragma once
// How long each file took to compile at each commit, kept in the project's
// state.db (blitstate.hpp's compile_times table) as builds end, and which
// files take longer than they did: since which commit, and by how much,
// with the machine's own faster and slower days taken out.
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "common.hpp"
#include "runfeed.hpp"

namespace blit {

class StateDb;

// A file's compile at a commit: what it made (relative to the build
// folder), when that was (seconds since 1970) and how long it took.
struct CompileTime {
    std::string out, commit;
    i64 at = 0;
    double ms = 0;
};

// The times of a build in the folder `dir` at a commit: each file's last
// at that commit is kept.
bool compile_times_add(StateDb& db, const GitHead& head, i64 at, const std::string& dir, const std::vector<std::pair<std::string, double>>& ms, std::string* why = nullptr);
// Every one kept for the build folder, oldest first.
std::vector<CompileTime> compile_times_of(StateDb& db, const std::string& dir);

// How long each file usually takes, in ms: the median of its last five
// times, so that one from a busy machine or a compiler's cache counts for little.
std::map<std::string, double> compile_times_usual(const std::vector<CompileTime>& kept);

struct CompileGrowth {
    struct File {
        std::string out;
        double before = 0, now = 0;  // ms, as the machine is now
        std::string commit;          // the first it took longer at
        i64 at = 0;
    };
    std::vector<File> files;  // the most ms grown first
    size_t commits = 0;       // times are kept at so many
    // Every file alike (the median of them): so many times as long as
    // before, since a commit. 1: no such change.
    double all = 1;
    std::string all_commit;
    i64 all_at = 0;
};
// A file has grown where it takes longer by a time's limit (numberchange.hpp:
// 1.3 times as long, and 200 ms more) at every commit from one on than at
// those before it.
CompileGrowth compile_growth(const std::vector<CompileTime>& kept);

}  // namespace blit
