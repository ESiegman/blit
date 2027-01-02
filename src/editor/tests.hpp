#pragma once
// A project's tests, as its runners list them, and what a run of them
// reported: CTest (and so GoogleTest, Catch2 and doctest tests registered
// with it) and pytest. Only reading here: the Tests tab (apptest.cpp) runs
// the commands, on a thread and in the output terminal.
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct TestCase {
    // kOutput: one a task's output gave (GoogleTest's, Catch2's, doctest's,
    // Unity's) that no runner here has: under the task's name and its
    // framework, run by running the task (its key, task_key's, as dir).
    // kFormal: an .sby file's task (formal.hpp); kHdl: a runner's of those
    // below (VUnit's, SVUnit's, init.lua's), named in kind.
    // kFramework: one of a test program's own (GoogleTest's, Catch2's,
    // doctest's), as it lists them when asked (its CTest test runs them all
    // at once): run alone by its own filter, its program's report read.
    // kSuite: one of a test file's of a language's own runner, named in
    // framework (jstests.hpp: Vitest's, Jest's): dir is the folder it runs
    // in, cwd that folder as the system resolves it (what the report's paths
    // begin with), file and names which one.
    // kHardware: one of a *.hw.lua file's (hwtests.hpp), listed once for each
    // board: target is the run configuration's name, file and source its file
    // from the project's folder and in full.
    enum Runner : u8 { kCTest, kPytest, kOutput, kFormal, kHdl, kFramework, kSuite, kHardware };
    enum Result : u8 { kNotRun, kPassed, kFailed, kSkipped };
    Runner runner = kCTest;
    std::string id;     // what its runner calls it: CTest's name, pytest's node id (path::Class::name)
    std::string name;   // what the tab shows: the id's last part
    std::string group;  // what it is listed under: CTest's build folder, pytest's file
    std::string dir;    // CTest: the build folder it is run in
    std::vector<std::string> command;  // CTest: the program and its arguments (what is debugged)
    std::string cwd;                   // and where it runs (CTest's WORKING_DIRECTORY); kFormal: the .sby file's name, kHdl: its runner's name
    std::vector<std::string> env;          // CTest's ENVIRONMENT ("NAME=value"; kFramework: its CTest test's)
    std::vector<std::string> env_changes;  // and its ENVIRONMENT_MODIFICATION ("NAME=op:value": set, unset, path_list_prepend...)
    // CTest's other properties, each with its values: those that say how the
    // test is judged (WILL_FAIL, PASS_REGULAR_EXPRESSION, TIMEOUT...), and its
    // fixtures and what it must not share (FIXTURES_REQUIRED, RUN_SERIAL...).
    std::vector<std::pair<std::string, std::vector<std::string>>> ctest_judged, ctest_shared;
    std::string waves;                 // a counterexample's trace, as the last run wrote it (kFormal)
    std::string framework;             // kFramework: "GoogleTest", "Catch2", "doctest"
    std::string file;                  // kSuite: its test file, from dir
    std::vector<std::string> names;    // and its names, from the outermost suite's in, as jstests.hpp's match has them
    std::string ctest;                 // (and the CTest test that runs all of its program's)
    Result result = kNotRun;
    std::string message;  // a failure's, as its report gave it
    std::string failure_text;  // the report's failure element's own text, whole (matlab.unittest's diagnostics)
    double seconds = 0;
    std::string fail_path;  // (pytest's, as blit's plugin says it: where in its file it failed)
    u32 fail_line = 0;
    std::string failure_output;  // that text, then what the test printed (system-out, system-err), at most 64 KB: what the failure view shows
    bool flaky = false;   // it has failed and passed with nothing saved between (or failed on a run after passing)
    // An adapter's (below), kHdl: who reads and runs it; its program as the
    // runner names it, the folder that runs in, the source file it is made from.
    const struct TestAdapter* adapter = nullptr;
    std::string target, home, source;
    std::string stats;    // (a hardware test's figures; a property-based test's, Hypothesis's: "100 cases, 97 unique, 3 gave up", as its last run observed)
};

