#pragma once
// A compiler's passes, one after another: the IR after each, what each
// changed, any two of them compared, and the pass that added or removed a
// line. The pass stepper (apppasses.cpp) knows only what is here, and no
// compiler: each family of compilers has a recorder in a file of its own
// (irpassesllvm.cpp, irpassesmlir.cpp, irpassesgcc.cpp), which alone knows
// how its compilers are asked for the IR after every pass and how they
// print it. A new one is a new file that ends with BLIT_PASSES(...), and a
// line in CMakeLists.txt.
//
// A recording is kept by function: a compiler prints the function a pass
// ran on far more often than the whole file, so each function has its texts,
// each from the step that made it on, and the file at a step is all of
// theirs at that step.
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "ir.hpp"

namespace blit {

// A function's text from one step on (or that it is gone).
struct PassText {
    u32 step = 0;
    bool gone = false;
    std::string lang;           // the IR it is in, its adapter's id (GCC goes from one to another)
    std::string text;           // (no newline at its end)
    std::vector<u32> line;      // each line's in the source, from 1 (0: none, or another file's)
    u32 added = 0, removed = 0;  // lines, against the text before it (none: only its values' numbers differ)
};
struct PassUnit {
    std::string name;            // the function as the IR names it ("": what is in no function)
    std::vector<PassText> texts;  // in the order of their steps
    // Its text after a step (null: it is not there yet, or no more).
    const PassText* at(u32 step) const;
    // The text a step gave it (null: that step changed nothing in it).
    const PassText* made_by(u32 step) const;
};
struct PassStep {
    std::string name;       // the pass, as the compiler names it
    std::string detail;     // the pass with its options, where more is known
    std::string on;         // what it ran on, where that is not a function (a loop in one)
    std::vector<u32> units;  // the functions it ran on (none: the whole file)
    std::string note;       // what is known of its change where the compiler does not print it
    bool changed = false;   // it changed a line, or the compiler says that it changed something
    bool ran_on(u32 unit) const;
};
// How values are named that the compiler numbers again in each text, so that
// another number alone is no change: they are not; %5, %arg3 and ^bb2; s_16
// and _4 (with <bb 4>).
enum class PassNumbers : u8 { kStay, kSigned, kSuffix };
struct PassRecord {
    std::vector<PassStep> steps;  // the first is the IR as the passes got it
    std::vector<PassUnit> units;
    PassNumbers numbered = PassNumbers::kStay;
    std::string stopped;          // what the compiler said as it stopped in the middle ("": it did not)
};

// Lines added and removed by a step, in one function or (~0) all.
struct PassCount {
    u32 added = 0, removed = 0;
};
PassCount pass_count(const PassRecord& r, u32 step, u32 unit = ~0u);
// The steps to list for a function (~0: all): those that ran on it or on the
// whole file, and the first.
std::vector<u32> pass_steps_of(const PassRecord& r, u32 unit);
// The next step from `step` that changed a function (~0: anything), that way
// (by: 1 or -1); `step` itself: there is none.
u32 pass_next(const PassRecord& r, u32 step, int by, u32 unit = ~0u);
// The function with code of a line of the source, as the passes got it (~0: none).
u32 pass_unit_of_line(const PassRecord& r, u32 line);

// Two steps compared: the text of the second with the lines it no longer has
// of the first in their places.
struct PassDiff {
    std::string lang, text;
    std::vector<u32> line;    // each line's in the source, as PassText's
    std::vector<u8> sign;     // each line: 0 in both, 1 added, 2 removed
    std::vector<u32> hunks;   // the first line of each change
    PassCount count;
};
PassDiff pass_diff(const PassRecord& r, u32 from, u32 to, u32 unit = ~0u, bool with_removed = true);

// The steps that added or removed a line with a text in it (one it has only
// moved is neither), in order; one at the first step was there from the start.
struct PassHit {
    u32 step = 0, unit = 0;
    bool added = true;
    std::string line;  // without its indentation
};
std::vector<PassHit> pass_find(const PassRecord& r, std::string_view text, u32 unit = ~0u);

// ---------------------------------------------------------------- a recorder

// What a recorder says as it reads a compiler's output: the functions as the
// passes got them, then each step and the functions after it.
class PassReader {
public:
    explicit PassReader(PassNumbers numbered);
    // A pass ran: on the whole file, or on the functions named.
    void step(std::string name, std::string detail = {}, std::string on = {}, const std::vector<std::string>& units = {});
    // A function's text after the step (one that is as it was is no change).
    void unit(std::string_view name, std::string lang, IrShown shown);
    // The functions given since the step are all there are now; one of them is gone.
    void whole();
    void gone(std::string_view name);
    // The functions there are at the end, where the compiler does not say
    // which it dropped on the way: another is gone from the step that took
    // the last mention of it, as `sign` starts one (@name).
    void ended(const std::vector<std::string>& names, char sign);
    // The step changed something that it does not print.
    void hidden(std::string note);
    void stopped(std::string said) { out_.stopped = std::move(said); }
    PassRecord take();

private:
    u32 find(std::string_view name);
    void put(u32 unit, PassText t);
    PassRecord out_;
    std::unordered_map<std::string, u32> by_name_;
    std::vector<u32> given_;  // (since the step)
    bool began_ = false;      // (there is a text from before the first pass)
};

struct PassRecorder {
    std::string name;   // as the list to choose from has it ("LLVM passes")
    std::string ir;     // the adapter whose compilers it asks (ir.hpp), by its id
    std::string began;  // what the first step is called
    PassNumbers numbered = PassNumbers::kStay;
    // A compile command (as IrAdapter::command takes) made into one that
    // writes the recording to its standard output.
    std::vector<std::string> (*command)(std::vector<std::string> compile);
    // A recording read; `source`: the file's path, for its lines.
    void (*read)(std::string_view output, std::string_view source, PassReader& out);
    // Whether a file is a recording made elsewhere, by its name and how it starts.
    bool (*recorded)(std::string_view name, std::string_view text);
    // Such a file's whole recording, where it is only one step's: a command
    // for its machine, which writes it as `read` takes it (none: its text is all).
    std::vector<std::string> (*gather)(const std::string& file) = nullptr;
    // For a file of the IR itself: the tool that runs passes over one (as a
    // RUN line in the file may name it, by the end of its name), what to ask
    // for where no line says, and a command of that tool made into one that
    // writes the recording to its standard output.
    std::string tool = {}, tool_default = {};
    std::vector<std::string> (*tool_command)(std::vector<std::string> words) = nullptr;
};
const std::vector<const PassRecorder*>& pass_recorders();  // in the order of their BLIT_PASSES
PassRecord pass_read(const PassRecorder& by, std::string_view output, std::string_view source);

// The command a file of an IR says it is tested with (its first RUN line
// whose program is the tool's), ready to run on `file`: without what it is
// piped to, and what it reads and writes ("": none).
std::string pass_run_line(const PassRecorder& by, std::string_view text, const std::string& file);

// For recorders: a command whose standard error is the recording, as one
// that writes it to its standard output, and fails as the command does
// unless there is a recording with `mark` in it all the same (a pass that
// crashed is the one to look at), then ended by a line kPassStopped and what
// was said last. `more`: options an older compiler may not know, left out
// where it fails with them. `end`: what it writes to its standard output
// after the recording, after a line kPassEnd.
std::vector<std::string> pass_from_errors(std::vector<std::string> command, const std::string& mark, const std::string& more = {}, bool end = false);
inline constexpr std::string_view kPassStopped = "@@ stopped", kPassEnd = "@@ end";

struct PassesAdded {
    PassesAdded(int order, PassRecorder r);
};
#define BLIT_PASSES(name, order, ...)       \
    extern const PassesAdded name##_passes; \
    const PassesAdded name##_passes{order, __VA_ARGS__};

}  // namespace blit
