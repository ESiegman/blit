#pragma once
// Which lines of a program lose precision, and which of its results they
// spoil, as a checker of floating-point accuracy finds them. A checker is a
// row of precision_checkers(): the Valgrind tool it is, the machines it runs
// on, and a PrecisionRun, which says what to run next and reads what came of
// it. All of them fill in one PrecisionReport, which is what is shown
// (precisionview.cpp). Text in, data out: appprecision.cpp runs the
// programs, on this machine or another.
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "buildscan.hpp"
#include "common.hpp"

namespace blit {

struct ViewText;

struct PrecisionPlace {
    std::string file;  // as the checker gives it: often a name with no folder; "" not known
    u32 line = 0;      // from 1; 0: not known
    std::string function;
    bool operator==(const PrecisionPlace&) const = default;
};

// A value an operation was given when it lost precision.
struct PrecisionInput {
    std::string name;       // as it is in the loss's expression
    std::string low, high;  // the values with which it went wrong lay between these ("" not known)
    std::string example;
};

// An operation that loses precision.
struct PrecisionLoss {
    enum Kind : u8 {
        kError,    // `bits` of what it computes are wrong
        kCancels,  // its operands' leading `bits` (at least) are the same, and cancel
        kRounds,   // its rounding alone changes a result, by `bits`
    };
    PrecisionPlace at;
    Kind kind = kError;
    double bits = -1;       // on average (-1: not known)
    double most = -1;       // at worst
    bool to_zero = false;   // (kCancels: nothing at all was left)
    u64 times = 0;          // it ran (0: not known)
    std::string called;      // the operation is this function of a library, called at `at` ("": the line's own)
    std::string expression;  // what it computes, from what was computed before it too ("" not known)
    std::vector<PrecisionInput> inputs;
};

// Something the program did with a number that had gone wrong.
struct PrecisionResult {
    enum Kind : u8 { kPrinted, kBranch, kInteger, kOther };
    PrecisionPlace at;
    Kind kind = kPrinted;
    std::string value;   // the number, as it was printed ("" not known)
    u32 nth = 0;         // the nth number of the output, or of its call (0: not known)
    double bits = -1, most = -1;
    i32 digits = -1, digits_hold = -1;  // of a printed number: how many it has, how many of them can be trusted
    u64 times = 0, wrong = 0;           // it was done, and went the wrong way (a comparison, an integer)
    std::vector<size_t> causes;         // PrecisionReport::losses, the worst first
};

struct PrecisionReport {
    std::string checker, program;
    std::vector<PrecisionLoss> losses;      // the worst first
    std::vector<PrecisionResult> results;   // those that lost something
    std::vector<std::string> notes;         // what the reader should know of the run
};

// The losses in order, the worst first, the results' causes following them.
void precision_sort(PrecisionReport* r);

// ---- running a checker

struct PrecisionTarget {
    std::string valgrind;  // the Valgrind that has the checker
    std::string program;
    std::string args;      // for sh, as they are typed
};

// One run of sh: a script, and what it reads.
struct PrecisionStep {
    std::string script, input;
    std::string doing;  // what it is for, in a few words
};

class PrecisionRun {
public:
    virtual ~PrecisionRun() = default;
    // What to run next; none once the report is whole.
    virtual std::optional<PrecisionStep> next() = 0;
    // What that said. False: the check cannot go on, for the reason in `why`.
    virtual bool take(std::string_view out, std::string* why) = 0;
    virtual PrecisionReport report() = 0;
};

struct PrecisionChecker {
    const char* id;                      // --tool=
    const char* name;
    std::vector<const char*> commands;   // the names its Valgrind may go by on PATH
    std::vector<const char*> machines;   // those it runs on, as `uname -sm` names them
    const char* tells;                   // what it is good for
    const char* home;                    // where to get it
    std::unique_ptr<PrecisionRun> (*start)(const PrecisionTarget& target);
};
const std::vector<PrecisionChecker>& precision_checkers();

std::unique_ptr<PrecisionRun> herbgrind_run(const PrecisionTarget& target);
std::unique_ptr<PrecisionRun> verrou_run(const PrecisionTarget& target);

// Which checkers a machine has. The script asks (folders: looked in before
// PATH, a Valgrind's own or its bin).
struct PrecisionFound {
    std::string machine;                       // its `uname -sm` ("": it did not answer)
    std::map<std::string, std::string> tools;  // by checker's id: its Valgrind
};
std::string precision_probe(const std::vector<std::string>& folders);
PrecisionFound precision_found(std::string_view out);
// Why there is nothing to check with, and what would help.
std::string precision_missing(const PrecisionFound& found, const std::string& host);

// ---- where the lines are: the checkers name most files without a folder

// The files to be found, by name; the script that lists each file of a
// project with one of the names; and the report with the paths put in. Of
// several files with a name it is the one whose text (`read`) has the
// function named, on that line or before it. `prefix` goes before each path
// ("ssh://host", of another machine's).
std::vector<std::string> precision_files(const PrecisionReport& r);
std::string precision_find(const std::vector<std::string>& names);
void precision_places(PrecisionReport* r, std::string_view listed, const std::string& prefix, const std::function<std::string(const std::string& path)>& read);

// ---- what is shown (precisionview.cpp)

// A line's note, after its text: the worst it does, and the inputs that make it.
std::string precision_note(const PrecisionReport& r, const std::string& path, u32 line);
// The lines of a file that have one.
std::vector<u32> precision_lines(const PrecisionReport& r, const std::string& path);
// The lines as problems, each result it spoils in its notes.
std::vector<BuildProblem> precision_problems(const PrecisionReport& r);
// The whole report as a tab's text, and what each of its lines is of.
struct PrecisionRow {
    i64 loss = -1, result = -1;
};
void precision_text(ViewText* t, std::vector<PrecisionRow>* rows, const PrecisionReport& r, const std::string& root, const std::function<std::string(const PrecisionPlace&)>& source);
std::string precision_headline(const PrecisionReport& r);
// "x.c:7", or what is known of a place.
std::string precision_at(const PrecisionPlace& p);
// A loss, and a result, in a few words.
std::string precision_words(const PrecisionLoss& l);
std::string precision_words(const PrecisionResult& x);
// What a result is: "number 2 printed, 1.5e-07", "a comparison".
std::string precision_named(const PrecisionResult& x);

// ---- what the checkers' runs share

// A script's output in parts, each after a line that names it: what
// precision_part() writes.
std::string precision_part(std::string_view name, std::string_view command);
std::map<std::string, std::string> precision_parts(std::string_view out);
// A script that runs the program under a checker with these options, in a
// folder of its own, $d, that is gone at its end; then `after`. Its parts:
// "status", "out" (what the program printed), "err".
std::string precision_script(const PrecisionTarget& target, const std::string& tool, const std::string& options, const std::string& after);
// What a checker that did not run said of it ("" if it ran).
std::string precision_failed(const std::map<std::string, std::string>& parts);

struct PrintedNumber {
    std::string text;
    double value = 0;
    i32 digits = 0;    // significant
    double unit = 0;   // the last digit's weight
};
std::vector<PrintedNumber> printed_numbers(std::string_view out);
// How many of a number's digits another run's agrees with (all of them:
// a.digits; the last one may be off by one).
i32 digits_that_hold(const PrintedNumber& a, const PrintedNumber& b);

}  // namespace blit