struct TestOutcome;
// The class around a place in a test file, in the words of its language:
// GoogleTest's suite, a fixture of Catch2's or doctest's, a Rust module, a
// testify suite, a describe.
struct TestClass {
    std::string name;        // ("": none there)
    std::vector<u32> lines;  // where its tests are defined (from 0), as `defs` has them
};
// A runner whose tests are more than names: the program each is in (names
// are a program's own), the file it is written in, a program that can be
// debugged. A language's runner is one of these (cargotests.hpp has
// Rust's), beside its row of commands below; the Tests tab asks it and
// knows no language itself.
struct TestAdapter {
    const char* extension;              // the source files its tests are written in (".rs"; whole names, "/BUILD.bazel|/BUILD")
    std::vector<std::string> programs;  // what it runs: one not installed is said
    // What its `list` printed, as tests: id, name, group, command (the
    // program and the arguments that run that test alone), target, home and source.
    std::vector<TestCase> (*list)(std::string_view printed);
    // The command that runs these (`every`: they are all of the folder's),
    // writing what it reports to the file `report`.
    std::string (*run)(const std::vector<const TestCase*>& tests, bool every, const std::string& report);
    std::vector<TestOutcome> (*report)(std::string_view text);
    // Whether an outcome's class (or an output's program) is a test's
    // program: 2, it is; 1, it may be, built again since it was listed; 0, no.
    int (*program)(const TestCase& t, std::string_view named);
    // The command that builds a test's program for the debugger ("": a test
    // with no program), and what it printed read: the program, and the
    // environment ("NAME=value") the runner would give it.
    std::string (*build)(const TestCase& t);
    std::string (*built)(const TestCase& t, std::string_view printed, std::vector<std::string>* env);
    // Where tests are written in a file's text (line from 0, name), and
    // whether a test is that definition's in that file (its cases too).
    std::vector<std::pair<u32, std::string>> (*defs)(std::string_view text);
    bool (*defined)(const TestCase& t, const std::string& path, std::string_view def);
    // One whose tests are files with checks in them (checkfail.hpp), found by
    // a project's builds rather than by `detect`; `extension` is "" then.
    const struct SuiteKind* suite = nullptr;
    // Whether a test's program is made from a file, where its list says that:
    // that file's C++ tests are then run and debugged as that test (null: not said).
    bool (*made_from)(const TestCase& t, const std::string& path) = nullptr;
    // Listing them runs the project's own code (Bazel's rules): not before the
    // folder is trusted (trust.hpp).
    bool trusted = false;
    // What the debugger is given in the environment beside what `built` says ("NAME=value").
    std::vector<std::string> debug_env = {};
    // A project of its kind in another one's folder is listed by itself,
    // unless the one around it has this file (Go's go.work: a workspace's
    // modules are listed with it); "": it is always in the other's list.
    const char* apart_unless = "";
    // The class around a line of such a file (null: its tests are in none).
    TestClass (*around)(std::string_view text, u32 line) = nullptr;
};
// The adapter whose tests a source file has, by its name (null: none).
const TestAdapter* test_adapter_for(std::string_view path);
// A run's outcome's test: the one of `among` (indices of tests) whose
// program is surely its, else the one that may be (of those `asked`, by
// their ids, first); -1 none.
int adapter_test(const std::vector<TestCase>& tests, const std::vector<size_t>& among, std::string_view name, std::string_view program, const std::vector<std::string>& asked);
// Why a list came out empty, in what the runner printed: its first line
// that says "error", else its last.
std::string runner_said_line(std::string_view printed);

