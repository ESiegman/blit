#pragma once
// The tests of a JavaScript or TypeScript project: Vitest's and Jest's.
// What the two do differently is one entry each of js_runners(): how a
// folder is known to use it, how it lists its test files, runs some tests
// with a report, and is started under the debugger. The rest is common to
// both: a test file's describe, it and test calls read from its text, and
// the report, whose JSON Vitest writes in Jest's form. Only reading here:
// the Tests tab (apptest.cpp) runs the commands.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "tests.hpp"

namespace blit {

struct JsRunner {
    const char* name;     // "Vitest": as the tab shows it, and TestCase::framework
    const char* package;  // "vitest": its npm package, and its program in node_modules/.bin
    const char* main;     // its program's own file in the package, for the debugger: "vitest.mjs"
    const char* config;   // how its own configuration files' names begin: "vitest.config."
    const char* imports;  // what a test file that names its runner imports: "vitest"
    const char* list;     // the command that lists its test files as JSON
    // The arguments that run tests: the files (none: all), the names (a
    // regular expression; none: all), the JSON report's path, and the folder
    // for an lcov report ("": without coverage).
    std::vector<std::string> (*run)(const std::vector<std::string>& files, const std::string& names, const std::string& report, const std::string& coverage);
    // And those that debug one file's: one worker, no time limit.
    std::vector<std::string> (*debug)(const std::string& file, const std::string& names);
    const char* coverage;  // what coverage needs, when none came
};
const std::vector<JsRunner>& js_runners();
const JsRunner* js_runner(std::string_view name);
// Whether a folder uses a runner: its package.json names it among its
// packages (or has its settings), or one of its configuration files is there.
bool js_runner_used(const JsRunner& r, std::string_view package_json, const std::vector<std::string>& files);

// The test files a runner listed: Vitest's [{"file": "/a"}], Jest's
// ["/a"], whatever it printed before them. False: no list in it.
bool parse_js_list(std::string_view text, std::vector<std::string>* files);
// Whether a file is a test file by its name, as both runners take one
// where their settings say nothing: x.test.ts, x.spec.js, or one in a
// __tests__ folder.
bool js_test_file(std::string_view path);

// Where a test file defines its suites and tests: the names from the
// outermost describe in. A part of a name known only as it runs (`%i`,
// `$x`, `${x}`) is a kJsAny in `match`, which is otherwise `names`.
inline constexpr char kJsAny = '\x01';
struct JsTestDef {
    u32 line = 0;  // from 0
    std::vector<std::string> names, match;
    bool suite = false;  // a describe
};
std::vector<JsTestDef> find_js_tests(std::string_view text);
// The describe around a line, by the definitions above it (its line is where
// its tests are: each of them is that definition's too).
TestClass js_class_around(std::string_view text, u32 line);
// Names as one line, outermost first: "math > adds"; a part known only as
// it runs, "…".
std::string js_shown(const std::vector<std::string>& names);
// Whether a test's names, as a report gives them, are the definition's.
bool js_names_fit(const std::vector<std::string>& match, const std::vector<std::string>& names);
// The regular expression that runs the tests of these names alone (-t):
// Vitest from 4 on joins a test's names by " > ", Jest and older ones by a
// space, so either is taken.
std::string js_names_pattern(const std::vector<std::vector<std::string>>& tests);

// A test's outcome in the report.
struct JsOutcome {
    std::string file;                // whole, as the runner has it
    std::vector<std::string> names;  // none: the file itself failed (it does not compile, an import is missing)
    TestCase::Result result = TestCase::kNotRun;
    std::string message, text;       // the failure's first line, and all of it
    double seconds = 0;
    std::string fail_path;           // where: its last place in the test file, else where it was thrown
    u32 fail_line = 0, fail_col = 0; // from 1
};
bool parse_js_report(std::string_view text, std::vector<JsOutcome>* out);

// A shell line's start that puts the node_modules/.bin folders at and above
// the working folder, up to the repository's top, first on the PATH.
std::string js_path_sh();

}  // namespace blit
