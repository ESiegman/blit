#pragma once
// A property-based test's failing case: read out of what the failed test
// printed, run again by itself, written into the test's file as a case it
// always tries (apptestprops.cpp has the commands). Each library of such
// tests is a row of prop_libraries(): how its failures are read, what makes
// a run of the test replay one, and how a case is written beside the test,
// where the library has a way to. Hypothesis (Python) and RapidCheck (C++)
// are the first two.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "textchange.hpp"

namespace blit {

struct PropLibrary;

struct PropCase {
    const PropLibrary* library = nullptr;
    std::string shown;  // the case on a line: "test_sum(xs=[1000], s='0')"
    std::vector<std::pair<std::string, std::string>> args;  // its arguments, as the library printed them (names and values)
    std::string said;   // the line above it: what it failed with, where a test failed in several ways
    std::string token;  // the library's own words for exactly this case ("": it gave none)
    std::string seed;   // the seed of the run that found it ("": not said)
    bool written = false;  // it is one the test's file has already
    bool drawn = false;    // some of it is drawn as the test runs, so its arguments are not all of it
};

// What a run of the test is given to replay a case.
struct PropReplay {
    std::vector<std::string> env;     // "NAME=value"
    std::vector<std::string> pytest;  // and words for pytest, where it runs the test
};

struct PropLibrary {
    const char* name;
    std::vector<PropCase> (*read)(std::string_view output);
    PropReplay (*replay)(const PropCase& c);  // (of one with a token or a seed)
    // The changes to a file's text (in its order) that write a case into the
    // test defined on line `def` (from 0), and the line it is then on; else
    // why it cannot be. Null: the library has no such thing.
    bool (*write)(std::string_view text, u32 def, const PropCase& c, std::vector<TextChange>* changes, u32* line, std::string* why);
};
const std::vector<PropLibrary>& prop_libraries();

// The failing cases in a failed test's output, each once.
std::vector<PropCase> prop_cases(std::string_view output);
// The lines of a whole run's output that say how to replay what failed in it
// (a library that says so once, as the program ends, and not test by test).
std::string prop_run_lines(std::string_view output);

// Whether a replayed test failed as it did before, by the two messages:
// addresses in them, which differ from run to run, are not compared.
bool prop_same_failure(std::string_view before, std::string_view after);

// blit's pytest plugin (blit_replay.py): has Hypothesis say each failing case
// in full, and replays the one $BLIT_REPLAY names.
extern const std::string_view kReplayPytest;

}  // namespace blit