// A test runner run as shell commands (VUnit's, SVUnit's, and those
// init.lua adds with blit.tests.add): found where one of `detect` (a name
// or a glob, or a path from the folder) is, in the project's folder or a folder in it, and that file
// has `contains` in it; `list` prints its tests there (each line without a
// space one test's name); `run` runs them all, `some` those chosen. In
// each, {tests} is the names chosen, each a word, {tests:SEP} the same
// joined by SEP into one word, {junit} where the JUnit report is written,
// {python} the project's Python. `junit`: the report the run writes
// itself, in that folder, instead.
struct TestRunner {
    std::string name;
    std::vector<std::string> detect;
    std::string contains;
    std::string list, run, some, junit;
    std::string cover;  // (with coverage: what {coverage} in run and some becomes, {cobertura} in it the Cobertura report's path)
    std::string unless = {};               // (a file, a path from the folder, that leaves the folder to another runner)
    const TestAdapter* adapter = nullptr;  // (its tests read and run by it, not by `run` and `some`; the folders in its own are its too)
};
const std::vector<TestRunner>& builtin_test_runners();
std::vector<std::string> parse_test_list(std::string_view text);
std::string test_runner_command(const TestRunner& r, const std::vector<std::string>& ids, const std::string& junit, const std::string& python, const std::string& cobertura = {});

// What `ctest --show-only=json-v1` printed: its tests, in `dir`.
std::vector<TestCase> parse_ctest_json(std::string_view text, const std::string& dir);
// A CTest test's environment (ENVIRONMENT, then ENVIRONMENT_MODIFICATION)
// as "NAME=value", the values it changes worked out from what `now` says
// each has before (the run configuration's, else the machine's), for a
// debugger that runs the test's program itself.
std::vector<std::string> ctest_env(const TestCase& t, const std::function<std::string(const std::string&)>& now);
// The same as words before a command in a shell ("NAME='value' PATH='x':\"$PATH\" "), which
// takes what each has there; "" for none. `given`: "NAME=value"s set before
// them on that command line (the run configuration's), which they change.
std::string ctest_env_words(const TestCase& t, const std::vector<std::string>& given);
// A launcher CTest puts before a test's program (valgrind, env, timeout,
// rr record, CROSSCOMPILING_EMULATOR's qemu-user): how many of the
// command's words are its (0: none), the environment `env NAME=value`
// sets added to *env; *emulator, a qemu-user's name (not the program's
// machine: not debugged by running it).
size_t ctest_launcher(const std::vector<std::string>& command, std::vector<std::string>* env, std::string* emulator);
// A test program's own tests, as it lists them: GoogleTest's
// --gtest_list_tests ("Suite." then "  Name", each perhaps with a comment:
// id "Suite.Name", under "group: Suite"), Catch2's --list-tests (its JSON
// reporter's, or a name a line with --verbosity quiet), doctest's
// --list-test-cases (the names between its two rules). Each is the
// program's (`program`, run in `cwd`, in build folder `dir`), with the
// arguments that run it alone.
std::vector<TestCase> parse_framework_list(std::string_view framework, std::string_view text, const std::string& group, const std::string& dir, const std::string& program,
                                           const std::string& cwd);
// The arguments that run some of a program's tests (all of them: none
// given), writing a JUnit report to `report` (empty: none).
std::vector<std::string> framework_args(std::string_view framework, const std::vector<std::string>& ids, const std::string& report);
// What `pytest --collect-only -q` printed: a node id a line.
std::vector<TestCase> parse_pytest_collect(std::string_view text);

// One test's outcome in a JUnit XML report (CTest's --output-junit,
// pytest's --junitxml; and pytest's for a module it could not collect: no
// classname, the module's dotted name, failed, why as its message).
struct TestOutcome {
    std::string name, classname;
    TestCase::Result result = TestCase::kPassed;
    std::string message;
    std::string failure_text;  // (as TestCase's)
    double seconds = 0;
    std::string failure_output;  // (as TestCase's)
    std::string from = {};       // (the report it is in, where that says which build folder's test it is: a whole path, or one in a CI run's artefact)
};
std::vector<TestOutcome> parse_junit(std::string_view xml);
// A report without the terminal's colours and links in what its tests
// printed, however the runner wrote their ESC (parse_junit reads it so).
std::string report_plain(std::string_view xml);

// How a whole run of a test command ended, from its exit status and the
// JUnit report it was asked for (`outcomes`; null: it wrote none). Tests that
// failed are told from a command that could not test at all (its program is
// not there, its tests could not be started, it wrote no report), and one
// that ran no test is no pass.
enum class TestRunEnd : u8 { kPassed, kFailed, kNone, kBroken };
TestRunEnd test_run_end(int code, bool report_asked, const std::vector<TestOutcome>* outcomes);

