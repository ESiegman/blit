#pragma once
// Where the ranks of an MPI program waited: what blit's recorder
// (mpirun/blit_mpiwait.c) wrote for each, read; its run cut into steps; how
// long each rank waited in each step; and which rank the others waited for.
//
// The recorder's rounds go from one operation of every rank's to the next,
// so every rank has the same ones. A step is one or more rounds, up to a
// call that is made again and again (a time step's MPI_Allreduce): chosen
// here, and by the user among mpi_step_rules(). A program without such calls
// has its time cut into slices instead. Pure.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct MpiSite {
    std::string call;    // "MPI_Allreduce"
    std::string module;  // the program or library that called it, and where in it
    u64 offset = 0;
    std::string function, file;  // (once looked up: mpi_sites_place)
    u32 line = 0;
    u64 calls = 0, ns = 0, most = 0;  // (of all ranks)
};

struct MpiRound {
    u64 leave = 0, wait = 0, other = 0, top_ns = 0;  // ns since MPI started
    int site = -1, top = -1;                         // MpiWaits::sites
};
struct MpiSlot {
    u64 ns = 0;
    int top = -1;
};

struct MpiRank {
    int rank = 0;
    u64 span = 0;          // MPI_Init to the end, ns
    u64 threads = 0;       // calls from threads other than the main one, not counted
    std::vector<MpiRound> rounds;
    u64 joined = 1;
    u64 slot_ns = 0;
    std::vector<MpiSlot> slots;
    bool whole = false;    // (its file was written to the end)
};

struct MpiWaits {
    int size = 0;                 // the ranks there were
    std::vector<MpiRank> ranks;   // those that wrote a record, in order
    std::vector<MpiSite> sites;   // the ranks' together
    u64 joined = 1;               // so many rounds in one (a long run's)
};

// A rank's record added (false, and why: it is not one).
bool mpi_waits_add(MpiWaits* w, std::string_view text, std::string* why);
void mpi_waits_done(MpiWaits* w);  // once all are: sorted, their rounds and slots made to match

// The sites' addresses put to lines: what to ask for (a module's offsets, for
// addr2line -f -C -e MODULE), and its answer taken.
struct MpiAsk {
    std::string module;
    std::vector<size_t> sites;
};
std::vector<MpiAsk> mpi_sites_ask(const MpiWaits& w);
std::string mpi_sites_script(const std::vector<MpiAsk>& ask, const MpiWaits& w);
void mpi_sites_place(MpiWaits* w, const std::vector<MpiAsk>& ask, std::string_view said);
std::string mpi_site_words(const MpiSite& s);  // "MPI_Allreduce at solver.c:45"

// What ends a step.
struct MpiStepRule {
    int site = -1;     // that call (-1: every `rounds` rounds)
    u32 rounds = 1;
    bool time = false;  // or no call: slices of time
    size_t steps = 0;
    std::string words;  // "each MPI_Allreduce at solver.c:45"
};
std::vector<MpiStepRule> mpi_step_rules(const MpiWaits& w);
size_t mpi_step_rule_best(const MpiWaits& w, const std::vector<MpiStepRule>& rules);

struct MpiCell {
    u64 ns = 0, wait = 0;  // the step's length on this rank, and what it waited of it
    int top = -1;          // where most of that was
    double share() const { return ns ? static_cast<double>(wait) / static_cast<double>(ns) : 0; }
};

struct MpiVerdict {
    enum Kind : u8 { kEven, kSlow, kMoves, kAlike } kind = kEven;
    std::vector<int> slow;  // kSlow: the ranks the others wait for
    double lost = 0;        // how much of the run the ranks lose to waiting for one another
    double alike = 0;       // and to waiting that all do alike
    size_t held = 0, steps = 0;  // the steps those ranks held up, of so many that anyone did
    int where = -1;         // the call most of that waiting is in
    u64 lost_ns = 0;
};

struct MpiMap {
    MpiStepRule rule;
    size_t steps = 0;                  // columns
    size_t per = 1, all = 0;           // so many steps in a column, of so many in all
    std::vector<MpiCell> cells;        // by rank (its place in MpiWaits::ranks), then step
    std::vector<MpiCell> of_rank;      // each rank's in all
    std::vector<int> late;             // by step: the rank it was held up by (its place), or -1
    std::vector<double> held_ns;       // by rank: what the others lost to it
    MpiVerdict verdict;
    const MpiCell& at(size_t rank, size_t step) const { return cells[rank * steps + step]; }
};
constexpr size_t kMpiColumns = 160;
MpiMap mpi_map(const MpiWaits& w, const MpiStepRule& rule, size_t most = kMpiColumns);

std::string mpi_time_words(double ns);  // "12.3 ms"
// "Rank 5 is slow: the others wait for it 62% of the run (12.3 s), at MPI_Allreduce, solver.c:45"
std::string mpi_verdict_words(const MpiWaits& w, const MpiMap& m);
std::string mpi_cell_words(const MpiWaits& w, const MpiMap& m, size_t rank, size_t step);
std::string mpi_step_words(const MpiMap& m, size_t step);  // "step 17", "steps 33-36", "1.2 to 1.4 s"
// The step a rank held the others up most in (the map's steps when none).
size_t mpi_worst_step(const MpiMap& m, int rank);

}  // namespace blit
