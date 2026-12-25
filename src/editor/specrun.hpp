#pragma once
// A recorded run held against a formal specification (spec.hpp): which
// lines of a log, spans of a trace or moments of a waveform dump are steps
// of the specification is said by a steps file beside it (bank.steps.toml);
// they are read as events, and a checker of the specification's language is
// asked how far a run of the specification can do the same, one after the
// other. What it cannot do is the first event that does not fit.
//
// The checker is asked through a specification of its own that adds the
// recorded run to the one there is, as the only steps to take (how is a
// SpecPathWay's: specquint.cpp, spectla.cpp, specalloy.cpp), and one
// question: is there a run that gets as far as this? A recorded run is cut
// into parts for that: each step, and each thing that is to hold after it.
// SpecFollower (specpath.cpp) asks for all of them first, then narrows it
// down. Text in, data out: appspecrun.cpp reads the files and runs the
// programs.
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "logtable.hpp"
#include "spec.hpp"

namespace blit {

class TraceIndex;
struct Wave;

// ---- the steps file

struct SpecSaid {  // a text of the file's, and its line
    std::string text;
    u32 line = 0;
};

// "clerk $who takes, $left left": plain text with holes in it.
struct SpecShape {
    struct Part {
        std::string text;  // the hole's name, or what stands there
        bool hole = false;
    };
    std::vector<Part> parts;
};
bool spec_shape_read(std::string_view text, SpecShape* out, std::string* why);
// Whether a text has it somewhere, and what was in its holes.
bool spec_shape_find(const SpecShape& s, std::string_view text, std::vector<LogField>* holes);

struct SpecRule {
    u32 line = 0;
    bool start = false;  // [[start]]: a run begins here
    bool end = false;    // (of a trace's span: its end, not its start)
    SpecShape text;      // (no parts: any)
    LogFilter when;
    SpecSaid does;       // the step, in the specification's language ("": none, only what is seen)
    std::vector<SpecSaid> then;  // what holds after it
};

struct SpecSteps {
    SpecSaid spec, run;   // the files, from the steps file's folder ("" not said)
    SpecSaid clock;       // of a dump: its signal
    bool falling = false;
    SpecSaid init;        // the specification's first states, where it is not called as usual
    std::string scope;    // (Alloy: what comes after `for`)
    std::vector<SpecSaid> hidden;  // steps that are not recorded, which may come between any two
    std::vector<std::string> is_signed;  // signals read as signed numbers
    std::map<std::string, std::map<std::string, std::string>> values;  // a field's values as the specification writes them
    std::map<std::string, std::string> atoms;  // (Alloy: the signature a field's values are of)
    std::vector<SpecRule> rules;
};
// What is wrong with it in `wrong` (its paths left empty); false: it cannot be used.
bool spec_steps_read(std::string_view toml, SpecSteps* out, std::vector<BuildProblem>* wrong);
inline constexpr std::string_view kSpecStepsEnd = ".steps.toml";
// A first one for a specification: a step for each action it defines. "": it defines none.
std::string spec_steps_first(std::string_view language, std::string_view text, std::string_view file, std::string_view run);

// ---- what was recorded

// A thing recorded that is a step of the specification, or is to agree with it.
struct SpecEvent {
    SpecRecord is;     // where and when it was, its step ("": none) as it is shown
    i64 ns = 0;        // when, by its own clock
    LogClock clock = kLogNoClock;
    u32 rule = 0;      // the line of the steps file that takes it
    bool start = false;
    std::vector<std::string> then;       // what is to hold, as it is shown
    std::string does_code;               // and both as the checker is given them (they differ by Alloy's atoms)
    std::vector<std::string> then_code;
    std::string fault;  // they could not be written: why
};

struct SpecRecorded {
    std::vector<SpecEvent> events;
    std::string file;
    u64 looked = 0;  // the lines, spans or moments looked at
    std::string what;  // "lines", "spans", "clock edges"
    std::map<std::string, std::pair<std::string, std::string>> atoms;  // (Alloy: a variable's name, its signature and what was recorded)
    bool more = false;  // there was more than could be kept
};

// Each of them puts a run's events in `out`. False, and what is wrong: a
// signal the dump has not (a problem of the steps file's, by its line).
// `language`: how a text and a truth are written.
bool spec_run_log(const SpecSteps& s, std::string_view language, std::string_view log, SpecRecorded* out);
bool spec_run_trace(const SpecSteps& s, std::string_view language, const TraceIndex& ix, bool wall_clock, SpecRecorded* out);
bool spec_run_wave(const SpecSteps& s, std::string_view language, const Wave& w, SpecRecorded* out, std::vector<BuildProblem>* wrong);  // (hold the wave's lock shared)

// The events of each run in it: from one [[start]] to the next (no such
// rule: all of them are one). Those before the first start are left out.
std::vector<std::vector<SpecEvent>> spec_runs(const SpecSteps& s, std::vector<SpecEvent> events);

// ---- held against the specification

// A run cut into parts, in order: a step taken, or what is to hold there.
struct SpecPathPart {
    enum Kind : u8 { kStep, kAfter, kSeen };
    u8 kind = kStep;   // (kAfter: right after its step; kSeen: before the next one, whatever hidden steps came since)
    u32 event = 0;     // of the run's
    std::string code;  // in the specification's language
    std::string text;  // as it is shown
    u32 rule = 0;      // the steps file's line it is from
};
struct SpecPath {
    std::vector<SpecPathPart> parts;
    std::vector<SpecSaid> hidden;
    std::string init, scope;
    std::map<std::string, std::pair<std::string, std::string>> atoms;
};
SpecPath spec_path(const SpecSteps& s, const SpecRecorded& r, const std::vector<SpecEvent>& run);

// A question to a checker: a script for sh, what it reads on its input (the
// copy of the specification), and which part each line of that is from.
struct SpecQuestion {
    std::string script, input;
    std::vector<int> part_of;  // by line, from 0: a part (-1: none of them)
    u32 own = 0;               // how many of its lines, from the first, are the specification's
};
struct SpecAnswer {
    bool ran = false;      // it looked for one (else: faults, or why)
    bool reached = false;  // there is a run that gets there
    int at_least = -1;     // one gets this far (-1: not known)
    int none = -1;         // and none this far
    SpecTrace trace;       // the run that gets there (or to at_least; no states: not told), its states' `part` the last step done, -2 - k: hidden step k
    std::vector<BuildProblem> faults;  // in the texts (spec_path_faults)
    std::string why;
    std::string output;
};
// How a checker is asked whether a run can do the first `parts` of a path.
struct SpecPathWay {
    size_t most;           // the steps a run may have
    const char* searched;  // how it looks, in words
    const char* doubt;     // what "it does not fit" leaves open ("": nothing)
    std::vector<std::string_view> before;  // the words before a name that is defined (spec_defined_at)
    SpecQuestion (*ask)(const SpecAsk& ask, const SpecPath& path, size_t parts);
    SpecAnswer (*read)(const SpecAsk& ask, const SpecPath& path, size_t parts, const SpecQuestion& q, std::string_view out);
};

// One run, asked about until it is settled.
class SpecFollower {
public:
    SpecFollower(const SpecPathWay& way, SpecAsk ask, SpecPath path);
    bool next(SpecQuestion* q);       // the next question (false: it is settled)
    void heard(std::string_view out);  // and what it said
    size_t asked() const { return asked_; }