// The two values an assertion compared, as a failure's text says them:
// pytest's `assert L == R` (its "E" lines), unittest's "X != Y",
// GoogleTest's "Expected equality of these values" (its "Which is:"
// lines) and its older "Value of / Actual / Expected", Rust's "left: /
// right:", Catch2's "with expansion", Jest's "Expected: / Received:",
// Vitest's "expected X to be Y", numpy.testing's "x: / y:", pandas'
// "[left]: / [right]:".
// Each with the name the framework gives it. False: none found.
struct FailureValues {
    std::string left, right;            // (as the text has them)
    std::string left_name, right_name;  // ("left", "expected", the expression)
};
bool failure_values(std::string_view text, FailureValues* out);
// A line diff of two texts (their lines a vector each): each line of the
// result '=' in both, '-' only in a, '+' only in b, in order.
std::vector<std::pair<char, std::string>> line_diff(const std::vector<std::string>& a, const std::vector<std::string>& b);
// A value as lines to diff: its own lines; one long container's repr
// (a list, a dict, a tuple) broken after each top-level comma.
std::vector<std::string> value_lines(std::string_view v);
// Whether an outcome is that test's: CTest by name; pytest by its node id's
// module (and class) as the report writes them, dotted.
bool outcome_is(const TestOutcome& o, const TestCase& t);
// How well it is that test's, for the best of several: 0, not at all.
size_t outcome_fit(const TestOutcome& o, const TestCase& t);

// Which lines of a file a run ran and missed (from 1), and the share of its
// lines that ran.
struct FileCoverage {
    std::vector<u32> hit, missed;  // in order
    double percent = 0;
    std::vector<u8> heat;  // (a fault located: beside hit, each line's 0-3, how suspect it is; then missed is empty)
};
// What two reports say of one file, as one: a line either ran is run.
void merge_coverage(FileCoverage* into, FileCoverage&& more);
// Spectrum-based fault localisation: each test run alone, whether it failed
// and the lines it ran; each line's Ochiai score, ef / sqrt(F * (ef + ep)),
// ef and ep the failing and passing runs that ran it, F all failing ones.
// Most suspect first (ties: fewer passing runs, then by file and line).
struct SpectrumRun {
    std::string id;
    bool failed = false;
    std::unordered_map<std::string, FileCoverage> cov;
};
struct Suspect {
    std::string path;
    u32 line = 0;  // from 1
    double score = 0;
    u32 failed = 0, passed = 0;
};
std::vector<Suspect> ochiai(const std::vector<SpectrumRun>& runs);
// Feature location: the lines one run ran that none of the others did.
std::vector<std::pair<std::string, std::vector<u32>>> lines_only_in(const SpectrumRun& one, const std::vector<const SpectrumRun*>& others);
// Hypothesis's observability (HYPOTHESIS_EXPERIMENTAL_OBSERVABILITY): its
// test cases' JSON lines, each property's since a time (run_start, Unix
// seconds): how many cases, how many differ, how they ended, its events
// (with how many cases each), its targets' best, its assume()s.
struct HypoStats {
    std::string property;  // (pytest's node id)
    u32 cases = 0, unique = 0, passed = 0, failed = 0, gave_up = 0;
    std::vector<std::pair<std::string, u32>> events;  // most first
    std::vector<std::pair<std::string, double>> targets;  // each label's highest
    struct Pred {
        std::string what;
        u32 satisfied = 0, unsatisfied = 0;
    };
    std::vector<Pred> predicates;
    double seconds = 0;  // (the cases' own time, summed)
    std::vector<std::pair<std::string, u32>> phases;  // (how_generated: "generate", "target", "shrink", "explicit")
};
std::vector<HypoStats> parse_hypothesis_observed(std::string_view jsonl, double since);
std::string hypo_summary(const HypoStats& h);  // ("100 cases, 97 unique, 3 gave up")
// GCC's gcov --json-format --stdout (a JSON document a line; paths from the
// build folder `dir` when not whole), and coverage.py's `coverage json`
// (paths from `dir`). Each file's coverage, by its whole path.
std::vector<std::pair<std::string, FileCoverage>> parse_gcov_json(std::string_view text, const std::string& dir);
std::vector<std::pair<std::string, FileCoverage>> parse_coverage_py(std::string_view text, const std::string& dir);
// An lcov tracefile (lcov's, gcovr's --lcov, llvm-cov export -format=lcov,
// coverage.py's lcov): SF: a file (from `dir` when not whole), DA: its lines.
std::vector<std::pair<std::string, FileCoverage>> parse_lcov(std::string_view text, const std::string& dir);
// gcov's text (its .gcov files, or -t, to the standard output: LLVM's gcov,
// Apple's, writes no JSON): each file's "-:0:Source:" heading, then a line
// each ("count:line:source"; "#####" none ran it, "-" no code).
std::vector<std::pair<std::string, FileCoverage>> parse_gcov_text(std::string_view text, const std::string& dir);
// Cobertura's XML (MATLAB's CoberturaFormat, coverage.py's xml, gcovr's
// --cobertura, JaCoCo's and others' converters): each <class>'s filename
// (from its first <source>, else `dir`) and its <line>s' hits.
std::vector<std::pair<std::string, FileCoverage>> parse_cobertura(std::string_view text, const std::string& dir);
// Those kinds, told from a file's text (kNone: it is none of them), and a
// file of one read: a new kind is a value here and a line in each of the two.
enum class CoverageKind : u8 { kNone, kLcov, kGcovJson, kGcovText, kCoveragePy, kCobertura };
CoverageKind coverage_kind(std::string_view text);
std::vector<std::pair<std::string, FileCoverage>> parse_coverage(CoverageKind kind, std::string_view text, const std::string& dir);
// A coverage file of whichever of them it is (kind: which, in words, or empty: none).
std::vector<std::pair<std::string, FileCoverage>> parse_coverage_file(std::string_view text, const std::string& dir, std::string* kind);

