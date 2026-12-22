#pragma once
// A compiler's test suite in the Tests tab (lit with FileCheck, DejaGnu with
// GCC's directives): its tests are files with checks written in them, so a
// failure is a check (a line of the test file, what it wanted) and the text
// it looked in. Each suite's runner is a TestAdapter (tests.hpp) that has a
// SuiteKind (littests.cpp, dejagnutests.cpp); what they share is here: the
// builds a source tree has, the line of an output nearest to a pattern, and
// a failed check laid out as text. Only reading: apptest.cpp runs and shows.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct TestCase;

// A line of the text a check looked in, by its number there (from 1).
struct CheckLine {
    u32 number = 0;
    std::string text;
};

// A check that failed.
struct CheckFailure {
    std::string path;      // the file it is written in ("": the test's own)
    u32 line = 0;          // where (from 1; 0: not known)
    std::string check;     // what kind it is, as written: "CHECK-NEXT", "scan-assembler-times"
    std::string expected;  // the text or pattern it wants (lines, where it wants several)
    std::string why;       // what its tool said: "expected string not found in input"
    std::string runs;      // which of the test's runs it failed in ("-O0, -O1"; "": it has the one)
    std::vector<std::string> notes;  // more its tool said: a variable's value
    bool in_words = false;           // `expected` is blit's own words for it ("exit status 0"), not the test's
    bool unwanted = false;           // a check that the text is not there: `expected` is what must not be
    // What it looked in: its name ("<stdin>", "add3.s"), its lines (some of
    // them, while `partial`), and the number of the line that is there
    // instead of the one wanted (0: none is anything like it).
    std::string output_name;
    std::vector<CheckLine> output;
    u32 actual = 0;
    bool partial = false;
    std::string command;  // what makes the output again (a compiler's command line, or "")
};

// What a TestAdapter whose tests are such files has besides.
struct SuiteKind {
    // Run in the project's folder, with the folders of its builds as "$@":
    // the folders this runner runs in, one a line, each with its build's
    // name after a tab ("": it needs none said).
    const char* find;
    // What a failed test's output says of its checks, in order; `source`, the test file's text.
    std::vector<CheckFailure> (*checks)(const TestCase& t, std::string_view source);
    // The command (run in the test's folder) that prints the whole of what a
    // check looked in ("": there is none), and what it printed taken in.
    std::string (*again)(const TestCase& t, const CheckFailure& c);
    void (*fill)(const TestCase& t, std::string_view printed, CheckFailure* c);
    // The line (from 0) a test file says how it is run on, which its mark is
    // on (-1: it does not say, and is a test, if it is one, by where it is).
    i64 (*mark)(std::string_view source);
    // An outcome that is none of the listed tests', as one more (false: it is not one).
    bool (*unlisted)(const std::vector<TestCase>& listed, const std::string& named, TestCase* add);
};

// A command that sets "$@" to the folders of a project's builds and runs
// `then`: CMake's and configure's build folders in the folder it runs in,
// those beside it that were made from it, and `more`.
std::string suite_builds_sh(const std::vector<std::string>& more, std::string_view then);

// The line of `output` most like a pattern (a regular expression, its
// escapes and classes passed over): its index, -1 when none has enough of
// the pattern's words.
int nearest_line(const std::vector<CheckLine>& output, std::string_view pattern);
// Whether a pattern of Tcl's (or an extended regular expression) is in a
// line; -1: it uses what cannot be read here.
int pattern_in(std::string_view pattern, std::string_view line);

// A failed check as text: what it is and why it failed, then what it looked
// in with its line numbers, what was wanted set above the line that is
// there in its place. off and style as PanelHost::view_fill takes them (3 a
// heading, 4 quieter, 5 wanted, 6 there instead); at: the line (from 0) that shows it.
struct CheckPage {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    u32 at = 0;
};
CheckPage check_page(const std::string& test, const CheckFailure& c, size_t which, size_t of);

// A failed check in a line, for a list of problems and a test's row.
std::string check_line(const CheckFailure& c);

}  // namespace blit