    // Settled: how many parts fit, the run that does so; nothing could be
    // asked: faults and why.
    bool checked() const { return low_ >= 0; }
    size_t fits() const { return static_cast<size_t>(std::max(0, low_)); }
    const SpecPath& path() const { return path_; }
    SpecTrace trace;
    std::vector<BuildProblem> faults;
    std::string why;     // (checked, and not all fits: what the checker said went wrong at that part)
    std::string output;

private:
    const SpecPathWay& way_;
    SpecAsk ask_;
    SpecPath path_;
    SpecQuestion q_;
    int low_ = -1, high_ = 0;  // a run gets to low_ (-1: none is known), none to high_
    size_t goal_ = 0, asked_ = 0;
    bool traced_ = false, done_ = false;
};

// The runs as a report: a property each, its steps with where each was
// recorded, and the event that does not fit.
struct SpecRunResult {
    std::vector<SpecEvent> events;
    std::unique_ptr<SpecFollower> followed;
    size_t left_out = 0;  // events past the most a checker can be given
};
SpecReport spec_run_report(const SpecChecker& c, const SpecSteps& s, const std::string& spec, const std::string& steps_file, const std::string& spec_text, const SpecRecorded& r, std::vector<SpecRunResult> runs, size_t runs_before);

// ---- what the checkers' ways share

// The first parts of a path by its steps: what is to hold in the state after
// each (0: the first state), by the parts' numbers.
struct SpecPathCut {
    std::vector<int> steps;  // each step's part ([0] is step 1's)
    std::vector<std::vector<int>> after, seen;  // [k]: after k steps
};
SpecPathCut spec_path_cut(const SpecPath& p, size_t parts);
// Text put together line by line, with the part each line is of.
struct SpecCode {
    std::string text;
    std::vector<int> part_of;
    void put(std::string_view lines, int part = -1, std::string_view indent = {});  // (whole lines)
};
// One of these names by how many steps are done (blit_at), as a definition of
// its own: they are chosen among eight at a time, since a checker's reading of
// one long choice can take the square of its length. Its name comes back.
struct SpecChoice {
    const char *lead, *is, *when, *then, *other;  // "action ", " = ", "if (", ") ", " else "
};
std::string spec_path_choice(SpecCode* c, std::vector<std::string> names, const SpecChoice& how, const std::string& as);
// Of a trace whose states count the steps done in blit_at and say in
// blit_did how each came (0: a recorded step, k: hidden step k): what they
// say put in `part`, and the variables taken out.
void spec_path_states(const SpecPathCut& cut, SpecTrace* t);
// Errors in the copy (a file called `copy`), by their lines there: the
// specification's own at its file; one in the run's part with an empty path
// and the number of the part it is in, from 1, as its line (0: none).
void spec_path_faults(std::vector<BuildProblem>* faults, std::string_view copy, const std::string& file, const SpecQuestion& q);
inline constexpr int kSpecHiddenMost = 10;  // the hidden steps there may be between two recorded ones
extern const SpecPathWay kSpecPathQuint, kSpecPathTlc, kSpecPathAlloy;

}  // namespace blit