// Where tests are defined in a source file: each line (from 0) and the name
// its runner gives it. C and C++: TEST(A, B), TEST_F, TEST_P and TYPED_TEST
// ("A.B", as gtest_discover_tests names them), TEST_CASE("x") and
// TEST_CASE_METHOD(F, "x") ("x"), SCENARIO("x") ("Scenario: x"). Python:
// def test_x (in a class Test...: "Class::test_x").
std::vector<std::pair<u32, std::string>> find_test_defs(std::string_view text, bool python);
// The Python class a line is in, with those around it, as pytest's ids have
// them ("TestCart::TestTotals"; "": none).
std::string python_class_around(std::string_view text, u32 line);

// A test of GoogleTest's, Catch2's or doctest's where a C++ file defines it,
// however its macro is broken over lines (not in a comment, nor a string).
struct CppTestDef {
    enum Kind : u8 {
        kSuite,     // TEST, TEST_F, TEST_P, TYPED_TEST...: "Suite.Name", each of its parameters and types a test of its own
        kName,      // TEST_CASE, SCENARIO...: its name
        kTemplate,  // TEMPLATE_TEST_CASE..., TEST_CASE_TEMPLATE: a test for each type, named after it
    };
    u32 line = 0;  // (from 0: its macro's)
    std::string name;
    Kind kind = kName;
    std::string in = {};  // the class it is in: its suite, or its fixture ("": none)
};
std::vector<CppTestDef> find_cpp_tests(std::string_view text);
// The class around a line: of the test at or above it, or the one whose
// fixture is written there.
TestClass cpp_class_around(std::string_view text, u32 line);
// Whether a test (CTest's, a test program's own) is that definition's: one
// of its parameters' or types', under a prefix CMake was told to give it too.
bool cpp_test_is(const CppTestDef& d, const TestCase& t);
// The command that runs several tests of one program in one go (a
// definition's cases, to debug them together): {} when they are not one
// program's, or it takes no such thing.
std::vector<std::string> cases_command(const std::vector<const TestCase*>& cases);
// The library a C++ file's tests are written with, by what it includes ("": none seen).
std::string_view cpp_test_library(std::string_view text);

}  // namespace blit
