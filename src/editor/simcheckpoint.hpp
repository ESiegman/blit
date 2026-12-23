#pragma once
// A simulation with checkpoints: what blit writes into the folder of a run
// (.blit/checkpoints/NAME) for a simulator to save the design's state at
// chosen times, and to go on from one of them after a change to the design.
//
// The design is told from its testbench by checkpoint_design. Where they
// meet, copies of the testbench's sources have blit_checkpoint_cut beside
// each instance (checkpoint/blit_checkpoint.sv says how it is done). A
// simulator is a row (kTools in the .cpp): what it is told is a macro it
// has, the part that reads and writes the design's variables
// (checkpoint/blit_checkpoint_vpi.c through VPI, blit_checkpoint_main.cpp a
// main program of a Verilator model), and how that is built in. Knows no
// window and starts nothing.
//
//   build.sh, run.sh    what is run, in the project's folder
//   src/                the testbench's sources with the cuts in them
//   run/                a run's own: plan.txt, kinds.txt, starts.txt and
//                       instances.txt it is given; the cuts' files, state-N.txt, raw.vcd,
//                       restored.txt and unusable.txt it writes
//   design.txt, config.txt, base.vcd   what the checkpoints are of
//   waves.vcd           what the wave tab shows
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "checkpointdesign.hpp"
#include "common.hpp"
#include "svconfig.hpp"

namespace blit {

// run.sh's status where the checkpoint cannot be used after all (run/unusable.txt says why).
constexpr int kCheckpointUnusable = 97;

// When checkpoints are saved: at times, every so long, or both (femtoseconds).
struct CheckpointTimes {
    std::vector<u64> at;
    u64 every = 0;
    bool empty() const { return at.empty() && !every; }
};
// "every 10us", "1us 2.5us", "every 1ms, 40us" (a number alone: ns).
bool checkpoint_times_read(std::string_view text, CheckpointTimes* out, std::string* why);
std::string checkpoint_time_text(u64 fs);  // "2.5 us"

// The simulators there is a part for, "Verilator or Icarus Verilog"; whether one is; the macros it has of its own.
std::string checkpoint_simulators();
bool checkpoint_simulator(std::string_view tool);
std::map<std::string, std::string, std::less<>> checkpoint_defines(const SimConfig& c, const FileList& list);

struct CheckpointRun {
    std::vector<std::pair<std::string, std::string>> files;  // (from the folder; each written only where it differs, so that a build is made only of what changed)
    std::string build, run;                                  // the scripts' whole paths
    std::string config;                                      // config.txt: what else a run's outcome is made of
};
// What to write into `dir` to run `c` (no command of its own) in `root`,
// saving at `times`, or going on from `from` ("state-3.txt"; "": from the
// start). A design with no cuts is run whole, with no checkpoint.
bool checkpoint_run(const SimConfig& c, const FileList& list, const CheckpointDesign& design, const std::string& root, const std::string& dir, const CheckpointTimes& times, const std::string& from,
                    CheckpointRun* out, std::string* why);
// One of its sources with the cuts put in and its waves sent to `vcd`: the
// same lines ("": it stays as it is).
std::string checkpoint_source(const CheckpointDesign& d, const CheckpointSource& s, const std::string& vcd);

// A checkpoint's file: when it is of (its first line).
struct CheckpointSaved {
    std::string file;
    u64 fs = 0;
};
bool checkpoint_saved_read(std::string_view text, u64* fs);
// The last one before a time (null: none is).
const CheckpointSaved* checkpoint_before(const std::vector<CheckpointSaved>& all, u64 fs);

// run/restored.txt.
struct CheckpointRestored {
    struct New {
        std::string path, value;
        u32 bits = 0, words = 0;
        bool starts = false;  // (value: what its reset or its declaration gives; else what it had)
    };
    u64 fs = 0;
    std::vector<New> added;
    std::vector<std::string> gone;
    u32 back = 0;
};
bool checkpoint_restored_read(std::string_view text, CheckpointRestored* out);

// What a run says on its page.
struct CheckpointPage {
    std::string name, simulator, whole;  // (whole: why the run was a whole one, "" it was asked for)
    std::vector<CheckpointSaved> saved;
    std::vector<std::string> cautions, cuts;
    std::optional<CheckpointRestored> restored;
    CheckpointChange change;
    std::string check;  // (what the comparison with a full run said)
};
std::string checkpoint_markdown(const CheckpointPage& p);

}  // namespace blit
