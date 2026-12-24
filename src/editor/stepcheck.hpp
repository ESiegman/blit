#pragma once
// A program run again and again, to find the first step whose result is not
// what it was in the first run: a race, a sum in another order, memory never
// written. A step is a GPU kernel, and its result the buffers it changed. A
// small library of blit's (stepcheck/blit_steps.c, which knows HIP, CUDA and
// OpenCL, and what a program says itself) is built on the program's machine
// and loaded into it. First each kernel is waited for, so that the one at
// fault is known; if none changes then, only the program's own waits are, so
// that kernels overlap as they always do. Text in, data out:
// appstepcheck.cpp runs the script and shows the report.
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "buildscan.hpp"
#include "common.hpp"

namespace blit {

struct ViewText;

struct StepsAsk {
    std::string command;  // for sh, in the project's folder
    u32 runs = 10;
};
// "20" and its limits; false and why.
bool steps_runs_parse(std::string_view typed, u32* runs, std::string* why);
std::string_view steps_library();  // blit_steps.c's text, which the script reads
std::string steps_script(const StepsAsk& ask);

struct StepPlace {
    std::string function, file;  // (file "": not known)
    u32 line = 0;
};

// A value that was not the same.
struct StepValue {
    u64 index = 0;  // in values of the buffer's type
    std::string first, other;
};
struct StepBuffer {
    u64 ordinal = 0;      // the how manieth the program made (0: its own, given to blit_step)
    u64 bytes = 0;        // (0: its two contents were not kept, and nothing below is known)
    std::string type;     // what its values are read as: one of steps_types()
    u64 values = 0, differ = 0;  // of that type
    std::vector<StepValue> some;
    std::string first_file, other_file;  // its two contents, on the program's machine
    struct Piece {
        u64 at = 0;       // in bytes
        u64 first = 0, other = 0;  // 8 bytes of each, the lowest first
    };
    std::vector<Piece> pieces;           // the first that differ
    u64 units[3] = {};                   // how many pieces of 2, 4 and 8 bytes differ
};
// The types a buffer can be read as, the first the one that fits most; and
// one read as another. blit is told no type: what the numbers look like
// decides (steps_guess).
const std::vector<std::string>& steps_types();
std::string steps_guess(const StepBuffer& b);
void steps_read_as(StepBuffer* b, const std::string& type);

struct StepsReport {
    enum What : u8 {
        kSame,     // nothing changed
        kResult,   // the step's own result
        kGiven,    // what the host had put in its buffers before it
        kOrder,    // another step came, or other buffers
        kNoSteps,  // no step was seen
    };
    std::string command;
    std::string error;          // it could not be done; the rest says nothing then
    u32 runs = 0;               // that were made (of each kind)
    u64 steps = 0;              // the first run's
    What what = kSame;
    bool overlapping = false;   // found, or looked for, with only the program's own waits
    u64 step = 0;               // which, from 1
    std::string name, before;   // it, and the step before it ("": it is the first)
    std::string other_name;     // (kOrder: what came instead; "" nothing)
    char kind = 'k';            // k a kernel, w a wait, h the program's own
    u32 changed_runs = 0;       // runs that differed from the first, somewhere
    std::vector<StepPlace> places;      // where it was called, the nearest first
    std::vector<std::string> launched;  // (a wait's: the kernels launched since the wait before)
    std::vector<StepBuffer> buffers;
    std::string printed_first, printed_other;  // the first line printed that differs ("" both: none)
    std::vector<std::string> notes;
};

// The script's output, taken a line at a time.
class StepsReader {
public:
    // False for a line that says nothing new of how far it is.
    bool line(std::string_view l);
    const std::string& doing() const { return doing_; }  // "run 3 of 10"
    StepsReport report(const StepsAsk& ask) const;

private:
    std::string doing_;
    std::map<std::string, std::vector<std::string>> parts_;
    std::vector<std::string>* into_ = nullptr;
};

// ---- what is shown

std::string steps_headline(const StepsReport& r);
// The place to look at: the nearest in the project's folder, else the nearest (-1: none is known).
i64 steps_place(const StepsReport& r, const std::string& root);
// The step as a problem there (none: nothing changed, or no place is known).
std::vector<BuildProblem> steps_problems(const StepsReport& r, const std::string& root);
// The report as a tab's text, and what each line is of.
struct StepsRow {
    i64 place = -1, buffer = -1;
};
void steps_text(ViewText* t, std::vector<StepsRow>* rows, const StepsReport& r, const std::string& root);

}  // namespace blit
