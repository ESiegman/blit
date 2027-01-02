// Testing: the side panel's Tests tab lists the project's tests (CTest's,
// so GoogleTest, Catch2 and doctest tests registered with it, and
// pytest's), found on a thread of their own; each with how its last run
// went, read from the JUnit report the run writes. A run is a command in
// the output terminal, where its output shows; one test, the failed ones
// again, or all. A mark beside each test where it is defined, in its
// last result's colour, runs it when clicked; a CTest test can be debugged,
// and a pytest test (debugpy running pytest on it, with the project's Python).
// HDL tests too: an .sby file's tasks and an .eqy file's equivalence check
// (formal runs, formal.hpp), whose failed properties are problems and whose
// counterexample opens in a wave tab; and those of the runners run as shell commands (tests.hpp: VUnit's,
// SVUnit's, init.lua's), whose waves are the dumps their run wrote. Hardware
// tests (*.hw.lua), once for each board: apptesthw.cpp runs those. And a
// compiler's suites (lit with FileCheck, DejaGnu: a TestAdapter with a
// SuiteKind), whose failed checks apptestchecks.cpp shows.
#include <SDL3/SDL.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fnmatch.h>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <thread>
#include <sys/stat.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unordered_map>
#include <unordered_set>

#include "apptest.hpp"
#include "apptestchecks.hpp"
#include "apptestgolden.hpp"
#include "apptesthw.hpp"
#include "apptestprops.hpp"
#include "appteststress.hpp"
#include "boardaccess.hpp"
#include "build.hpp"
#include "builds.hpp"
#include "debugger.hpp"
#include "doc.hpp"
#include "keymods.hpp"
#include "appmatlab.hpp"
#include "apppython.hpp"
#include "appfpgagen.hpp"
#include "appsv.hpp"
#include "paths.hpp"
#include "strutil.hpp"
#include "git.hpp"
#include "buildscan.hpp"
#include "finishedruns.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "jsproject.hpp"
#include "jstests.hpp"
#include "cmakeproj.hpp"
#include "formal.hpp"
#include "testmatch.hpp"
#include "testpick.hpp"
#include "look.hpp"
#include "mainqueue.hpp"
#include "matlabsession.hpp"
#include "missing.hpp"
#include "projenv.hpp"
#include "remote.hpp"
#include "sessionaccess.hpp"
#include "simrun.hpp"
#include "blitstate.hpp"
#include "testresults.hpp"
#include "testrows.hpp"
#include "cpptests.hpp"
#include "tests.hpp"
#include "termtabs.hpp"
#include "trust.hpp"
#include "textbox.hpp"
#include "unittests.hpp"
#include "wavetabs.hpp"
#include "waveview.hpp"

namespace blit {

// Two texts as a unified diff (apphistory.cpp).
void diff_text(std::string_view was, std::string_view now, std::string* text, std::vector<u32>* off, std::vector<u8>* style, i64* first);

namespace {

// A name as a regular expression matches it alone (CTest's -R).
std::string exactly(std::string_view name) {
    std::string out;
    for (const char c : name) {
        if (std::string_view(".[]()*+?^$\\|{}").find(c) != std::string_view::npos) out += '\\';
        out += c;
    }
    return out;
}

bool python_path(std::string_view p) { return p.ends_with(".py"); }

// Each test program's sources, as CMake has them (its whole path; theirs).
using ProgramSources = std::unordered_map<std::string, std::vector<std::string>>;

// The tests a definition in a C++ file is, each of its parameters and types
// one: of the program made from that file where that is known, else of the
// first that has it (two build folders have tests of the same names).
std::vector<size_t> cpp_cases(const std::vector<TestCase>& tests, const ProgramSources& sources, const std::string& full, const CppTestDef& def) {
    std::vector<size_t> all, own;
    const auto from_here = [&](const std::string& program) {
        const auto at = sources.find(program);
        return at != sources.end() && std::ranges::find(at->second, full) != at->second.end();
    };
    const auto program = [&](size_t i) { return tests[i].command.empty() ? std::string() : tests[i].command[0]; };
    for (size_t i = 0; i < tests.size(); ++i)
        if (cpp_test_is(def, tests[i])) all.push_back(i);
    for (const size_t i : all)
        if (from_here(program(i))) own.push_back(i);
    if (own.empty()) {
        // (Another program's of that name, this file's own not built yet.)
        const bool known = std::ranges::any_of(sources, [&](const auto& s) { return std::ranges::find(s.second, full) != s.second.end(); });
        if (known && std::ranges::all_of(all, [&](size_t i) { return sources.contains(program(i)); })) return {};
        own = std::move(all);
    }
    if (!own.empty()) std::erase_if(own, [&, dir = tests[own[0]].dir, first = program(own[0])](size_t i) { return tests[i].dir != dir || program(i) != first; });
    return own;
}

// The same for each test a C++ file defines; -2: one that is in no list
// yet, but is a test of a library's whose program can be built.
constexpr int kUnlisted = -2;
void match_cpp_defs(const std::vector<TestCase>& tests, const ProgramSources& sources, const std::string& full, std::string_view text, std::vector<std::pair<u32, int>>* at) {
    const std::vector<CppTestDef> defs = find_cpp_tests(text);
    const bool library = !defs.empty() && !cpp_test_library(text).empty();
    for (const CppTestDef& d : defs) {
        std::vector<size_t> cases = cpp_cases(tests, sources, full, d);
        if (cases.empty())  // (a test that is a whole program, made from this file: Bazel's)
            for (size_t i = 0; i < tests.size() && cases.empty(); ++i)
                if (tests[i].adapter && tests[i].adapter->made_from && tests[i].adapter->made_from(tests[i], full)) cases.push_back(i);
        for (const size_t i : cases) at->emplace_back(d.line, static_cast<int>(i));
        if (cases.empty()) at->emplace_back(d.line, library ? kUnlisted : -1);
    }
}

// A test that has a program, or a runner, a debugger can be put on.
bool debuggable(const TestCase& t) {
    if (t.adapter) return !t.adapter->suite;
    return t.runner == TestCase::kPytest || t.runner == TestCase::kSuite || (t.runner == TestCase::kHdl && t.cwd == "cocotb") ||
           ((t.runner == TestCase::kCTest || t.runner == TestCase::kFramework) && !t.command.empty());
}

// The same for a JavaScript or TypeScript test file, and for a describe the
// tests in it.
void match_js_defs(const std::vector<TestCase>& tests, const std::string& full, const std::vector<JsTestDef>& defs, std::vector<std::pair<u32, int>>* at) {
    std::vector<size_t> here;
    for (size_t i = 0; i < tests.size(); ++i)
        if (tests[i].runner == TestCase::kSuite && full == tests[i].dir + "/" + tests[i].file) here.push_back(i);
    for (const JsTestDef& d : defs) {
        const size_t before = at->size();
        for (const size_t i : here) {
            const std::vector<std::string>& n = tests[i].names;
            const bool is = d.suite ? n.size() > d.match.size() && std::equal(d.match.begin(), d.match.end(), n.begin()) : n == d.match || js_names_fit(d.match, n);
            if (is) at->emplace_back(d.line, static_cast<int>(i));
        }
        if (at->size() == before) at->emplace_back(d.line, -1);
    }
}

// A path as a command run in a folder on another machine names it: without
// ssh://host. (One here, as it is.)
std::string on_host(const std::string& path) {
    std::string host, there;
    return split_remote(path, &host, &there) ? there : path;
}

// How the project's Python (apppython.cpp: its venv's, uv's in a uv
// project) runs a module of its, pytest or coverage; with no project's
// Python, the program on the PATH, else python3's module.
std::string python_module(const std::string& python, const char* module) {
    if (python != "python3") return python + " -m " + module;
    return std::string("$(command -v ") + module + " || echo python3 -m " + module + ")";  // (unquoted: the second, three words)
}
// blit's pytest plugin (-p blit_pytest, from a folder put on PYTHONPATH):
// each test's outcome as it ends, said to the terminal in an OSC sequence
// the terminal passes over and the output's scan reads (BuildScan::osc):
// outcome, node id, where in the test's own file it failed (else where it
// raised), its seconds, its message's first line.
constexpr std::string_view kPytestPlugin = R"PY("""blit's: each test's outcome as it ends, for blit's Tests tab."""
import os
import re

_config = None


def pytest_configure(config):
    global _config
    _config = config


def _clean(s):
    s = re.sub(r"\x1b\[[0-9;:?]*[ -/]*[@-~]", "", str(s))  # (pytest's own colours)
    return " ".join(s.replace("\x1b", " ").replace("\x07", " ").replace("\t", " ").split())[:500]


def _id(s):  # (as it is, spaces and all: what blit finds the test by)
    return str(s).translate({9: " ", 10: " ", 13: " ", 7: " ", 27: " "})


def _say(text):
    tr = _config.pluginmanager.get_plugin("terminalreporter") if _config is not None else None
    f = getattr(getattr(tr, "_tw", None), "_file", None) if tr is not None else None
    try:
        f = f or __import__("sys").__stdout__
        f.write(text)
        f.flush()
    except Exception:
        pass


def pytest_runtest_logreport(report):
    if report.when != "call" and not report.failed and not (report.when == "setup" and report.skipped):
        return
    outcome = "failed" if report.failed else "skipped" if report.skipped else "passed"
    path, line, message = "", 0, ""
    lr = report.longrepr
    if report.failed and lr is not None:
        crash = getattr(lr, "reprcrash", None)
        if crash is not None:
            path, line, message = crash.path, crash.lineno, crash.message.split("\n")[0]
        own = os.path.normcase(os.path.abspath(report.location[0])) if report.location else ""
        tb = getattr(lr, "reprtraceback", None)
        for e in getattr(tb, "reprentries", []) or []:  # (the test's own file's last place: where it failed, as it reads)
            loc = getattr(e, "reprfileloc", None)
            if loc is not None and own and os.path.normcase(os.path.abspath(loc.path)) == own:
                path, line = loc.path, loc.lineno
        if not message:
            message = str(lr).strip().split("\n")[-1]
    elif report.skipped and isinstance(lr, tuple) and len(lr) == 3:
        message = lr[2]
    if path:
        path = os.path.abspath(path)
    _say("\x1b]1337;blit-test;%s\t%s\t%s\t%d\t%.3f\t%s\x07" % (outcome, _id(report.nodeid), _id(path), line or 0, report.duration or 0, _clean(message)))
)PY";

i64 now_seconds() { return static_cast<i64>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()); }

bool is_wave_file(std::string_view name) { return name.ends_with(".vcd") || name.ends_with(".fst"); }

// A runner's report: "hdl", the folder it ran in and its name (what test_take matches its tests by).
std::string hdl_of(const std::string& dir, const std::string& runner) { return "hdl\n" + dir + "\n" + runner; }

// A language's own runner's: the folder it ran in and its name.
std::string suite_of(const std::string& dir, const std::string& runner) { return "suite\n" + dir + "\n" + runner; }

// The JavaScript and TypeScript tests in a project: each folder of it that
// uses a runner of jstests.hpp's (a package.json that names one, or one's
// configuration), its test files as the runner lists them, each file's tests
// as its text has them. A file two folders' runners list is the deeper
// folder's; one that two runners of a folder list, the one's it imports.
// Where the runner is not installed, or the folder is not trusted (a runner
// runs its configuration to list anything), the files its kind of name says.
// *missing: what is not installed, said above the tests.
std::vector<TestCase> find_js_cases(const std::string& root, const std::string& exports, std::string* missing) {
    std::vector<TestCase> out;
    std::string said;
    fs_run(root, "find . -maxdepth 3 \\( -name node_modules -o -name '.?*' -o -name 'build*' -o -name dist -o -name _deps \\) -prune -o -type f \\( -name package.json -o -name '*.config.*' \\) -print 2>/dev/null; true",
           &said, 15000);
    std::map<std::string, std::vector<std::string>> folders;  // (each folder with either, from root; the files)
    for (size_t at = 0; at < said.size();) {
        const size_t nl = std::min(said.find('\n', at), said.size());
        const std::string f = said.substr(at, nl - at);
        at = nl + 1;
        if (!f.starts_with("./")) continue;
        const size_t slash = f.rfind('/');
        folders[slash < 2 ? std::string() : f.substr(2, slash - 2)].push_back(f.substr(slash + 1));
    }
    struct Found {
        const JsRunner* runner;
        std::string dir, real, file;  // (the folder, as the system resolves it, and the file from there)
    };
    std::map<std::string, std::vector<Found>> files;  // (by their whole path as the system resolves it: the deepest folder's)
    const bool held = folder_held_back(root);
    std::string absent;
    for (const auto& [rel, have] : folders) {
        const std::string dir = rel.empty() ? root : root + "/" + rel;
        std::string manifest;
        fs_read(dir + "/package.json", &manifest, 1u << 20);
        for (const JsRunner& r : js_runners()) {
            if (!js_runner_used(r, manifest, have)) continue;
            const std::string cd = exports + "cd " + sh_word(on_host(dir)) + " && pwd -P && ";
            const std::string walk = "find . \\( -name node_modules -o -name '.?*' -o -name dist \\) -prune -o -type f \\( -name '*.test.*' -o -name '*.spec.*' -o -path '*/__tests__/*' \\) -print 2>/dev/null; true";
            std::string text;
            if (held) fs_run(root, cd + walk, &text, 30000);
            else fs_run(root, cd + js_path_sh() + "if command -v " + r.package + " >/dev/null 2>&1; then " + r.list + " 2>/dev/null || " + walk + "; else echo blit-no-runner; " + walk + "; fi", &text, 60000);
            const std::string real = text.substr(0, text.find('\n'));
            text.erase(0, std::min(real.size() + 1, text.size()));
            if (text.starts_with("blit-no-runner\n")) {
                text.erase(0, 15);
                absent += (absent.empty() ? "" : "; ") + std::string(r.name) + " is not installed in " + (rel.empty() ? root.substr(root.rfind('/') + 1) : rel) + ": " +
                          (is_remote(dir) ? std::string("npm install") : js_install_command(dir)) + " there installs it";
            }
            std::vector<std::string> list;
            if (!parse_js_list(text, &list))
                for (size_t at = 0; at < text.size();) {
                    const size_t nl = std::min(text.find('\n', at), text.size());
                    if (const std::string f = text.substr(at, nl - at); f.starts_with("./") && js_test_file(real + f.substr(1))) list.push_back(real + f.substr(1));
                    at = nl + 1;
                }
            for (const std::string& f : list) {
                if (!f.starts_with(real + "/")) continue;
                std::vector<Found>& of = files[f];
                if (!of.empty() && of.front().real.size() < real.size()) of.clear();
                if (of.empty() || of.front().real.size() == real.size()) of.push_back({&r, dir, real, f.substr(real.size() + 1)});
            }
        }
    }
    for (const auto& [whole, of] : files) {
        std::string text;
        if (!fs_read(of.front().dir + "/" + of.front().file, &text, 1u << 20)) continue;
        const Found* f = &of.back();  // (Jest's globals need no import)
        for (const Found& x : of)
            if (text.find("\"" + std::string(x.runner->imports) + "\"") != std::string::npos || text.find("'" + std::string(x.runner->imports) + "'") != std::string::npos) f = &x;
        const std::string shown = f->dir == root ? f->file : f->dir.substr(root.size() + 1) + "/" + f->file;
        std::set<std::string> ids;
        for (const JsTestDef& d : find_js_tests(text)) {
            if (d.suite) continue;
            TestCase t;
            t.runner = TestCase::kSuite;
            t.framework = f->runner->name;
            t.dir = f->dir;
            t.cwd = f->real;
            t.file = f->file;
            t.group = shown;
            t.id = shown + "::" + js_shown(d.names);
            t.name = d.names.back();
            t.names = d.match;
            if (ids.insert(t.id).second) out.push_back(std::move(t));
        }
    }
    *missing = std::move(absent);
    return out;
}

// Whether a report (by what it is of: a CTest build folder, "" pytest's, hdl_of a runner's, "framework:" and a test program's) is a test's.
bool report_is(const TestCase& t, const std::string& of) {
    switch (t.runner) {
        case TestCase::kCTest: return t.dir == of;
        case TestCase::kPytest: return of.empty();
        case TestCase::kHdl:  // (hdl_of's, no string made: asked for each of a compiler's tens of thousands of tests)
            return of.size() == 5 + t.dir.size() + t.cwd.size() && of.starts_with("hdl\n") && of.compare(4, t.dir.size(), t.dir) == 0 && of[4 + t.dir.size()] == '\n' && of.ends_with(t.cwd);
        case TestCase::kFramework: return !t.command.empty() && of == "framework:" + t.command[0];
        case TestCase::kSuite: return of == suite_of(t.dir, t.framework);
        default: return false;
    }
}

// A test as the output said it ended.
void mark_live(TestCase* t, const BuildScan::TestResult& r) {
    t->result = static_cast<TestCase::Result>(r.result);
    t->message = r.message;
    t->seconds = r.seconds;
    t->fail_path = r.result == TestCase::kFailed ? r.path : std::string();
    t->fail_line = r.result == TestCase::kFailed ? r.line : 0;
}

bool cpp_path(std::string_view p) {
    for (const char* e : {".cpp", ".cc", ".cxx", ".c", ".hpp", ".h", ".hh", ".cu", ".hip", ".mm", ".cppm", ".ixx"})
        if (p.ends_with(e)) return true;
    return false;
}

// Tests named so that they are the same ones in a later list of them (a
// report's rows have no such name: they are run by what wrote it).
std::vector<std::string> test_keys(const std::vector<TestCase>& tests, const std::vector<size_t>& which) {
    std::vector<std::string> out;
    for (const size_t i : which)
        if (i < tests.size())
            if (std::string key = test_result_key(tests[i]); !key.empty()) out.push_back(std::move(key));
    return out;
}
std::vector<size_t> tests_of_keys(const std::vector<TestCase>& tests, const std::vector<std::string>& keys) {
    const std::unordered_set<std::string> asked(keys.begin(), keys.end());
    std::vector<size_t> out;
    for (size_t i = 0; !asked.empty() && i < tests.size(); ++i)
        if (asked.contains(test_result_key(tests[i]))) out.push_back(i);
    return out;
}

// How an outcome from elsewhere says a test went.
void outcome_put(const TestOutcome& o, TestCase* t) {
    t->result = o.result;
    t->message = o.message;
    t->failure_text = o.failure_text;
    t->failure_output = o.failure_output;
    t->seconds = o.seconds;
    t->fail_path.clear(), t->fail_line = 0;
}

}  // namespace

// The folder's tests, as a worker found them.
struct TestsFeature::Found {
    std::string root, python;
    std::vector<TestCase> tests;
    bool unittest = false;   // (pytest's are unittest's: unittests.hpp)
    std::string note, missing;
    ProgramSources sources;
    std::vector<TestHardware::File> hardware;
    KeptResults kept;  // (how the folder's tests went when blit last ran them)
};

struct TestsFeature::TestUi {
    std::vector<TestCase> tests;
    std::string debug_env;  // (a cocotb test debugged: what its run is given, once: debugpy listening in the simulator's Python)
    std::string root;  // the folder they were found in
    ProgramSources sources;
    std::string python;  // and its Python, as found then (apppython.cpp: pytest's are run with it)
    bool unittest = false;  // (it has no pytest: those tests are unittest's, listed and run by blit's module, unittests.hpp)
    // How that Python runs them, up to the options.
    std::string pytest() const { return unittest ? python + " -m blit_unittest" : python_module(python, "pytest"); }
    bool looked = false, looking = false;
    std::string note;  // what finding them said, when there are none
    std::string missing;  // and when there are some: a runner not installed ("ctest is not installed on lab"), whose tests are not among them
    // The run going on: its output terminal, and the reports it writes.
    u64 term = 0;
    std::vector<std::pair<std::string, std::string>> reports;  // (each with the build folder it is CTest's for; pytest's: none; a runner's: hdl_of)
    std::vector<std::string> keep;  // (of those, the reports a runner writes itself, in its folder: not taken away)
    // The formal runs it runs: each task's test, the folder its tool writes it in, and the tool.
    struct FormalRun {
        std::string id, workdir;
        const FormalTool* tool = nullptr;
    };
    std::vector<FormalRun> formal;
    // The traces of the tests that have several (an equivalence check's
    // partitions that differ), by the test's id: what each is of, and its path.
    std::unordered_map<std::string, std::vector<std::pair<std::string, std::string>>> traces;
    u64 suite_problems = 0;  // (and its group for where Vitest's and Jest's tests failed)
    u64 check_problems = 0;   // (and for compilers' test suites' failed checks)
    u64 formal_problems = 0;  // (the Problems tab's group for their failed properties)
    i64 started = 0;  // (when the run started, for the dumps it wrote)
    bool running = false;
    std::vector<std::string> last_run;  // (the ids the last run asked for; empty: all)
    bool on_save = false;  // ("Test on each save": the last run again, its failed ones first)
    std::unordered_map<std::string, bool> plugins;  // (blit's pytest plugin's folders, written there: whether it could be)
    // The tab's rows: a group's heading (test -1) or a test; the one chosen.
    // pytest's: a class, and a parametrised test's cases, a level below.
    struct Row {
        int test = -1;
        std::string group;
        u32 count = 0;
        int file = -1;  // (the coverage of one: cov_files' index)
        u32 level = 0;  // (0: a file's or a folder's heading; its tests 1; a class's 1, its tests 2...)
        size_t from = 0, to = 0;  // (a heading's: the tests under it, [from, to) of tests)
        std::string key = {};     // (a heading's: its own and those it is under, as shut has it)
    };
    std::vector<Row> rows;
    std::vector<std::string> drawn;  // (the tests' rows on show, as last drawn: for the tests)
    u32 sel = 0, top = 0, body = 0;
    // What the list shows: headings shut (Left; Right opens), by their key;
    // the tests whose name has what is typed (/), only those that failed
    // (Shift+F), have not run (Shift+N), passed (Shift+P) or are flaky
    // (Shift+L); the slowest first (Shift+S). Esc shows them all again.
    std::set<std::string> shut;
    bool shut_many = false;  // (a compiler's suites' were, once, as there are so many)
    std::string reading_checks;  // (the test whose checks are being read, to be shown)
    std::string sought;      // (a test file that was not listed, looked for once more)
    TestShown shown;
    bool stopping = false;  // (s pressed once: again kills it)
    bool moved = false;     // (a row chosen by hand: a heading may stay chosen; till then the first test is)
    u32 list_y = 2;  // (the tab's row the list starts on: below the warning, when there is one)
    // Each document's tests where they are defined (line, test or -1), as
    // its text and the tests last were.
    struct Defs {
        u64 rev = ~0ull, gen = ~0ull;
        std::vector<std::pair<u32, int>> at;
    };
    std::unordered_map<u64, Defs> defs;
    u64 runs = 0;
    // A run asked for before the tests were found: those asked for, by their
    // keys (empty: all), run once they are; and how many times.
    std::optional<std::vector<std::string>> pending;
    u32 pending_repeat = 0;
    std::vector<std::string> tasks_left;  // (the Build tab's test tasks still to run, by their keys: each once the one before has ended)
    std::string task_now;                 // (and the name of the one that runs)
    bool pending_here = false;  // (or the one at the cursor)
    u8 pending_around = 0;      // (or its file's: 1; its class's: 2)
    std::pair<std::string, u64> around_sought;  // (a file and its revision whose tests not listed were looked for once more)
    bool pending_touched = false;  // (or those the change touches)
    bool look_again = false;       // (a build ended while they were looked for: once more, then)
    bool looking_touched = false;  // (which those are, being worked out)
    bool pending_debug = false;  // (or the one at the cursor, debugged)
    struct Press {  // (or one in no list, pressed in its file: its program built first)
        std::string path;
        CppTestDef def;
        bool debugged = false;
    };
    std::optional<Press> pending_press;
    std::optional<std::vector<std::string>> pending_golden;  // (or the expected files of those looked over)
    std::vector<std::string> reviewed;                       // (the tests whose expected files are, by their ids)
    std::shared_ptr<const GoldenTrial> trial;                // (the run going on is to write them: its results are not the tests')
    bool pending_coverage = false;  // (and whether with coverage)
    std::shared_ptr<const GoldenTrial> pending_trial;     // (or to write their expected files)
    std::shared_ptr<const PropReplaying> pending_replay;  // (or on one case)
    // Coverage: the reports a run with coverage writes (gcov's from a build
    // folder, coverage.py's), and what the last such run ran, by file.
    struct CovReport {
        std::string path, dir;
        bool python = false;
        CoverageKind kind = CoverageKind::kGcovJson;  // (lcov: llvm-cov's; gcov's text: LLVM's gcov; Cobertura's: a runner's, MATLAB's)
    };
    std::vector<CovReport> cov_reports;
    // The run's reports as parsed on the worker that read them (each JUnit
    // report's outcomes, each coverage report's files), for test_take_run.
    struct Parsed {
        std::vector<std::vector<TestOutcome>> junit;
        std::vector<std::vector<JsOutcome>> suites;  // (beside junit: a report of a language's own runner)
        std::vector<std::vector<std::pair<std::string, FileCoverage>>> coverage;
        std::vector<SbyOutcome> formal;  // (each formal run's)
        std::vector<HypoStats> hypo;     // (Hypothesis's observations, a day's file of them)
    };
    std::shared_ptr<Parsed> parsed;
    // On another machine: the build folders' CMakeCache.txt, read there
    // before a run with coverage starts; and the errands reading reports
    // back after a run (one for each run that has ended, until each is back).
    std::optional<std::unordered_map<std::string, std::string>> caches;
    bool preparing = false;
    u32 reading = 0;
    std::unordered_map<std::string, FileCoverage> coverage;
    std::vector<std::string> cov_files;  // (their paths, in order, for the tab)
    bool cov_shown = false;
    // JUnit reports read in ("Read test results from a JUnit report…", and
    // twister's): each with the change time it had, read again when it changes.
    std::vector<std::pair<std::string, i64>> junit;
    i64 twister_seen = 0;  // (when blit started: twister's report from before then not taken for a run of this one's)
    // "Run the test until it fails": the next run's count (0: once), and
    // the file the loop writes the run it is on into (read as it ends).
    u32 repeat = 0, repeated = 0;
    std::string repeat_mark;
    // "Record the test until it fails (rr chaos mode)": the runs recorded
    // under rr's chaos mode, each into `chaos` (a run that passes, its
    // recording taken away), the failing one's kept there to replay.
    std::string chaos;
    // Flaky: each test's failure, by the saves there had been then; one
    // that passes with no save since is flaky.
    u64 saves = 0;
    std::unordered_map<std::string, u64> failed_at;
    u64 failure_doc = 0;  // (the "Test failure" tab)
    // "Locate the fault" and "Lines only this test runs": each test run
    // alone with coverage, one after another, what each ran kept; then `done`.
    struct Each {
        std::vector<std::string> queue;  // (those still to run, last first, by their keys: they may be found again meanwhile)
        std::string current;
        size_t total = 0, left_out = 0;
        std::vector<SpectrumRun> ran;
        std::function<void()> done;
    };
    std::optional<Each> each;
    std::vector<Suspect> located;  // (the last fault located, most suspect first)
    // Hypothesis's observations: the file its pytest run writes them to
    // (read once it ends), and each property's, as read.
    std::string fixture_file;  // (what blit's plugin writes of the fixtures a run used, read once it ends)
    std::shared_ptr<const PropReplaying> replay;  // (the run going on replays a case)
    std::optional<TestCase> replay_was;           // (and how its test had gone)
    std::string run_lines;                        // (what the run's output says of all its failing cases)
    std::string hypo_file;
    double hypo_since = 0;  // (when its run started, in Unix seconds: the observations from then on)
    std::vector<HypoStats> hypo;
    ResultsKept results;  // (what state.db has of how these tests went)
    u64 reduce_doc = 0;  // (the "Reduced" tab: the file against what is left of it)
};

TestsFeature::TestsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                           DebugAccess& debug, HdlAccess& hdl_tools, PythonAccess& python, MatlabAccess& matlab, TestAccess& tests, TermAccess& terms,
                           FrameAccess& frame, ViewAccess& views, LayoutAccess& layout, BoardAccess& board, SessionAccess& session)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), debug_(debug), hdl_tools_(hdl_tools),
      python_(python), matlab_(matlab), tests_(tests), terms_(terms), frame_(frame), views_(views), session_(session),
      checks_(std::make_unique<TestChecks>(docs, panels, tasks, status, layout)),
      hardware_(std::make_unique<TestHardware>(panels, status, workspace, build, board, session, tests)),
      golden_(std::make_unique<TestGolden>(docs, panels, tasks, status, workspace, session)),
      props_(std::make_unique<TestProps>(docs, panels, tasks, status)),
      stress_(std::make_unique<TestStress>(panels, tasks, status, workspace, build, terms, stress_hooks())) {
    golden_->again = [this] {
        std::vector<size_t> which;
        for (size_t i = 0; i < testui_->tests.size(); ++i)
            if (std::ranges::find(testui_->reviewed, testui_->tests[i].id) != testui_->reviewed.end()) which.push_back(i);
        run(which);
    };
    // (Hardware tests from Recent runs, as they are listed now: looked for first, where they have not been.)
    finished_runs().maker("hardware tests", {.again = [this](const FeedRun& r) {
        TestUi& u = *testui_;
        json::Doc ask;
        std::vector<std::string> keys;
        if (ask.parse(r.ask) && ask.root()["v"].integer() == 1)
            for (const json::Value k : ask.root()["tests"]) keys.emplace_back(k.str());
        if (keys.empty()) return status_.notify("Which tests " + r.name + " were was kept by another blit: run them from the Tests tab", 1);
        const u32 times = static_cast<u32>(std::clamp<i64>(ask.root()["times"].integer(), 1, 1'000'000));
        if (!tests_unready()) return run_keys(keys, times, false, nullptr, nullptr);
        u.pending = std::move(keys), u.pending_repeat = times, u.pending_coverage = false;
        u.pending_trial = nullptr, u.pending_replay = nullptr;
        find();
        status_.notify("Looking for the tests\xE2\x80\xA6");
    }});
}

TestsFeature::~TestsFeature() = default;

void TestsFeature::create() {
    testui_ = std::make_shared<TestUi>();
    testui_->twister_seen = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

// The tests are not the folder's worked in: never looked for, or looked
// for in another (the working folder chosen since: a file opened first,
// then its project).
// A build that worked: the tests looked for again (a Catch2 or GoogleTest
// program's own cases are asked of it, which it can answer only once it is
// built), where they had been looked for and no tests are running.
void TestsFeature::after_build(u64 doc, int status) {
    if (status != 0 || !testui_) return;
    const TestUi& u = *testui_;
    if ((!u.looked && !u.looking) || u.running) return;
    const std::string cmd = build_.task_command(doc);
    const bool tested = cmd.find("ctest") != std::string::npos || cmd.find("pytest") != std::string::npos;
    // (Being looked for since before the build ended: what it made may be
    // missed, so they are looked for once more after that.)
    if (u.looking) return void(testui_->look_again = testui_->look_again || !tested);
    if ((cmd.starts_with("cargo ") || cmd.starts_with("bazel ")) && std::ranges::any_of(u.tests, [](const TestCase& t) { return t.adapter; })) return find();
    if (tested) return;
    if (cmd.find("cmake --build") == std::string::npos && cmd.find("ninja") == std::string::npos && !cmd.starts_with("make") && cmd.find("&& make") == std::string::npos) return;
    find(true);
}

bool TestsFeature::tests_stale() {
    const TestUi& u = *testui_;
    return !u.looking && (!u.looked || u.root != workspace_.build_root());
}

// What a run asks before it runs: the tests (and the Python they were
// found with) are the folder's worked in now. Found for another folder
// (the file's own, before the project's was chosen: its Python the PATH's
// python3, as nothing above it says otherwise), they are looked for again
// there and the run waits for them, rather than running with that list
// and that Python.
bool TestsFeature::tests_unready() {
    const TestUi& u = *testui_;
    if (!u.looked || u.looking) return true;
    const std::string root = workspace_.build_root();
    if (root.empty() || u.root == root) return false;
    if (std::getenv("BLIT_TRACE_TESTS")) std::fprintf(stderr, "trace: tests were found in %s by %s, the folder is %s now: looked for again\n", u.root.c_str(), u.python.c_str(), root.c_str());
    return true;
}

namespace {
constexpr size_t kChecksShown = 500;  // (failed tests of a compiler's whose checks are problems)
constexpr size_t kManyTests = 500;  // (in a compiler's suites: their headings are shut at first)

// compiler.builds' folders: "~/" the home folder's.
std::vector<std::string> suite_folders(std::vector<std::string> named) {
    for (std::string& f : named) f = from_tilde(f);
    return named;
}
}  // namespace

// The folder's tests found again, on a thread: CTest's in every build
// folder that has been configured, pytest's where there is Python to test.
void TestsFeature::find(bool built) {
    TestUi& u = *testui_;
    const std::string root = workspace_.build_root();
    if (root.empty() || u.looking) return;
    u.looking = true;
    u.look_again = false;
    ++gen_;
    // The Build tab's tasks that run the tests (`make test`, `make check`,
    // `npm test`), where no runner here lists them one by one: each an
    // entry of its own, that runs the task (and is marked by how it ended).
    std::vector<std::pair<std::string, std::string>> task_tests;  // (its name, its key)
    for (const BuildTask& t : build_.build_tasks()) {
        const std::string_view n = t.name;
        if (!t.config && t.system != "CMake" && t.system != "Python" && (n.ends_with(" test") || n.ends_with(" tests") || n.ends_with(" check")))
            task_tests.emplace_back(t.name, t.system + "\t" + t.name);  // (task_key's form)
    }
    std::vector<TestCase> kept;  // (the compilers' suites' tests, as they are)
    if (built && u.root == root)
        for (const TestCase& t : u.tests)
            if (t.adapter && t.adapter->suite) kept.push_back(t);
    tasks_.job([this, root, kept = std::move(kept), py = python_.python_waiter(), runners = tests_.test_runners(), more_builds = suite_folders(workspace_.config().compiler_builds), task_tests](std::stop_token stop) -> std::function<void()> {
        auto found = std::make_shared<Found>();
        Found& f = *found;
        f.root = root;
        if (StateDb* const db = blit_state()) f.kept = test_results_load(*db, root);
        auto configured = [](const std::string& d) { return fs_kind(d + "/CTestTestfile.cmake") == 1; };
        std::vector<std::string> dirs;
        // (Or one CMake says the programs of, in a project with no enable_testing().)
        auto testable = [&](const std::string& d) { return configured(d) || (!is_remote(d) && fs_kind(d + "/.cmake/api/v1/reply") == 2); };
        if (testable(root)) dirs.push_back(root);
        bool python = false;
        // (pytest's tests: its own files, pytest's section in pyproject.toml,
        // setup.cfg or tox.ini, test_*.py or *_test.py at the top or in a
        // tests folder and the folders in it, tests/python/ in a CMake
        // project that has Python bindings beside its C++.)
        const auto py_test = [](const std::string& n) { return n.ends_with(".py") && (n.starts_with("test_") || n.ends_with("_test.py") || n == "conftest.py"); };
        for (const FsEntry& e : fs_list(root)) {
            if (!e.dir) {
                python = python || e.name == "pytest.ini" || py_test(e.name);
                if (!python && (e.name == "pyproject.toml" || e.name == "setup.cfg" || e.name == "tox.ini")) {
                    std::string text;
                    python = fs_read(root + "/" + e.name, &text, 1u << 20) && (text.find("[tool.pytest") != std::string::npos || text.find("[tool:pytest]") != std::string::npos || text.find("[pytest]") != std::string::npos);
                }
                continue;
            }
            const std::string d = root + "/" + e.name;
            if (e.name == "tests" || e.name == "test" || e.name == "python")
                for (const FsEntry& t : fs_list(d)) {
                    python = python || py_test(t.name);
                    if (!python && t.dir && (t.name == "python" || t.name == "py" || t.name == "tests" || t.name == "unit"))
                        for (const FsEntry& u2 : fs_list(d + "/" + t.name)) python = python || py_test(u2.name);
                }
            if (testable(d)) dirs.push_back(d);
            else if (e.name.starts_with("build") || e.name.starts_with("cmake-build") || e.name == "out")  // (one level in: a preset's build/debug)
                for (const FsEntry& s : fs_list(d))
                    if (s.dir && testable(d + "/" + s.name)) dirs.push_back(d + "/" + s.name);
        }
        // (With an active CMake configuration, that folder's tests alone: appcmake.cpp.)
        if (const std::string active = is_remote(root) ? std::string() : cmake_active_build(root); !active.empty() && testable(active)) dirs = {active};
        std::string host, there;
        const bool remote = split_remote(root, &host, &there);
        // (The project's environment, waited for as a run configuration's is:
        // the ctest and pytest a terminal there would find.)
        ProjectEnv penv = project_env(root);
        for (int waited = 0; !penv.ready && waited < 4000; waited += 50) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            penv = project_env(root);
        }
        const std::string exports = project_env_exports(penv.vars);
        bool no_ctest = false;  // (the shell that would run it found none: said, where no test is found or above those that are)
        for (const std::string& d : dirs) {
            std::string out;
            if (!configured(d)) {
            } else if (!fs_run(root, exports + "command -v ctest >/dev/null 2>&1 || { echo blit-no-ctest; exit 1; }; ctest --show-only=json-v1 --test-dir " + sh_word(on_host(d)), &out, 30000)) {
                no_ctest = no_ctest || out.starts_with("blit-no-ctest");
                out.clear();
            }
            std::vector<TestCase> listed = parse_ctest_json(out, d);
            // The programs CMake makes there, with their sources; the test
            // programs among them (by their name, or a source's) that no
            // CTest test runs are asked for their tests too.
            std::vector<std::pair<std::string, std::string>> apart;  // (target, program)
            CmakeModel m;
            std::string why;
            if (!remote && cmake_read(d, &m, &why)) {
                const auto says_test = [](std::string_view path) {
                    std::string n(path.substr(path.rfind('/') + 1));
                    for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    return n.find("test") != std::string::npos || n.find("spec") != std::string::npos;
                };
                for (CmakeTarget& t : m.targets) {
                    if (t.type != "EXECUTABLE" || t.artifacts.empty()) continue;
                    const std::string& program = t.artifacts[0];
                    if (apart.size() < 64 && (says_test(t.name) || std::ranges::any_of(t.sources, says_test)) && fs_kind(program) == 1 &&
                        std::ranges::none_of(listed, [&](const TestCase& c) { return std::ranges::find(c.command, program) != c.command.end(); }))
                        apart.emplace_back(t.name, program);
                    f.sources[program] = std::move(t.sources);
                }
            }
            // A test program of GoogleTest's, Catch2's or doctest's that CTest
            // runs as one test (its program alone, no filter): its own tests
            // in its place, as it lists them. Which framework, by the words
            // its program has in it (nothing else is run to ask).
            std::string probe;
            std::set<std::string> probed;
            for (const TestCase& t : listed)
                if (t.command.size() == 1 && t.command[0].starts_with('/') && probed.insert(t.command[0]).second) probe += " " + sh_word(t.command[0]);
            for (const auto& [target, program] : apart) probe += " " + sh_word(program);
            std::vector<std::pair<std::string, std::string>> kinds;  // (program, framework)
            if (!probe.empty()) {
                std::string said;
                fs_run(root, "for p in" + probe + "; do " + cpp_tests_which() + "; done; true", &said, 30000);
                for (size_t at = 0; at < said.size();) {
                    size_t nl = said.find('\n', at);
                    if (nl == std::string::npos) nl = said.size();
                    const std::string l = said.substr(at, nl - at);
                    at = nl + 1;
                    if (const size_t sp = l.find(' '); sp != std::string::npos) kinds.emplace_back(l.substr(sp + 1), l.substr(0, sp));
                }
            }
            const auto its_own = [&](const std::string& framework, const std::string& program, const std::string& cwd, const std::string& name) {
                const std::string run = exports + "cd " + sh_word(on_host(cwd)) + " && " + sh_word(program);
                std::string text;
                if (const CppTests* const kind = cpp_tests(framework))
                    for (const CppTests::Ask& a : kind->ask) {
                        if (a.arguments.empty()) break;
                        fs_run(root, run + " " + std::string(a.arguments) + " 2>/dev/null; true", &text, 30000);
                        if (text.find(a.has) != std::string::npos) break;
                    }
                return parse_framework_list(framework, text, name, d, program, cwd);
            };
            for (const auto& [target, program] : apart)
                for (const auto& [asked, framework] : kinds)
                    if (asked == program) std::ranges::move(its_own(framework, program, d, target), std::back_inserter(f.tests));
            for (TestCase& t : listed) {
                std::vector<TestCase> own;
                for (const auto& [program, framework] : kinds) {
                    if (t.command.size() != 1 || t.command[0] != program) continue;
                    own = its_own(framework, program, t.cwd.empty() ? d : t.cwd, t.name);
                    for (TestCase& c : own) c.ctest = t.id, c.env = t.env, c.env_changes = t.env_changes;  // (run as its CTest test is: its environment too)
                }
                if (own.empty()) own.push_back(std::move(t));
                for (TestCase& c : own) {
                    if (remote) {  // (what it runs, and where, are paths there: debugged there)
                        if (!c.command.empty() && c.command[0].starts_with('/')) c.command[0] = remote_path(host, c.command[0]);
                        if (c.cwd.starts_with('/')) c.cwd = remote_path(host, c.cwd);
                    }
                    f.tests.push_back(std::move(c));
                }
            }
        }
        std::string said;  // (pytest's last line, or its Python's: why none were found)
        if (python) {
            f.python = py(root, root);  // (the project's, waited for on this worker thread: another machine's, as it names it)
            if (std::getenv("BLIT_TRACE_TESTS")) std::fprintf(stderr, "trace: tests in %s by %s\n", root.c_str(), f.python.c_str());
            std::string out;
            fs_run(root, exports + python_module(f.python, "pytest") + " --collect-only -q 2>&1", &out, 60000);
            std::vector<TestCase> listed = parse_pytest_collect(out);
            if (listed.empty() && pytest_missing(out)) {  // (unittest's own, which need nothing but Python)
                std::string own;
                std::vector<std::string> wrong;
                fs_run(root, exports + f.python + " -c " + sh_word(kUnittestModule) + " --list 2>/dev/null", &own, 60000, stop);
                listed = parse_unittest_list(own, &wrong);
                f.unittest = !listed.empty();
                if (f.unittest && !wrong.empty())
                    f.missing = "Not listed: " + wrong.front() + (wrong.size() > 1 ? " (and " + std::to_string(wrong.size() - 1) + " more)" : std::string());
            }
            std::ranges::move(listed, std::back_inserter(f.tests));
            while (!out.empty() && std::isspace(static_cast<unsigned char>(out.back()))) out.pop_back();
            said = out.substr(out.find_last_of('\n') + 1);  // (npos + 1: all of it)
        }
        // HDL tests: in the folder and the folders in it (not a build's, nor
        // a formal run's own folder, which has a copy of its file).
        std::vector<std::string> folders{root};
        const std::vector<FsEntry> top = fs_list(root);
        // (Whether a folder has this file, a path from it: only asked for where
        // its list has the name, as on another machine each question waits for
        // its answer, and there are ten a folder.)
        const auto has_file = [](const std::string& d, const std::vector<FsEntry>& here, std::string_view file) {
            const std::string_view first = file.substr(0, file.find('/'));
            return std::ranges::any_of(here, [&](const FsEntry& e) { return e.name == first; }) && fs_kind(d + "/" + std::string(file)) == 1;
        };
        for (const FsEntry& e : top)
            if (e.dir && !e.name.starts_with('.') && e.name != "node_modules" && !e.name.starts_with("build") && !e.name.starts_with("cmake-build")) folders.push_back(root + "/" + e.name);
        std::vector<const TestAdapter*> whole;  // (adapters the folder itself is one's: the folders in it are listed with it)
        std::string runner_said;  // (a runner found whose list said nothing: its last line)
        for (const std::string& d : folders) {
            const std::vector<FsEntry> here = d == root ? top : fs_list(d);
            const bool formal_own = std::ranges::any_of(here, [](const FsEntry& e) { return !e.dir && e.name == "logfile.txt"; });
            const std::string rel = d == root ? std::string() : d.substr(root.size() + 1);
            for (const FsEntry& e : here) {
                const FormalTool* const tool = e.dir ? nullptr : formal_tool(e.name);
                if (!tool || (formal_own && e.name == "config" + std::string(tool->ends))) continue;
                std::string text;
                if (!fs_read(d + "/" + e.name, &text, 1u << 20)) continue;
                const SbyFile sf = tool->read(text);
                const std::string file = rel.empty() ? e.name : rel + "/" + e.name;
                for (const std::string& task : sf.tasks.empty() ? std::vector<std::string>{std::string()} : sf.tasks) {
                    TestCase t;
                    t.runner = TestCase::kFormal;
                    t.id = file + (task.empty() ? "" : ":" + task);
                    t.name = task.empty() ? e.name.substr(0, e.name.size() - tool->ends.size()) : task;
                    t.group = file;
                    t.dir = d;
                    t.cwd = e.name;
                    t.command = sf.files;
                    f.tests.push_back(std::move(t));
                }
            }
            for (const TestRunner& r : runners) {
                if (r.adapter && r.adapter->suite) continue;  // (below)
                if (r.adapter && d != root && std::ranges::any_of(whole, [&](const TestAdapter* a) {
                        return a->extension == std::string_view(r.adapter->extension) && (!*a->apart_unless || has_file(root, top, a->apart_unless));
                    }))
                    continue;
                if (!r.unless.empty() && has_file(d, here, r.unless)) continue;
                if (r.adapter) {
                    if (std::ranges::none_of(r.detect, [&](const std::string& g) { return has_file(d, here, g); })) continue;
                    if (d == root) whole.push_back(r.adapter);
                    if (r.adapter->trusted && folder_held_back(root)) {
                        const std::string wait = r.name + "'s tests are listed once this folder is trusted";
                        f.missing += (f.missing.empty() ? "" : "; ") + wait;
                        runner_said += (runner_said.empty() ? "" : "; ") + wait;
                        continue;
                    }
                    std::string out;
                    std::string check;
                    for (const std::string& p : r.adapter->programs) check += "command -v " + p + " >/dev/null 2>&1 || { echo blit-no-" + p + "; exit 1; }; ";
                    // (Every test program is built to be asked: a first build takes minutes.)
                    fs_run(d, exports + check + "cd " + sh_word(on_host(d)) + " && { " + r.list + "; } 2>&1", &out, 1'800'000, stop);
                    if (stop.stop_requested()) return {};
                    if (out.starts_with("blit-no-")) {
                        const std::string missing = not_installed(out.substr(8, out.find('\n') - 8), host);
                        f.missing += (f.missing.empty() ? "" : "; ") + missing + ", so " + r.name + "'s tests are not listed";
                        runner_said += (runner_said.empty() ? "" : "; ") + missing;
                        continue;
                    }
                    std::vector<TestCase> listed = r.adapter->list(out);
                    if (listed.empty()) {
                        const std::string line = runner_said_line(out);
                        runner_said += (runner_said.empty() ? "" : "; ") + r.name + (line.empty() || line.starts_with('{') ? " listed no tests" : ": " + line);
                    }
                    for (TestCase& t : listed) {
                        t.runner = TestCase::kHdl;
                        t.adapter = r.adapter;
                        t.dir = d;
                        t.cwd = r.name;
                        if (remote) {  // (paths there: debugged, and its files opened, there)
                            for (std::string* p : {&t.home, &t.source})
                                if (p->starts_with('/')) *p = remote_path(host, *p);
                            if (!t.command.empty()) t.command[0] = remote_path(host, t.command[0]);
                        }
                        f.tests.push_back(std::move(t));
                    }
                    continue;
                }
                const FsEntry* hit = nullptr;
                for (const FsEntry& e : here)
                    if (!e.dir && std::ranges::any_of(r.detect, [&](const std::string& g) { return fnmatch(g.c_str(), e.name.c_str(), 0) == 0; })) {
                        hit = &e;
                        break;
                    }
                if (!hit) continue;
                if (!r.contains.empty()) {
                    std::string text;
                    if (!fs_read(d + "/" + hit->name, &text, 1u << 20) || text.find(r.contains) == std::string::npos) continue;
                }
                if (f.python.empty() && (r.list.find("{python}") != std::string::npos || r.run.find("{python}") != std::string::npos)) f.python = py(root, root);
                TestRunner as_list = r;
                as_list.run = r.list, as_list.some.clear();
                std::string out;
                const bool ran = fs_run(d, exports + "cd " + sh_word(on_host(d)) + " && " + test_runner_command(as_list, {}, {}, f.python) + " 2>&1", &out, 120000);
                const std::vector<std::string> ids = ran ? parse_test_list(out) : std::vector<std::string>{};
                for (const std::string& id : ids) {
                    TestCase t;
                    t.runner = TestCase::kHdl;
                    t.id = t.name = id;
                    t.group = rel.empty() ? r.name : r.name + " in " + rel;
                    t.dir = d;
                    t.cwd = r.name;
                    f.tests.push_back(std::move(t));
                }
                if (ids.empty()) {
                    while (!out.empty() && std::isspace(static_cast<unsigned char>(out.back()))) out.pop_back();
                    const std::string last = out.substr(out.find_last_of('\n') + 1);
                    runner_said += (runner_said.empty() ? "" : "; ") + r.name + (last.empty() ? " listed no tests" : ": " + last);
                }
            }
        }
        // Compilers' test suites (checkfail.hpp), by the project's builds: the
        // CMake configuration in use, where there is one, else each of them.
        for (const TestRunner& r : runners) {
            if (!r.adapter || !r.adapter->suite || stop.stop_requested()) continue;
            if (std::ranges::any_of(kept, [&](const TestCase& t) { return t.cwd == r.name; })) {
                for (const TestCase& t : kept)
                    if (t.cwd == r.name) f.tests.push_back(t);
                continue;
            }
            std::string out;
            std::vector<std::string> builds;
            const std::string active = remote ? std::string() : cmake_active_build(root);
            if (!active.empty()) builds.push_back(active);
            for (const std::string& b : more_builds) builds.push_back(remote && !b.starts_with("~/") ? b.starts_with('/') ? b : on_host(root) + "/" + b : b);
            fs_run(root, "cd " + sh_word(on_host(root)) + " && " + suite_builds_sh(builds, r.adapter->suite->find), &out, 120'000, stop);
            std::vector<std::pair<std::string, std::string>> in;  // (folder, its build's name)
            std::error_code ec;
            for (const std::string_view l : str_split(out, '\n')) {
                if (!l.starts_with('/')) continue;
                const size_t tab = l.find('\t');
                std::string d(l.substr(0, tab));
                if (!active.empty() && fs_kind(d + "/CMakeCache.txt") == 1 && !std::filesystem::equivalent(d, active, ec) &&
                    std::ranges::none_of(more_builds, [&](const std::string& b) { return std::filesystem::equivalent(b.starts_with('/') ? b : root + "/" + b, d, ec); }))
                    continue;  // (another configuration's)
                in.emplace_back(remote ? remote_path(host, d) : d, tab == std::string_view::npos ? std::string() : std::string(l.substr(tab + 1)));
            }
            std::string real;  // (the folder as the system resolves it, as the listings name its files)
            if (!in.empty()) fs_run(root, "cd " + sh_word(on_host(root)) + " && pwd -P", &real, 10'000, stop);
            real = std::string(str_trim(real));
            if (!in.empty() && !remote && folder_held_back(root)) {  // (listing them runs the project's own programs)
                const std::string wait = r.name + "'s tests are listed once this folder is trusted";
                f.missing += (f.missing.empty() ? "" : "; ") + wait;
                runner_said += (runner_said.empty() ? "" : "; ") + wait;
                continue;
            }
            std::set<std::string> groups;  // (of the builds before)
            for (const auto& [d, build] : in) {
                out.clear();
                fs_run(d, exports + "cd " + sh_word(on_host(d)) + " && { " + r.list + "\n} 2>&1", &out, 1'800'000, stop);
                if (stop.stop_requested()) return {};
                if (out.starts_with("blit-no-")) {
                    const std::string missing = not_installed(out.substr(8, out.find('\n') - 8), host);
                    f.missing += (f.missing.empty() ? "" : "; ") + missing + ", so " + r.name + "'s tests are not listed";
                    runner_said += (runner_said.empty() ? "" : "; ") + missing;
                    break;
                }
                std::vector<TestCase> listed = r.adapter->list(out);
                if (listed.empty()) {
                    const std::string line = runner_said_line(out);
                    runner_said += (runner_said.empty() ? "" : "; ") + r.name + (line.empty() ? " listed no tests" : ": " + line);
                    if (!f.tests.empty()) f.missing += (f.missing.empty() ? "" : "; ") + (r.name + (line.empty() ? " listed no tests" : ": " + line));
                }
                std::set<std::string> own;
                for (TestCase& t : listed) {
                    own.insert(t.group);
                    if (groups.contains(t.group)) t.group += " (" + build + ")";  // (the same suite in another build)
                    t.runner = TestCase::kHdl;
                    t.adapter = r.adapter;
                    t.dir = d;
                    t.cwd = r.name;
                    if (real.starts_with('/') && t.source.starts_with(real + "/")) t.source = on_host(root) + t.source.substr(real.size());
                    if (remote && t.source.starts_with('/')) t.source = remote_path(host, t.source);
                    f.tests.push_back(std::move(t));
                }
                groups.merge(own);
            }
        }
        std::string js_missing;
        {
            std::vector<TestCase> js = find_js_cases(root, exports, &js_missing);
            f.tests.insert(f.tests.end(), std::make_move_iterator(js.begin()), std::make_move_iterator(js.end()));
        }
        f.hardware = TestHardware::look(root, stop);
        for (const auto& [name, key] : task_tests) {
            TestCase t;
            t.runner = TestCase::kOutput;
            t.id = t.name = name;
            t.group = "Build tab";
            t.dir = key;
            f.tests.push_back(std::move(t));
        }
        if (!runner_said.empty()) said = runner_said + (said.empty() ? "" : "; " + said);
        if (no_ctest) said = not_installed("ctest", host) + (said.empty() ? "" : "; " + said);
        if (no_ctest) f.missing = not_installed("ctest", host) + ", so CTest's tests are not listed";
        if (!js_missing.empty()) f.missing += (f.missing.empty() ? "" : "; ") + js_missing, said += (said.empty() ? "" : "; ") + js_missing;
        // (Formal runs listed without the tool to run them: said above them, before a run fails them all.)
        for (const FormalTool& tool : formal_tools()) {
            if (std::ranges::none_of(f.tests, [&](const TestCase& t) { return t.runner == TestCase::kFormal && formal_tool(t.cwd) == &tool; })) continue;
            std::string out;
            const std::string program(tool.program);
            if (!fs_run(root, exports + "command -v " + program + " >/dev/null 2>&1 || echo blit-no-" + program, &out, 10000) || out.starts_with("blit-no-"))
                f.missing += (f.missing.empty() ? "" : "; ") + not_installed(program, host) + ": " + std::string(tool.what) + " cannot run (YosysHQ's OSS CAD Suite has it)";
        }
        // (A folder of HDL: its runners named, not C's and Python's.)
        const bool hdl = std::ranges::any_of(folders, [](const std::string& d) {
            return std::ranges::any_of(fs_list(d), [](const FsEntry& e) { return !e.dir && (e.name.ends_with(".sv") || e.name.ends_with(".v") || e.name.ends_with(".vhd") || e.name.ends_with(".vhdl")); });
        });
        if (f.tests.empty())
            f.note = dirs.empty() && !python && said.empty() && hdl ? "No tests found: SymbiYosys's .sby files, VUnit's run.py, cocotb's Makefile and SVUnit's *_unit_test.sv are looked for in the folder and the folders in it, "
                                                                      "a build's test task in the Build tab, and init.lua's blit.tests.add adds another runner"
                     : dirs.empty() && !python && said.empty() ? "No tests found: CTest's are found in a build folder that has been configured, pytest's beside a test_*.py, Vitest's and Jest's beside a package.json that names them, and a build's test task (make test) in the Build tab"
                     : said.empty()          ? "No tests found"
                                             : "No tests found: " + said;
        return [this, found] { taken(found.get()); };
    });
}

void TestsFeature::arrived() { props_->sync(); }

// The folder's tests have been found.
void TestsFeature::taken(Found* f) {
    TestUi& u = *testui_;
    // (Hardware tests are listed once for each board: those known first.)
    if (const std::string root = workspace_.build_root(); !f->hardware.empty() && f->root == root && !build_.built_for(root)) {
        return build_.when_built([this, found = std::make_shared<Found>(std::move(*f))] { taken(found.get()); });
    }
    u.looking = false;
    // (Found in a folder that is no longer the one worked in: a file opened
    // first, its project chosen while they were being looked for. Looked
    // for again there; a run asked for meanwhile waits for those.)
    if (const std::string root = workspace_.build_root(); !root.empty() && f->root != root) {
        if (std::getenv("BLIT_TRACE_TESTS")) std::fprintf(stderr, "trace: tests found in %s by %s dropped: the folder is %s now\n", f->root.c_str(), f->python.c_str(), root.c_str());
        find();
        return;
    }
    u.looked = true;
    // How the tests that are still there went last time stays; one not known
    // yet here went as was kept of it, by this blit or one before.
    std::unordered_set<std::string> known;
    {
        const bool same_root = u.root.empty() || u.root == f->root;  // (another folder's tests of the same names are others)
        std::unordered_map<std::string, TestCase*> were;
        for (TestCase& old : u.tests)
            if (std::string key = test_result_key(old); same_root && !key.empty()) known.insert(key), were.emplace(std::move(key), &old);
        size_t suites = 0;
        for (TestCase& t : f->tests) {
            suites += t.adapter && t.adapter->suite;
            if (const auto at = were.find(test_result_key(t)); at != were.end()) test_result_copy(*at->second, &t);
        }
        // (A compiler's thousands of tests: their folders alone at first.)
        if (suites > kManyTests && !std::exchange(u.shut_many, true))
            for (const TestCase& t : f->tests)
                if (t.adapter && t.adapter->suite) u.shut.insert(t.group);
    }
    // A task's output's tests stay, unless a runner here has them now (its own takes how it went, if it has not run).
    std::unordered_map<std::string, size_t> listed;  // (by the name an output or a JUnit report gives each)
    if (std::ranges::any_of(u.tests, [](const TestCase& t) { return t.runner == TestCase::kOutput; }))
        for (size_t i = 0; i < f->tests.size(); ++i)
            if (const TestCase& t = f->tests[i]; t.runner == TestCase::kCTest || t.runner == TestCase::kPytest) listed.emplace(t.runner == TestCase::kPytest ? pytest_junit_name(t.id) : t.id, i);
    for (TestCase& old : u.tests) {
        if (old.runner != TestCase::kOutput) continue;
        if (std::ranges::any_of(f->tests, [&](const TestCase& t) { return t.runner == TestCase::kOutput && t.id == old.id && t.group == old.group; })) continue;  // (a task listed again: how it went, taken above)
        const auto same = listed.find(old.id);
        if (same == listed.end()) f->tests.push_back(std::move(old));
        else if (TestCase& t = f->tests[same->second]; t.result == TestCase::kNotRun) t.result = old.result, t.message = old.message;
    }
    u.tests = std::move(f->tests);
    u.root = f->root;
    u.python = std::move(f->python);
    u.unittest = f->unittest;
    u.note = std::move(f->note);
    u.missing = std::move(f->missing);
    u.sources = std::move(f->sources);
    hardware_->found(std::move(f->hardware));
    hardware_->list(&u.tests, true);
    u.results.loaded(u.root, f->kept);
    if (!f->kept.empty())
        for (TestCase& t : u.tests) {
            const std::string key = test_result_key(t);
            if (const auto at = f->kept.find(key); at != f->kept.end() && !known.contains(key)) test_result_copy(at->second, &t);
        }
    keep_results();  // (a run that ended while they were looked for)
    if (const std::string why = hardware_->why_none(); !why.empty()) (u.tests.empty() ? u.note : u.missing) = u.tests.empty() || u.missing.empty() ? why : u.missing + "; " + why;
    u.sel = 0;
    ++gen_;
    status_.redraw();
    if (u.look_again) {  // (a build ended meanwhile: what waits, waits for the tests it made)
        find(true);
        if (u.looking) return;
    }
    if (const auto keys = std::exchange(u.pending, std::nullopt)) {  // (a run asked for meanwhile)
        const auto trial = std::exchange(u.pending_trial, nullptr);
        const auto replay = std::exchange(u.pending_replay, nullptr);
        run_keys(*keys, std::exchange(u.pending_repeat, 0), std::exchange(u.pending_coverage, false), trial, replay);
    }
    if (std::exchange(u.pending_here, false)) run_here();
    if (const u8 w = std::exchange(u.pending_around, u8{0})) run_around(w == 2);
    if (std::exchange(u.pending_touched, false)) run_touched();
    if (std::exchange(u.pending_debug, false)) debug_here();
    if (const auto p = std::exchange(u.pending_press, std::nullopt)) {
        const std::vector<size_t> which = cpp_cases(u.tests, u.sources, p->path, p->def);
        if (which.empty()) status_.notify(p->def.name + " is in none of the test programs here: those of CTest's tests are asked what they have, and those CMake builds whose name or sources say test", 1);
        else p->debugged ? debug_these(which) : run(which);
    }
    if (const auto ids = std::exchange(u.pending_golden, std::nullopt)) {
        std::vector<size_t> which;
        for (size_t i = 0; i < u.tests.size(); ++i)
            if (std::ranges::find(*ids, u.tests[i].id) != ids->end()) which.push_back(i);
        golden_review(which);
    }
}

// How the tests went written to blit's state: only
// those that went otherwise than what is there.
void TestsFeature::keep_results() {
    TestUi& u = *testui_;
    if (!u.looked || u.looking || u.root.empty() || !blit_state()) return;
    ResultChanges c = u.results.changed(u.root, u.tests);
    if (c.put.empty() && c.gone.empty()) return;
    session_.state_run([c = std::move(c)] {
        if (StateDb* const db = blit_state()) (void)test_results_keep(*db, c, now_seconds());
    });
}

// Hardware tests run (apptesthw.cpp), then the others asked for with them.
void TestsFeature::run_hardware(std::vector<std::string> ids, std::vector<std::string> after, u32 times) {
    TestUi& u = *testui_;
    const auto rest = [this](const std::vector<std::string>& others) {
        std::vector<size_t> which;
        for (size_t i = 0; i < testui_->tests.size(); ++i)
            if (std::ranges::find(others, testui_->tests[i].id) != others.end()) which.push_back(i);
        if (!which.empty()) run(which);
    };
    if (!hardware_->may_run(ids.size(), [this, ids, times] {
            if (!testui_->running) run_hardware(ids, {}, times);
        }))
        return rest(after);  // (the others do not wait for it)
    u.last_run = ids;
    u.last_run.insert(u.last_run.end(), after.begin(), after.end());
    u.running = true;
    u.stopping = false;
    u.term = 0;
    u.started = now_seconds();
    ++gen_;
    const auto changed = [this] {
        ++gen_;
        status_.redraw();
    };
    hardware_->run(&u.tests, {std::move(ids), times, changed, [this, rest, after = std::move(after)](const std::string& said) {
        TestUi& v = *testui_;
        v.running = false;
        const std::vector<std::string> asked = v.last_run;
        status_.notify(said);
        if (!v.stopping) rest(after);
        v.last_run = asked;
        keep_results();
        ++gen_;
        status_.redraw();
    }});
    status_.redraw();
}

void TestsFeature::hardware_show() { hardware_->page(); }

// The run configurations with a board are others now: the tests listed for those.
void TestsFeature::hardware_changed() {
    TestUi& u = *testui_;
    if (!u.looked || u.looking || u.running || !hardware_->any() || !build_.built_for(u.root) || !hardware_->list(&u.tests, false)) return;
    ++gen_;
    if (u.tests.empty()) u.note = hardware_->why_none();
}

// Runs the tests given (all, if none), each runner's in one command, one
// after another in the output terminal, each writing its report; the run
// configuration's environment theirs too.
// blit's pytest plugins in a folder there.
bool TestsFeature::plugins_write(const std::string& dir) {
    std::string err;
    return fs_mkdirs(dir, &err) && fs_write(dir + "/blit_pytest.py", kPytestPlugin, &err) && fs_write(dir + "/blit_fixtures.py", kFixturePytest, &err) && fs_write(dir + "/blit_replay.py", kReplayPytest, &err) &&
           fs_write(dir + "/blit_unittest.py", kUnittestModule, &err);
}

// A run asked for before, now that it can start: its tests as they are
// listed now (they may have been found again since), as many times as asked.
void TestsFeature::run_keys(const std::vector<std::string>& keys, u32 repeat, bool coverage, const std::shared_ptr<const GoldenTrial>& trial, const std::shared_ptr<const PropReplaying>& replay) {
    TestUi& u = *testui_;
    const std::vector<size_t> which = tests_of_keys(u.tests, keys);
    if (which.empty() && !keys.empty()) return u.each.reset(), status_.notify("The tests asked for are not among those here now: none were run", 1);
    u.repeat = repeat;
    run(which, coverage, trial, replay);
    u.repeat = 0;
}

void TestsFeature::run(const std::vector<size_t>& which, bool coverage, const std::shared_ptr<const GoldenTrial>& trial, const std::shared_ptr<const PropReplaying>& replay) {
    TestUi& u = *testui_;
    // (One run at a time: two over the same build folder and coverage
    // files would spoil each other's, and the first's reports go unread.)
    // (Asked again while a run is on its way, being readied on another
    // machine: that run is the one asked for, so nothing to say.)
    if (u.preparing) return;
    if (stress_->busy()) return status_.notify("A stress run is being got ready, or read: ask again in a moment", 1);
    if (u.running) return status_.notify("Tests are running: s in the Tests tab stops them", 1);
    if (u.reading) return status_.notify("The last run's reports are still being read: ask again in a moment", 1);
    // A task's output's tests: their tasks run again, one after another (with others, they are left out).
    u.tasks_left.clear();
    auto run_tasks = [this, &u](const std::vector<size_t>& of) {
        for (const size_t i : of)
            if (const TestCase& t = u.tests[i]; t.runner == TestCase::kOutput && !t.dir.empty() && std::ranges::find(u.tasks_left, t.dir) == u.tasks_left.end()) u.tasks_left.push_back(t.dir);
        if (!u.tasks_left.empty()) return task_next();
        // (A report's: run by what wrote it.)
        const std::string& g = u.tests[of[0]].group;
        status_.notify("Those came from " + g.substr(0, g.rfind(" (")) + ": run what writes it (twister, pio test, a task), and the Tests tab reads it again once it changes");
    };
    if (!which.empty() && std::ranges::all_of(which, [&](size_t i) { return i < u.tests.size() && u.tests[i].runner == TestCase::kOutput; })) return run_tasks(which);
    if (which.empty() && u.looked && !u.looking && std::ranges::all_of(u.tests, [](const TestCase& t) { return t.runner == TestCase::kOutput || t.runner == TestCase::kHardware; })) {
        std::vector<size_t> of;  // (all of them tasks': those tasks, `make test`)
        for (size_t i = 0; i < u.tests.size(); ++i)
            if (u.tests[i].runner == TestCase::kOutput) of.push_back(i);
        if (!of.empty()) return run_tasks(of);
    }
    if (tests_unready()) {  // (found first, in the folder worked in now; then it runs)
        u.pending = test_keys(u.tests, which);
        u.pending_repeat = u.repeat;
        u.pending_coverage = coverage;
        u.pending_trial = trial, u.pending_replay = replay;
        find();
        return status_.notify("Looking for the tests\xE2\x80\xA6");
    }
    if (u.tests.empty()) return status_.notify(u.note.empty() ? "No tests found" : u.note);
    // Hardware tests: run by themselves, after them the others. All of the
    // tests asked for are the others alone, where there are any: what
    // writes to a board is run when it is asked for by itself.
    {
        const auto hw = [&](size_t i) { return i < u.tests.size() && u.tests[i].runner == TestCase::kHardware; };
        std::vector<std::string> ids, others;
        for (const size_t i : which)
            if (i < u.tests.size()) (hw(i) ? ids : others).push_back(u.tests[i].id);
        if (which.empty() && std::ranges::all_of(u.tests, [](const TestCase& t) { return t.runner == TestCase::kHardware; }))
            for (const TestCase& t : u.tests) ids.push_back(t.id);
        if (!ids.empty() && coverage && others.empty()) return status_.notify("Hardware tests run on the board: they have no coverage");
        if (!ids.empty() && !coverage) return run_hardware(std::move(ids), std::move(others), u.repeat ? u.repeat : 1);
        if (!ids.empty()) {
            std::vector<size_t> rest;
            for (const size_t i : which)
                if (!hw(i)) rest.push_back(i);
            return run(rest, coverage);
        }
    }
    if (!trial) u.last_run.clear();
    for (const size_t i : which)
        if (i < u.tests.size() && !trial) u.last_run.push_back(u.tests[i].id);
    std::vector<size_t> pick = which;
    if (pick.empty())
        for (size_t i = 0; i < u.tests.size(); ++i)
            if (u.tests[i].runner != TestCase::kHardware) pick.push_back(i);
    std::vector<std::string> given;  // (the run configuration's variables, then the trial's or the replayed run's)
    if (const BuildTask* c = build_.run_config()) given = c->env;
    if (trial) given.insert(given.end(), trial->env.begin(), trial->env.end());
    if (replay) given.insert(given.end(), replay->given.env.begin(), replay->given.env.end());
    std::string env = given.empty() ? "" : "env ";
    for (const std::string& e : given) env += sh_word(e) + " ";
    u.replay = replay;
    u.replay_was = replay && pick.size() == 1 ? std::optional(u.tests[pick[0]]) : std::nullopt;
    u.run_lines.clear();
    const bool all = which.empty();
    // CTest: each build folder's in one command; pytest's in one.
    std::vector<std::string> dirs;
    for (const size_t i : pick)
        if ((u.tests[i].runner == TestCase::kCTest || u.tests[i].runner == TestCase::kFramework) && std::ranges::find(dirs, u.tests[i].dir) == dirs.end())
            dirs.push_back(u.tests[i].dir);
    // The reports are written where the tests run: on another machine, in
    // blit's cache there (read back once the run has ended, test_ended).
    std::string host, there, tmp;
    const bool remote = split_remote(u.root, &host, &there);
#if defined(__APPLE__)
    bool darwin = true;  // (where the tests run: a Mac's c++ is Clang)
#else
    bool darwin = false;
#endif
    if (remote) {
        if (coverage && !dirs.empty() && !u.caches) {  // (the folders' compilers first, read there: then it runs)
            u.preparing = true;
            tasks_.remote_errand([this, dirs, keys = test_keys(u.tests, which), coverage, trial, replay, repeat = u.repeat](std::stop_token stop) -> std::function<void()> {
                std::unordered_map<std::string, std::string> caches;
                std::string why;
                for (const std::string& d : dirs) (void)fs_read_whole(d + "/CMakeCache.txt", &caches[d], &why, 16u << 20, stop);  // (none: that folder is not CMake's)
                return [this, caches = std::move(caches), keys, coverage, trial, replay, repeat] {
                    testui_->preparing = false;
                    testui_->caches = std::move(caches);
                    run_keys(keys, repeat, coverage, trial, replay);
                };
            });
            return;
        }
        std::string in;
        const std::shared_ptr<Remote> r = remote_for(u.root, &in);
        if (!r || r->cache().empty()) return status_.notify("Not connected to " + host + ": the tests were not run", 1);
        tmp = remote_path(host, r->cache());
        darwin = r && r->system().starts_with("Darwin");
    } else {
        std::string why;
        tmp = private_tmp(&why);
        if (tmp.empty()) return status_.notify("The tests were not run: no folder for their reports: " + why, 1);
    }
    std::vector<std::string> parts;
    std::set<size_t> helpers;  // (parts that read coverage or clear the way: not a test, so their status is not the run's)
    auto helper = [&](std::string part) {
        helpers.insert(parts.size());
        parts.push_back(std::move(part));
    };
    u.reports.clear();
    u.cov_reports.clear();
    auto report = [&](const std::string& of = {}) {
        u.reports.emplace_back((trial ? trial->work : tmp) + "/blit-tests-" + std::to_string(::getpid()) + "-" + std::to_string(++u.runs) + ".xml", of);
        return u.reports.back().first;
    };
    auto here = [](const std::string& path) { return sh_word(on_host(path)); };  // (a path as the command there names it)
    for (const std::string& d : dirs) {
        std::string names, theirs;  // (CTest's tests to run; and those whose programs' own tests are run alone, left out of all of them)
        for (const size_t i : pick)
            if (u.tests[i].runner == TestCase::kCTest && u.tests[i].dir == d) names += (names.empty() ? "" : "|") + exactly(u.tests[i].id);
        std::set<std::string> left_out;
        for (const TestCase& t : u.tests)
            if (t.runner == TestCase::kFramework && t.dir == d && !t.ctest.empty() && left_out.insert(t.ctest).second)
                theirs += (theirs.empty() ? "" : "|") + exactly(t.ctest);
        std::string gcov;  // (with coverage: the gcov of the compiler the folder builds with, GCC's)
        std::string compiler;  // (and where that one says its gcov is, when it is not on the PATH)
        bool clang = false;    // (or Clang: its source-based coverage, else LLVM's gcov's text)
        if (coverage) {
            std::string cache;
            if (u.caches) cache = (*u.caches)[d];
            else fs_read(d + "/CMakeCache.txt", &cache);
            const size_t at = cache.find("CMAKE_CXX_COMPILER:");
            std::string cc = at == std::string::npos ? std::string() : cache.substr(cache.find('=', at) + 1, cache.find('\n', at) - cache.find('=', at) - 1);
            const size_t slash = cc.rfind('/'), gpp = cc.rfind("g++");
            const std::string name = slash == std::string::npos ? cc : cc.substr(slash + 1);
            if (name.find("clang") != std::string::npos || ((cc.empty() || cc.ends_with("/c++")) && darwin)) {
                clang = true;  // (Apple's c++ is Clang; and clang++ ends in g++ too, so it is looked for first)
            } else if (gpp != std::string::npos && (slash == std::string::npos || gpp > slash)) {
                compiler = cc;
                gcov = cc.replace(gpp, 3, "gcov");
            } else if (cc.empty() || cc.ends_with("/c++")) {
                gcov = "gcov";
            } else {
                status_.notify("Coverage is read with GCC's gcov or LLVM's tools: " + d.substr(d.rfind('/') + 1) + " builds with " + cc.substr(slash + 1));
            }
        }
        const std::string clear = gcov.empty() && !clang ? std::string() : "find " + here(d) + " -name '*.gcda' -delete; ";  // (this run's alone)
        // (Clang's source-based coverage: each test's profile written beside the reports, for llvm-profdata.)
        const std::string raw = clang ? tmp + "/blit-cov-" + std::to_string(::getpid()) + "-" + std::to_string(u.runs + 1) : std::string();
        const std::string profile = clang ? "LLVM_PROFILE_FILE=" + here(raw + "-%p.profraw") + " " : std::string();
        // (Tests at once, as many as the machine running them has cores, as
        // CTEST_PARALLEL_LEVEL says where it is set, or test.jobs; one at a
        // time under rr's chaos mode, which records them one by one anyway.
        // RUN_SERIAL and RESOURCE_LOCK are ctest's to keep.)
        const std::string jobs = !u.chaos.empty() || workspace_.config().test_jobs == 1 ? std::string()
                                 : workspace_.config().test_jobs > 1 ? " -j " + std::to_string(workspace_.config().test_jobs)
                                                      : std::string(" -j \"${CTEST_PARALLEL_LEVEL:-$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 1)}\"");
        const bool ctests = std::ranges::any_of(u.tests, [&](const TestCase& t) { return t.dir == d && (t.runner == TestCase::kCTest || !t.ctest.empty()); });  // (none: only programs CMake builds)
        if ((all && ctests) || !names.empty())
            parts.push_back(clear + profile + env + (u.chaos.empty() ? std::string() : "rr record --chaos -o \"$BLIT_RR_TRACE\" ") + "ctest --test-dir " + here(d) + jobs + " --output-on-failure --output-junit " + here(report(d)) +
                            (all ? (theirs.empty() ? "" : " -E " + sh_word("^(" + theirs + ")$")) : " -R " + sh_word("^(" + names + ")$")));
        else if (!clear.empty())
            helper(clear.substr(0, clear.size() - 2));  // (without its "; ")
        // A program's own tests: each program once, with its own filter, writing its report.
        std::vector<std::string> programs;
        for (const size_t i : pick) {
            const TestCase& t = u.tests[i];
            if (t.runner != TestCase::kFramework || t.dir != d || t.command.empty() || std::ranges::find(programs, t.command[0]) != programs.end()) continue;
            programs.push_back(t.command[0]);
            std::vector<std::string> ids;
            bool every = all;
            if (!all) {
                every = true;
                for (const TestCase& o : u.tests)
                    if (o.runner == TestCase::kFramework && o.command[0] == t.command[0]) {
                        const bool picked = std::ranges::any_of(pick, [&](size_t k) { return &u.tests[k] == &o; });
                        every = every && picked;
                        if (picked) ids.push_back(o.id);
                    }
                if (every) ids.clear();
            }
            std::string line = "(cd " + here(t.cwd.empty() ? d : t.cwd) + " && " + profile + env + ctest_env_words(t, given) + (u.chaos.empty() ? std::string() : "rr record --chaos -o \"$BLIT_RR_TRACE\" ") + here(t.command[0]);
            for (const std::string& a : framework_args(t.framework, ids, on_host(report("framework:" + t.command[0])))) line += " " + sh_word(a);
            for (const std::string& a : trial ? trial->program : std::vector<std::string>{}) line += " " + sh_word(a);
            parts.push_back(line + ")");
        }
        if (clang) {
            // Its profiles merged and exported as lcov, with every test program's
            // coverage map; else (built with --coverage) LLVM's gcov's text.
            // llvm-profdata and llvm-cov from the PATH, else Xcode's.
            std::string objects;
            std::set<std::string> among;
            for (const size_t i : pick)
                if ((u.tests[i].runner == TestCase::kCTest || u.tests[i].runner == TestCase::kFramework) && u.tests[i].dir == d && !u.tests[i].command.empty() && among.insert(u.tests[i].command[0]).second)
                    objects += (objects.empty() ? " " : " -object ") + here(u.tests[i].command[0]);
            const std::string lcov = report(), text = report();
            u.reports.pop_back(), u.reports.pop_back();
            u.cov_reports.push_back({lcov, d, false, CoverageKind::kLcov});
            u.cov_reports.push_back({text, d, false, CoverageKind::kGcovText});
            const std::string tool = "$(command -v llvm-%s || xcrun -f llvm-%s 2>/dev/null || echo llvm-%s)";
            auto named = [&](const char* t) {
                std::string x = tool;
                for (size_t at; (at = x.find("%s")) != std::string::npos;) x.replace(at, 2, t);
                return x;
            };
            helper("(cd " + here(d) + " && if ls " + here(raw) + "-*.profraw >/dev/null 2>&1; then " + named("profdata") + " merge -sparse " + here(raw) + "-*.profraw -o " +
                            here(raw + ".profdata") + " && " + named("cov") + " export -format=lcov -instr-profile " + here(raw + ".profdata") + objects + " > " + here(lcov) +
                            " 2>/dev/null; rm -f " + here(raw) + "-*.profraw " + here(raw + ".profdata") + "; else " + named("cov") + " gcov -t $(find . -name '*.gcda') > " +
                            here(text) + " 2>/dev/null; fi)");
        }
        if (!gcov.empty()) {
            const std::string out = report();
            u.reports.pop_back();
            u.cov_reports.push_back({out, d, false, CoverageKind::kGcovJson});
            // (Arch's gcc15 has g++-15 but its gcov only in GCC's own folder, which -print-prog-name knows.)
            const std::string run = compiler.empty() ? sh_word(gcov) : "\"$(command -v " + sh_word(gcov) + " || " + sh_word(compiler) + " -print-prog-name=gcov)\"";
            // (LLVM's gcov, Apple's, has no JSON: which it is, kept beside the report to say so.)
            helper("(cd " + here(d) + " && " + run + " --json-format --stdout $(find . -name '*.gcda') > " + here(out) + " 2>/dev/null || { v=$(" + run +
                            " --version 2>/dev/null | head -1); case \"$v\" in *LLVM*) echo \"$v\" > " + here(out + ".llvm") + ";; esac; })");
        }
    }
    std::string ids;
    for (const size_t i : pick)
        if (u.tests[i].runner == TestCase::kPytest) ids += " " + sh_word(u.tests[i].id);
    // (pytest's: with blit's plugin, which says each test's outcome as it
    // ends, written where they run; without it, if it cannot be.)
    // (On another machine, written on an errand first: then it runs.)
    std::string live;
    if (!ids.empty()) {
        const std::string dir = tmp + "/blit-pytest-" + std::to_string(::getpid());
        auto write = [dir] { return plugins_write(dir); };
        if (!u.plugins.contains(dir) && remote) {
            u.preparing = true;
            tasks_.remote_errand([this, dir, write, keys = test_keys(u.tests, which), coverage, trial, replay, repeat = u.repeat](std::stop_token) -> std::function<void()> {
                const bool ok = write();
                return [this, dir, ok, keys, coverage, trial, replay, repeat] {
                    testui_->preparing = false;
                    testui_->plugins[dir] = ok;
                    run_keys(keys, repeat, coverage, trial, replay);
                };
            });
            return;
        }
        if (!u.plugins.contains(dir)) u.plugins[dir] = write();
        if (u.unittest && !u.plugins[dir]) return status_.notify("The tests were not run: blit's module that runs them could not be written in " + dir, 1);
        if (u.plugins[dir]) live = "PYTHONPATH=" + here(dir) + "\"${PYTHONPATH:+:$PYTHONPATH}\" ";
    }
    u.caches.reset();
    // (python.pytest_args: the user's own, after blit's, before the ids.)
    std::string plugin = u.unittest ? std::string() : (live.empty() ? std::string() : " -p blit_pytest -p blit_fixtures -p blit_replay") + (workspace_.config().python_pytest_args.empty() ? std::string() : " " + workspace_.config().python_pytest_args);
    for (const std::string& a : trial ? trial->pytest : std::vector<std::string>{}) plugin += " " + sh_word(a);
    for (const std::string& a : replay ? replay->given.pytest : std::vector<std::string>{}) plugin += " " + sh_word(a);
    u.fixture_file.clear();
    if (!live.empty() && !trial && !replay && !u.unittest) {
        u.fixture_file = tmp + "/blit-fixtures-" + std::to_string(::getpid()) + "-" + std::to_string(++u.runs) + ".json";
        live = "BLIT_FIXTURES=" + here(u.fixture_file) + " " + live;
    }
    // (Hypothesis's observability: each property's cases written, as JSON
    // lines, to .hypothesis/observed in the folder it runs in, by the day.)
    u.hypo_file.clear();
    if (!ids.empty() && !trial && !replay && workspace_.config().test_hypothesis) {
        const std::time_t now = std::time(nullptr);
        std::tm day{};
        ::localtime_r(&now, &day);
        char date[16];
        std::strftime(date, sizeof date, "%Y-%m-%d", &day);
        u.hypo_file = u.root + "/.hypothesis/observed/" + date + "_testcases.jsonl";
        u.hypo_since = std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
        live = "HYPOTHESIS_EXPERIMENTAL_OBSERVABILITY=1 " + live;
    }
    if (!ids.empty()) {
        if (coverage) {  // (through coverage.py, which writes what ran as JSON after)
            const std::string cov = python_module(u.python, "coverage");
            parts.push_back(env + live + cov + (u.unittest ? " run -m blit_unittest" : " run -m pytest -q" + plugin) + " --junitxml=" + here(report()) + (all ? "" : ids));
            const std::string out = report();
            u.reports.pop_back();
            u.cov_reports.push_back({out, u.root, true, CoverageKind::kCoveragePy});
            helper(env + cov + " json -q -o " + here(out));  // (in the run configuration's environment too)
        } else {
            parts.push_back(env + live + u.pytest() + " -q" + plugin + " --junitxml=" + here(report()) + (all ? "" : ids));
        }
    }
    // A runner's: each folder's in one command, those chosen (or all, when all of its are).
    u.keep.clear();
    u.formal.clear();
    std::vector<std::pair<std::string, std::string>> hdl;  // (folder, runner)
    for (const size_t i : pick)
        if (const TestCase& t = u.tests[i]; t.runner == TestCase::kHdl && std::ranges::find(hdl, std::pair{t.dir, t.cwd}) == hdl.end()) hdl.emplace_back(t.dir, t.cwd);
    const std::vector<TestRunner> runners = hdl.empty() ? std::vector<TestRunner>{} : tests_.test_runners();
    for (const auto& [d, name] : hdl) {
        const auto r = std::ranges::find(runners, name, &TestRunner::name);
        if (r == runners.end()) {
            status_.notify(name + " is no longer a test runner here");
            continue;
        }
        std::vector<std::string> chosen;
        std::vector<const TestCase*> cases;  // (the same, for an adapter)
        size_t of_it = 0;
        for (const TestCase& t : u.tests) of_it += t.runner == TestCase::kHdl && t.dir == d && t.cwd == name;
        for (const size_t i : pick)
            if (const TestCase& t = u.tests[i]; t.runner == TestCase::kHdl && t.dir == d && t.cwd == name) chosen.push_back(t.id), cases.push_back(&t);
        if (chosen.size() == of_it) chosen.clear();
        std::string out;
        if (r->junit.empty()) {
            out = report(hdl_of(d, name));
        } else {
            u.reports.emplace_back(d + "/" + r->junit, hdl_of(d, name));
            out = u.reports.back().first;
            u.keep.push_back(out);
        }
        const std::string debug = name == "cocotb" ? std::exchange(u.debug_env, {}) : std::string();
        // (Its environment given to a shell of its own: a runner's command may be a compound one, a case, which takes none.)
        // (With coverage, where the runner has a way to it: MATLAB's, as Cobertura's XML.)
        std::string cobertura;
        if (coverage && !r->cover.empty()) {
            cobertura = report();
            u.reports.pop_back();
            u.cov_reports.push_back({cobertura, d, false, CoverageKind::kCobertura});
            helper("rm -f " + here(cobertura));
        }
        const std::string runner = r->adapter ? r->adapter->run(cases, chosen.empty(), on_host(out)) : test_runner_command(*r, chosen, on_host(out), u.python, cobertura.empty() ? std::string() : on_host(cobertura));
        if (r->adapter && r->adapter->suite) {  // (the environment set, not given to a shell in an argument: the command can be too long for one)
            parts.push_back("(cd " + here(d) + " && { " + (env.empty() ? std::string() : "export" + env.substr(3) + "; ") + runner + "\n})");
            continue;
        }
        parts.push_back("(cd " + here(d) + " && " + (r->junit.empty() ? std::string() : "rm -f " + here(out) + "; ") +
                        (env.empty() && debug.empty() ? runner : env + debug + "sh -c " + sh_word(runner)) + ")");
    }
    // Vitest's and Jest's: each folder's in one command, or two: the files
    // all of whose tests are chosen, and those with some, by their names.
    std::vector<std::pair<std::string, std::string>> suites;  // (folder, runner)
    for (const size_t i : pick)
        if (const TestCase& t = u.tests[i]; t.runner == TestCase::kSuite && std::ranges::find(suites, std::pair{t.dir, t.framework}) == suites.end()) suites.emplace_back(t.dir, t.framework);
    const std::set<size_t> picked(pick.begin(), pick.end());
    for (const auto& [d, name] : suites) {
        const JsRunner* r = js_runner(name);
        if (!r) continue;
        std::map<std::string, std::vector<std::vector<std::string>>> some;  // (each file with a test chosen: those chosen)
        std::set<std::string> partly;
        for (size_t i = 0; i < u.tests.size(); ++i) {
            const TestCase& t = u.tests[i];
            if (t.runner != TestCase::kSuite || t.dir != d || t.framework != name) continue;
            if (picked.contains(i)) some[t.file].push_back(t.names);
            else partly.insert(t.file);
        }
        std::vector<std::string> whole, part;
        std::vector<std::vector<std::string>> names;
        for (const auto& [file, chosen] : some) {
            (partly.contains(file) ? part : whole).push_back(file);
            if (partly.contains(file)) names.insert(names.end(), chosen.begin(), chosen.end());
        }
        auto add = [&](const std::vector<std::string>& files, const std::string& pattern) {
            const std::string out = report(suite_of(d, name));
            const std::string cov = coverage ? out + ".cov" : std::string();
            std::string line = "(cd " + here(d) + " && " + js_path_sh() + "command -v " + r->package + " >/dev/null 2>&1 || { echo \"" + name + " is not installed here: " +
                               (is_remote(d) ? std::string("npm install") : js_install_command(d)) + " installs what package.json names\"; exit 127; }; " + env + r->package;
            for (const std::string& a : r->run(files, pattern, on_host(out), cov.empty() ? cov : on_host(cov))) line += " " + sh_word(a);
            if (trial) line += " -u";  // (both runners' --updateSnapshot)
            parts.push_back(line + ")");
            if (!coverage) return;
            const std::string lcov = report();
            u.reports.pop_back();
            u.cov_reports.push_back({lcov, d, false, CoverageKind::kLcov});
            helper("{ mv " + here(cov) + "/lcov.info " + here(lcov) + " 2>/dev/null; rm -rf " + here(cov) + "; }");
        };
        // (All of them: no file named, so that a new one is run too.)
        const bool every = partly.empty() && part.empty() && all;
        if (every) add({}, {});
        else if (!whole.empty()) add(whole, {});
        if (!part.empty()) add(part, js_names_pattern(names));
    }
    // Formal runs: each file's tasks chosen, in one run of its tool in its folder.
    std::vector<std::pair<std::string, std::string>> formal;  // (folder, file)
    for (const size_t i : pick)
        if (const TestCase& t = u.tests[i]; t.runner == TestCase::kFormal && std::ranges::find(formal, std::pair{t.dir, t.cwd}) == formal.end()) formal.emplace_back(t.dir, t.cwd);
    for (const auto& [d, file] : formal) {
        const FormalTool* const tool = formal_tool(file);
        if (!tool) continue;
        std::string tasks, last;  // (last: what says how the last run went)
        for (const size_t i : pick)
            if (TestCase& t = u.tests[i]; t.runner == TestCase::kFormal && t.dir == d && t.cwd == file) {
                const std::string task = t.id.find(':') == std::string::npos ? std::string() : t.id.substr(t.id.rfind(':') + 1);
                if (!task.empty()) tasks += " " + sh_word(task);
                const std::string work = tool->workdir(file, task);
                for (const std::string& r : tool->results) last += " " + sh_word(work + "/" + r);
                u.formal.push_back({t.id, d + "/" + work, tool});
                t.waves.clear();
                u.traces.erase(t.id);
            }
        parts.push_back("(cd " + here(d) + " && rm -f" + last + " && " + env + std::string(tool->program) + " -f " + sh_word(file) + tasks + ")");
    }
    if (!u.formal.empty()) build_.forget_problems(u.formal_problems);
    u.started = now_seconds();
    std::string cmd;
    // (Each part run whatever the one before did, and the whole failed if
    // any part failed, not only the last: CTest then pytest, say.)
    if (parts.size() == 1) cmd = parts[0];
    else if (parts.size() > 1) {
        cmd = "blit_rc=0";
        for (size_t i = 0; i < parts.size(); ++i) cmd += helpers.contains(i) ? "; " + parts[i] : "; { " + parts[i] + "; } || blit_rc=1";
        cmd += "; (exit $blit_rc)";
    }
    // (Until it fails: the run again, at most u.repeat times, the run it is
    // on written down for when it ends.)
    if (u.repeat > 1 && !cmd.empty()) {
        const std::string n = std::to_string(u.repeat);
        u.repeat_mark = tmp + "/blit-repeat-" + std::to_string(::getpid());
        u.repeated = u.repeat;
        // (Under rr's chaos mode: each run recorded, a passing one's recording taken away.)
        const std::string rec = u.chaos.empty() ? std::string() : "export BLIT_RR_TRACE=" + here(u.chaos) + "; rm -rf \"$BLIT_RR_TRACE\"; ";
        const std::string kept = u.chaos.empty() ? std::string() : "; echo \"blit: the failing run is recorded in $BLIT_RR_TRACE: Replay an rr recording replays it\"";
        const std::string gone = u.chaos.empty() ? std::string() : "; rm -rf \"$BLIT_RR_TRACE\"";
        cmd = "f=; i=0; while [ $i -lt " + n + " ]; do i=$((i+1)); " + rec + "echo $i > " + here(u.repeat_mark) + "; echo \"blit: run $i of " + n + "\"; { " + cmd +
              "; } || { f=1; echo \"blit: failed on run $i of " + n + "\"" + kept + "; break; }; done; [ -n \"$f\" ] || { echo \"blit: passed " + n + " runs\"" + gone + "; }";
    } else {
        u.repeat_mark.clear();
    }
    if (cmd.empty()) {  // (all of them, and all a task's output's)
        std::vector<size_t> of;
        for (const size_t i : pick)
            if (u.tests[i].runner == TestCase::kOutput) of.push_back(i);
        if (!of.empty()) run_tasks(of);
        return;
    }
    if (trial) cmd = golden_trial_sh(on_host(u.root), on_host(trial->work), workspace_.config().test_golden_files, cmd);
    // (Longer than one argument can be, thousands of a compiler's tests
    // chosen: from a file of its own.)
    if (cmd.size() > 100'000) {
        const std::string script = tmp + "/blit-run-" + std::to_string(::getpid()) + ".sh";
        std::string err;
        if (!fs_write(script, cmd + "\n", &err)) return status_.notify("Cannot write " + script + ": " + err, 1);
        cmd = "sh " + here(script);
    }
    // (Once the folder's build, where it has one, has gone well; not for
    // an HDL runner's tests or formal runs alone, which build what they
    // need themselves, where the folder's make is often a simulation.)
    auto go = [this, root = u.root, cmd, trial, title = trial ? std::string("Expected files") : pick.size() == 1 ? u.tests[pick[0]].name : std::string("Tests")] {
        TestUi& v = *testui_;
        v.term = terms_.term_run(root, cmd, title);
        if (!v.term) return v.each.reset(), status_.notify("The tests were not run: no terminal could be opened", 1);
        v.running = true;
        v.trial = trial;
        v.stopping = false;
        ++gen_;
        status_.redraw();
    };
    if (std::ranges::all_of(pick, [&](size_t i) { return u.tests[i].runner == TestCase::kHdl || u.tests[i].runner == TestCase::kFormal || u.tests[i].runner == TestCase::kSuite; })) return go();  // (Vitest and Jest compile what they run)
    // (Nor pytest's in an HDL design's folder: cocotb's runner under pytest
    // builds its simulation itself, and the folder's make is the FPGA's
    // bitstream, which a test then waited minutes for and failed before.)
    auto cocotb = [&](size_t i) {  // (a pytest file that runs cocotb: here or on another machine)
        const TestCase& c = u.tests[i];
        if (c.runner != TestCase::kPytest || c.group.empty()) return false;
        std::string text;
        return fs_read(c.group.starts_with("/") || is_remote(c.group) ? c.group : u.root + "/" + c.group, &text, 1u << 20) && text.find("cocotb") != std::string::npos;
    };
    if (std::ranges::all_of(pick, [&](size_t i) { return u.tests[i].runner == TestCase::kHdl || (u.tests[i].runner == TestCase::kPytest && (build_.lab_hdl() || cocotb(i))); })) return go();
    build_.build_first("the tests", std::move(go));
}

// What a change touches, worked out on a worker: git's list `out` of what
// changed (each name ended by a NUL, so that none is quoted; the new files
// after an empty one) in `root`; `suites`, the files that are
// tests themselves (a compiler's).
struct TestsFeature::Touched {
    std::vector<std::string> changed;
    std::vector<ArchFile> files;  // (the project's: those changed, and those that include or import them)
};
TestsFeature::Touched TestsFeature::touched_by(const std::string& root, const std::string& out, const std::set<std::string>& suites) {
    Touched t;
    // (A new file counts when it is a source file of the project's, not a
    // cache a run left: __pycache__, .pytest_cache.)
    std::vector<ArchFile> files = arch_files(root);
    bool fresh = false;
    for (size_t at = 0; at < out.size();) {
        const size_t end = std::min(out.find('\0', at), out.size());
        std::string f = out.substr(at, end - at);
        at = end + 1;
        fresh = fresh || f.empty();
        if (f.empty() || std::ranges::find(t.changed, f) != t.changed.end()) continue;
        if (fresh && !suites.contains(root + "/" + f) && !test_adapter_for(f) && std::ranges::none_of(files, [&](const ArchFile& a) { return a.path == f; })) continue;
        t.changed.push_back(std::move(f));
    }
    if (t.changed.empty()) return t;
    const std::vector<std::string> touched = files_touched(t.changed, arch_deps(files));
    std::erase_if(files, [&](const ArchFile& f) { return !std::ranges::binary_search(touched, f.path); });
    t.files = std::move(files);
    return t;
}

// The tests the change touches (testpick.hpp): what git says changed (staged,
// not, and new files), the files that include or import it, and the tests
// defined in those.
void TestsFeature::run_touched() {
    const std::string root = workspace_.git_root();
    if (root.empty() || is_remote(root)) return status_.notify("The tests a change touches: a git repository on this machine", 1);
    if (testui_->looking_touched) return;  // (asked again while they are worked out)
    if (tests_unready()) {  // (found first; then they run)
        testui_->pending_touched = true;
        find();
        return status_.notify("Looking for the tests\xE2\x80\xA6");
    }
    tasks_.host_run({}, {"sh", "-c", git_guard_sh(root) + "git diff HEAD --name-only --no-renames -z 2>/dev/null || git diff --name-only -z; printf '\\000'; git ls-files -o --exclude-standard -z"}, root, [this, root](int, const std::string& out, const std::string&) {
        // (The project's files read and what each includes worked out on a
        // worker: in a large one that takes seconds.)
        std::set<std::string> suites;  // (the tests that are files themselves: a compiler's)
        for (const TestCase& t : testui_->tests)
            if (t.adapter && t.adapter->suite) suites.insert(t.source);
        testui_->looking_touched = true;
        tasks_.job([this, root, out, suites = std::move(suites)](std::stop_token) -> std::function<void()> {
            auto t = std::make_shared<Touched>(touched_by(root, out, suites));
            return [this, root, t] {
                testui_->looking_touched = false;
                if (workspace_.git_root() != root) return;  // (another project's in front by now)
                if (tests_unready()) {  // (being found again: then, asked anew)
                    testui_->pending_touched = true;
                    return find();
                }
                run_touching(root, *t);
            };
        });
    });
}

void TestsFeature::run_touching(const std::string& root, const Touched& t) {
    const std::vector<std::string>& changed = t.changed;
    if (changed.empty()) return status_.notify("Nothing has changed since the last commit");
    TestUi& u = *testui_;
    std::vector<size_t> which;
    // (An adapter's: those of the package a changed file is in, the innermost.)
    for (const std::string& f : changed) {
        const std::string full = root + "/" + f;
        for (size_t i = 0; i < u.tests.size(); ++i)
            if (u.tests[i].adapter && u.tests[i].adapter->suite && u.tests[i].source == full) which.push_back(i);
        size_t deepest = 0;
        for (const TestCase& c : u.tests)
            if (c.adapter && !c.home.empty() && full.starts_with(c.home + "/")) deepest = std::max(deepest, c.home.size());
        for (size_t i = 0; deepest && i < u.tests.size(); ++i)
            if (const TestCase& c = u.tests[i]; c.adapter && c.home.size() == deepest && full.starts_with(c.home + "/") && std::ranges::find(which, i) == which.end()) which.push_back(i);
    }
    for (const ArchFile& f : t.files) {
        const bool py = python_path(f.path);
        std::vector<std::pair<u32, int>> at;
        if (js_file(f.path)) match_js_defs(u.tests, root + "/" + f.path, find_js_tests(f.text), &at);
        else if (py) match_defs(u.tests, u.root, root + "/" + f.path, find_test_defs(f.text, true), &at);
        else if (cpp_path(f.path)) match_cpp_defs(u.tests, u.sources, root + "/" + f.path, f.text, &at);
        for (const auto& [line, i] : at)
            if (i >= 0 && std::ranges::find(which, static_cast<size_t>(i)) == which.end()) which.push_back(static_cast<size_t>(i));
    }
    const std::string n = std::to_string(changed.size()) + (changed.size() == 1 ? " file" : " files") + " changed";
    if (which.empty()) return status_.notify("No test reaches what changed (" + n + ")");
    std::ranges::sort(which);
    status_.notify("Running the " + std::to_string(which.size()) + (which.size() == 1 ? " test" : " tests") + " the change touches (" + n + ")");
    run(which);
}

void TestsFeature::run_failed() {
    TestUi& u = *testui_;
    std::vector<size_t> failed;
    for (size_t i = 0; i < u.tests.size(); ++i)
        if (u.tests[i].result == TestCase::kFailed) failed.push_back(i);
    if (failed.empty()) return status_.notify("No test has failed");
    run(failed);
}

// The expected files the tests no longer agree with (golden files,
// snapshots), to be accepted or not: those a test left its own version
// beside; and, of the tests that failed, those they write when they are run
// told to (each runner's way: goldenfiles.hpp), put back as that run ends.
void TestsFeature::golden_review(const std::vector<size_t>& which) {
    TestUi& u = *testui_;
    if (u.running || u.preparing || u.reading || !golden_->idle()) return status_.notify("Tests are running: ask again once they have ended", 1);
    if (workspace_.build_root().empty()) return status_.notify("Open a folder first: its tests' expected files are looked for in it");
    if (tests_unready()) {
        std::vector<std::string> ids;
        for (const size_t i : which) ids.push_back(u.tests[i].id);
        u.pending_golden = std::move(ids);
        find();
        return status_.notify("Looking for the tests\xE2\x80\xA6");
    }
    std::vector<std::string> failed;
    std::string files;  // (pytest's: the options a conftest.py of theirs adds are listed with them)
    bool pytest = false;
    for (size_t i = 0; i < u.tests.size(); ++i) {
        const TestCase& t = u.tests[i];
        if (t.result != TestCase::kFailed || (!which.empty() && std::ranges::find(which, i) == which.end())) continue;
        if (t.runner == TestCase::kFormal || t.runner == TestCase::kOutput || t.runner == TestCase::kHardware || (t.adapter && t.adapter->suite)) continue;
        failed.push_back(t.id);
        if (t.runner == TestCase::kPytest && files.find(" " + sh_word(t.group)) == std::string::npos && files.size() < 4000) files += " " + sh_word(t.group);
        pytest = pytest || (t.runner == TestCase::kPytest && !u.unittest);  // (unittest has no option for it)
    }
    const std::string exports = project_env_exports(project_env(u.root).vars);
    const std::string help = pytest ? exports + u.pytest() + " --help" + files + " 2>/dev/null" : std::string();
    if (!failed.empty()) status_.notify("Looking for how these tests write their expected files\xE2\x80\xA6");
    golden_->look(u.root, help, !failed.empty(), [this, failed](GoldenTrial t) {
        TestUi& v = *testui_;
        if (v.running || v.root != t.root) return;
        std::vector<size_t> pick;
        bool insta = false;
        v.reviewed.clear();
        for (size_t i = 0; i < v.tests.size(); ++i) {
            const TestCase& c = v.tests[i];
            if (std::ranges::find(failed, c.id) == failed.end()) continue;
            v.reviewed.push_back(c.id);
            const bool rust = c.adapter && std::string_view(c.adapter->extension) == ".rs";  // (insta's snapshots, by its own variables)
            insta = insta || rust;
            if (!t.env.empty() || rust || c.runner == TestCase::kSuite || (c.runner == TestCase::kPytest && !t.pytest.empty()) || (c.runner == TestCase::kFramework && !t.program.empty())) pick.push_back(i);
        }
        if (insta) t.env.insert(t.env.end(), {"INSTA_UPDATE=always", "INSTA_FORCE_PASS=1"});
        if (pick.empty()) {
            if (!t.found.empty()) return golden_->show(std::move(t.found));
            return status_.notify(failed.empty() ? "No test has failed, and none left a file of its own beside an expected one"
                                                 : "How the failed tests write their expected files was not found: say it in blit.opt.test.golden_update (\"UPDATE_GOLDEN=1\", or pytest's option for it)",
                                  failed.empty() ? 0 : 1);
        }
        std::string host, there, in;
        std::string tmp;
        if (split_remote(v.root, &host, &there)) {
            const std::shared_ptr<Remote> r = remote_for(v.root, &in);
            if (!r || r->cache().empty()) return status_.notify("Not connected to " + host + ": the tests were not run", 1);
            tmp = remote_path(host, r->cache());
        } else if (std::string why; (tmp = cache_dir().empty() ? private_tmp(&why) : cache_dir()).empty()) {
            return status_.notify("The tests were not run: no folder for what they write: " + why, 1);
        }
        t.work = tmp + "/golden-" + std::to_string(::getpid()) + "-" + std::to_string(++v.runs);
        run(pick, false, std::make_shared<const GoldenTrial>(std::move(t)));
    });
}

// The run's terminal was closed, or given to another run, before its end:
// the run is over, as if stopped, and what reports it wrote are read. The
// tests that were to follow it, each alone, are not run.
void TestsFeature::closed(u64 doc) {
    TestUi& u = *testui_;
    if (!u.running || hardware_->running() || doc != u.term) return;
    u.stopping = true;
    u.each.reset();
    ended(doc);
}

// The run's terminal has ended: its reports say how each test went. Here
// they are read at once; from another machine, on an errand there (which
// takes them away there too), and taken in when they have come.
void TestsFeature::ended(u64 doc) {
    TestUi& u = *testui_;
    if (!u.running || hardware_->running() || doc != u.term) return;
    u.running = false;
    if (stress_->running()) {
        ++gen_;
        return stress_->ended();
    }
    if (const auto trial = std::exchange(u.trial, nullptr)) {  // (what it wrote is asked about; how its tests went says nothing)
        u.reports.clear();
        u.keep.clear();
        ++gen_;
        return golden_->took(*trial);
    }
    struct Read {
        std::string path;
        u64 most = 0;
        bool remove = true;  // (blit's own, written for the run: taken away once read)
    };
    std::vector<Read> paths;  // (the reports', then the coverage reports', with how large each may be)
    for (const auto& [r, of] : u.reports) paths.push_back({r, 512u << 20, std::ranges::find(u.keep, r) == u.keep.end()});
    for (const TestUi::CovReport& r : u.cov_reports) paths.push_back({r.path, 256u << 20});
    for (const TestUi::CovReport& r : u.cov_reports)  // (beside gcov's: which gcov it was, if LLVM's, which cannot be read)
        if (r.kind == CoverageKind::kGcovJson) paths.push_back({r.path + ".llvm", 4096});
    if (!u.fixture_file.empty()) paths.push_back({u.fixture_file, 64u << 20});
    if (!u.hypo_file.empty()) paths.push_back({u.hypo_file, 256u << 20, false});  // (last: Hypothesis's, kept)
    // (A program that says how to replay its failing cases once, as it ends:
    // its output has that, not its report.)
    if (const Doc* const d = docs_.find_doc(doc); d && d->term && std::ranges::any_of(u.tests, [](const TestCase& t) { return t.runner == TestCase::kFramework; })) {
        TermLines said;
        TermTabs::lines(*d->term, &said);
        u.run_lines = prop_run_lines(said.text);
    }
    // (Read and parsed on a worker, a coverage report of hundreds of MB
    // with them: the window waits for none of it. What is parsed there is
    // taken in by test_take_run, on the main thread.)
    std::vector<std::pair<CoverageKind, std::string>> covs;  // (each coverage report's kind, and its folder as the machine has it)
    for (const TestUi::CovReport& r : u.cov_reports) covs.emplace_back(r.kind, on_host(r.dir));
    const size_t nreports = u.reports.size();
    std::vector<bool> own;  // (which of them are a language's own runner's, in its own form)
    std::vector<const TestAdapter*> readers;  // (each report's: an adapter's, else JUnit's)
    for (const auto& [r, of] : u.reports) {
        own.push_back(of.starts_with("suite\n"));
        const auto t = std::ranges::find_if(u.tests, [&](const TestCase& c) { return c.adapter && report_is(c, of); });
        readers.push_back(t == u.tests.end() ? nullptr : t->adapter);
    }
    // (A formal run's files are read there too: which, its tool's reader knows once it has read the first.)
    auto parse = [covs, nreports, own, readers, formal = u.formal, observed = !u.hypo_file.empty(), since = u.hypo_since - 0.01](std::vector<std::string>& texts) {
        auto parsed = std::make_shared<TestUi::Parsed>();
        for (size_t i = 0; i < nreports && i < texts.size(); ++i) {
            parsed->suites.emplace_back();
            if (own[i]) parse_js_report(texts[i], &parsed->suites.back());
            parsed->junit.push_back(own[i] ? std::vector<TestOutcome>{} : readers[i] ? readers[i]->report(texts[i]) : parse_junit(texts[i]));
        }
        for (size_t i = 0; i < covs.size() && nreports + i < texts.size(); ++i) {
            const auto& [kind, dir] = covs[i];
            parsed->coverage.push_back(parse_coverage(kind, texts[nreports + i], dir));
        }
        if (observed && !texts.empty()) {  // (the last)
            parsed->hypo = parse_hypothesis_observed(texts.back(), since);
            texts.pop_back();
        }
        for (const TestUi::FormalRun& f : formal)
            parsed->formal.push_back(f.tool->outcome(f.workdir, [](const std::string& path, u64 most) {
                std::string text;
                if (!fs_read(path, &text, most)) text.clear();
                return text;
            }));
        return parsed;
    };
    ++u.reading;
    if (!is_remote(u.root)) {
        tasks_.job([this, paths, parse, run = u.runs](std::stop_token) -> std::function<void()> {
            std::vector<std::string> texts(paths.size());
            for (size_t i = 0; i < paths.size(); ++i) {
                fs_read(paths[i].path, &texts[i], paths[i].most);
                std::error_code ec;
                if (paths[i].remove) std::filesystem::remove(paths[i].path, ec);
            }
            std::shared_ptr<TestUi::Parsed> parsed = parse(texts);
            return [this, texts = std::move(texts), parsed, run]() mutable {
                --testui_->reading;
                if (testui_->runs != run) return;  // (not if another run has started since)
                testui_->parsed = parsed;
                take(std::move(texts));
            };
        });
        return;
    }
    tasks_.remote_errand([this, paths, parse, root = u.root, run = u.runs](std::stop_token stop) -> std::function<void()> {
        std::vector<std::string> texts(paths.size());
        std::string why, gone = "rm -f", out;
        bool any = false;
        for (size_t i = 0; i < paths.size(); ++i) {
            if (!fs_read_whole(paths[i].path, &texts[i], &why, paths[i].most, stop)) texts[i].clear();
            if (paths[i].remove) gone += " " + sh_word(on_host(paths[i].path)), any = true;
        }
        if (any) fs_run(root, gone, &out);
        std::shared_ptr<TestUi::Parsed> parsed = parse(texts);
        return [this, texts = std::move(texts), parsed, run] mutable {
            --testui_->reading;
            if (testui_->runs != run) return;  // (not if another run has started since)
            testui_->parsed = parsed;
            take(std::move(texts));
        };
    });
}

// The reports' text (as test_ended read them, in its order) taken in;
// Hypothesis's observations (read last), and the next test run alone.
void TestsFeature::take(std::vector<std::string> texts) {
    TestUi& u = *testui_;
    std::vector<HypoStats> observed;
    if (u.parsed) observed = std::move(u.parsed->hypo);
    u.hypo_file.clear();
    std::string fixtures;
    const bool fixed = !u.fixture_file.empty() && !texts.empty();
    if (fixed) fixtures = std::move(texts.back()), texts.pop_back();
    u.fixture_file.clear();
    const bool told = std::ranges::any_of(texts, [](const std::string& t) { return !t.empty(); });
    const auto replay = std::exchange(u.replay, nullptr);
    const std::optional<TestCase> was = std::exchange(u.replay_was, std::nullopt);
    take_run(std::move(texts));
    if (!observed.empty()) take_hypothesis(std::move(observed));
    if (!replay) props_->took(u.root, u.tests, u.run_lines);
    else if (const auto t = std::ranges::find(u.tests, replay->id, &TestCase::id); t != u.tests.end() && was) props_->replayed(*replay, *t, *was, told);
    if (fixed || told) props_->fixtures_took(u.root, fixtures, u.tests);
    if (u.each && u.stopping) {  // (the one stopped is not done, nor the rest: nothing is worked out from those before it)
        status_.notify("Stopped after " + std::to_string(u.each->ran.size()) + " of " + std::to_string(u.each->total) + " tests run alone");
        u.each.reset();
    }
    keep_results();
    each_next();
}

void TestsFeature::take_run(std::vector<std::string> texts) {
    TestUi& u = *testui_;
    std::string host, there;
    const bool remote = split_remote(u.root, &host, &there);
    u32 passed = 0, failed = 0;
    std::string uncollected;  // (the first module pytest could not collect, and why: the run stopped there)
    u32 more = 0;
    size_t k = 0;
    texts.resize(u.reports.size() + u.cov_reports.size() + std::ranges::count(u.cov_reports, CoverageKind::kGcovJson, &TestUi::CovReport::kind));
    const std::shared_ptr<TestUi::Parsed> parsed = std::exchange(u.parsed, nullptr);
    OutcomeNames by_name(u.tests);
    std::vector<BuildProblem> js_problems;
    std::string no_report;  // (a runner that wrote none: it stopped before its tests)
    bool any_suites = false;
    std::vector<size_t> found;
    std::vector<size_t> checked;  // (tests that are files of checks, failed)
    bool any_checks = false;      // (a report was such a suite's)
    bool others = u.reports.empty() || !u.formal.empty() || !u.cov_reports.empty();  // (the run had more than those)
    bool unlisted = false;  // (a test written since they were listed, an adapter's: listed again after)
    for (size_t ri = 0; ri < u.reports.size(); ++ri) {
        const std::string& of = u.reports[ri].second;
        const std::string& xml = texts[k++];
        if (of.starts_with("suite\n")) {
            any_suites = true;
            if (xml.empty()) no_report = of.substr(of.rfind('\n') + 1);
            std::vector<JsOutcome> outcomes;
            if (parsed && ri < parsed->suites.size()) outcomes = std::move(parsed->suites[ri]);
            else parse_js_report(xml, &outcomes);
            take_suites(of, outcomes, &js_problems, &passed, &failed);
            continue;
        }
        const auto listed_one = std::ranges::find_if(u.tests, [&](const TestCase& t) { return t.adapter && report_is(t, of); });
        const SuiteKind* const suite = listed_one == u.tests.end() ? nullptr : listed_one->adapter->suite;
        others = others || !suite;
        any_checks = any_checks || suite;
        if (suite && xml.empty()) no_report = listed_one->cwd;
        std::unordered_set<size_t> told;  // (a suite's: those the report has)
        std::unordered_set<size_t> begun;  // (a runner's: those it has one outcome of already, of a test with parameters)
        for (const TestOutcome& o : parsed && ri < parsed->junit.size() ? parsed->junit[ri] : parse_junit(xml)) {
            bool known = false;
            by_name.of(o, &found);
            if (std::ranges::any_of(found, [&](size_t ti) { return u.tests[ti].adapter && report_is(u.tests[ti], of); })) {
                std::erase_if(found, [&](size_t ti) { return !report_is(u.tests[ti], of); });
                const int one = adapter_test(u.tests, found, o.name, o.classname, suite ? std::vector<std::string>{} : u.last_run);
                found.clear();
                if (one >= 0) found.push_back(static_cast<size_t>(one));
            }
            // (A suite's that is not listed, a whole script of its that failed: one more, beside its own.)
            if (suite && found.empty() && o.result == TestCase::kFailed) {
                std::vector<TestCase> its;
                for (const TestCase& t : u.tests)
                    if (t.adapter && report_is(t, of)) its.push_back(t);
                TestCase add;
                if (suite->unlisted(its, o.classname, &add)) {
                    add.result = TestCase::kNotRun, add.message.clear(), add.failure_output.clear();
                    if (remote && add.source.starts_with('/')) add.source = remote_path(host, add.source);
                    found.push_back(u.tests.size());
                    by_name.add(add, u.tests.size());
                    u.tests.push_back(std::move(add));
                }
            }
            if (!suite) best_first(u.tests, o, &found);
            for (const size_t ti : found)
                if (TestCase& t = u.tests[ti]; report_is(t, of) && (t.adapter || outcome_is(o, t))) {  // (two build folders have tests of the same name)
                    // (Failed with one of its values: failed; with none, passed.)
                    double before = 0;
                    if (t.runner == TestCase::kHdl && !t.adapter && !begun.insert(ti).second) {
                        before = t.seconds;
                        if (t.result == TestCase::kFailed || o.result != TestCase::kFailed) {
                            if (t.result == TestCase::kSkipped && o.result == TestCase::kPassed) t.result = o.result, ++passed;
                            t.seconds += o.seconds;
                            known = true;
                            break;
                        }
                        passed -= t.result == TestCase::kPassed;
                    }
                    // (Failed, then passed with nothing saved since: flaky.)
                    if (o.result == TestCase::kFailed) u.failed_at[t.id] = u.saves;
                    else if (const auto f = u.failed_at.find(t.id); o.result == TestCase::kPassed && f != u.failed_at.end() && f->second == u.saves) t.flaky = true;
                    t.result = o.result;
                    t.message = o.message;
                    t.failure_output = o.failure_output;
                    t.failure_text = o.failure_text;
                    t.seconds = before + o.seconds;
                    passed += o.result == TestCase::kPassed;
                    failed += o.result == TestCase::kFailed;
                    known = true;
                    if (suite) {
                        told.insert(ti);
                        checks_->forget(t);
                        t.fail_path.clear(), t.fail_line = 0;
                        if (o.result == TestCase::kFailed) checked.push_back(ti);
                    }
                    break;
                }
            if (suite) continue;
            unlisted = unlisted || (!known && ri < u.reports.size() && std::ranges::any_of(u.tests, [&](const TestCase& t) { return t.adapter && report_is(t, of); }));
            if (known || !of.empty() || !o.classname.empty() || o.result != TestCase::kFailed) continue;
            if (!uncollected.empty()) {
                ++more;
                continue;
            }
            std::string file = o.name;  // ("tests.test_a": tests/test_a.py)
            std::ranges::replace(file, '.', '/');
            uncollected = std::string(u.unittest ? "unittest could not import " : "pytest could not collect ") + file + ".py" + (o.message.empty() ? std::string() : ": " + o.message);
        }
        // (A suite's asked for and not said a word of: its script runs none
        // of them in this build, another target's.)
        if (suite && !xml.empty() && !u.stopping) {
            const std::unordered_set<std::string> asked(u.last_run.begin(), u.last_run.end());
            for (size_t i = 0; i < u.tests.size(); ++i) {
                TestCase& t = u.tests[i];
                if (!t.adapter || told.contains(i) || !report_is(t, of) || (!asked.empty() && !asked.contains(t.id))) continue;
                t.result = TestCase::kSkipped;
                t.message = "not run in this build";
                t.failure_output.clear();
                checks_->forget(t);
            }
        }
    }
    u.reports.clear();
    u.keep.clear();
    if (unlisted) find();
    if (any_checks) suites_took(checked, !others);
    if (any_suites) {
        build_.forget_problems(u.suite_problems);
        if (!js_problems.empty()) panels_.problems(&u.suite_problems, "Tests", std::move(js_problems));
    }
    if (!no_report.empty() && !u.stopping) uncollected = no_report + " stopped before its tests ran: its output says why";
    if (more) uncollected += " (and " + std::to_string(more) + " more)";
    // Formal runs: how each task went, its failed properties problems, its counterexample kept for its waves.
    if (!u.formal.empty()) {
        std::vector<BuildProblem> problems;
        for (size_t i = 0; i < u.formal.size(); ++i) {
            const SbyOutcome o = parsed && i < parsed->formal.size() ? parsed->formal[i] : SbyOutcome{};
            const std::string program(u.formal[i].tool->program);
            const auto t = std::ranges::find_if(u.tests, [&](const TestCase& c) { return c.runner == TestCase::kFormal && c.id == u.formal[i].id; });
            if (t == u.tests.end()) continue;
            t->result = o.status.empty() ? TestCase::kFailed : o.result;
            t->message = o.status.empty() ? program + " wrote no status (installed? its output says)" : o.message;
            t->seconds = 0;
            passed += t->result == TestCase::kPassed;
            failed += t->result == TestCase::kFailed;
            const std::string& work = u.formal[i].workdir;
            const std::string leaf = work.substr(work.rfind('/') + 1);
            // (The log's: from where the tool ran, or from the task's folder.)
            auto trace = [&](const std::string& tr) { return tr.starts_with('/') ? tr : tr.starts_with(leaf + "/") ? t->dir + "/" + tr : work + "/" + tr; };
            if (!o.traces.empty()) t->waves = trace(o.traces.front());
            if (o.trace_names.size() > 1)
                for (size_t n = 0; n < o.traces.size() && n < o.trace_names.size(); ++n) u.traces[t->id].emplace_back(o.trace_names[n], trace(o.traces[n]));
            bool named = false;
            for (const SbyProperty& p : o.failed) {
                if (p.cover) continue;
                BuildProblem b;
                // (Where the file is: as [files] names it, else beside the tool's file.)
                b.path = p.file.starts_with('/') ? p.file : t->dir + "/" + p.file;
                for (const std::string& f : t->command)
                    if (f == p.file || f.ends_with("/" + p.file)) b.path = f.starts_with('/') ? f : t->dir + "/" + f;
                if (remote && b.path.starts_with('/')) b.path = remote_path(host, b.path);
                {  // ("formal/../rtl/counter.sv": rtl/counter.sv)
                    std::string h, th;
                    if (split_remote(b.path, &h, &th)) b.path = remote_path(h, std::filesystem::path(th).lexically_normal().string());
                    else b.path = std::filesystem::path(b.path).lexically_normal().string();
                }
                b.line = std::max(1u, p.line);
                b.col = p.col;
                if (!named && p.said.empty() && !t->waves.empty()) hdl_tools_.counterexample(t->waves, b.path, b.line), named = true;  // (the counterexample's property: "Explain the failed assertion")
                b.message = !p.said.empty() ? p.said + " (" + t->group + ")" : "Assertion failed" + (p.name.empty() || p.name.starts_with('$') ? std::string() : ": " + p.name) + (p.step >= 0 ? " in step " + std::to_string(p.step) : "") + " (" + t->group + " " + t->name + ")";
                b.code = program;
                problems.push_back(std::move(b));
            }
        }
        u.formal.clear();
        if (!problems.empty()) {
            panels_.problems(&u.formal_problems, "Formal", std::move(problems));
        }
    }
    // What a run with coverage ran.
    if (!u.cov_reports.empty()) {
        u.coverage.clear();
        u.cov_files.clear();
        size_t hit = 0, all = 0;
        std::string llvm;  // (a gcov that is LLVM's, which cannot be read: its version)
        const bool python = std::ranges::all_of(u.cov_reports, &TestUi::CovReport::python);  // (coverage.py's alone: what to ask of the Python)
        const bool cobertura = std::ranges::all_of(u.cov_reports, [](const TestUi::CovReport& r) { return r.kind == CoverageKind::kCobertura; });  // (a runner's alone: MATLAB's)
        for (size_t ci = 0; ci < u.cov_reports.size(); ++ci) {
            const TestUi::CovReport& r = u.cov_reports[ci];
            const std::string& text = texts[k++];
            if (!text.empty())
                for (auto& [whole, c] : parsed && ci < parsed->coverage.size() ? std::move(parsed->coverage[ci]) : parse_coverage(r.kind, text, on_host(r.dir))) {
                    std::string path = remote && whole.starts_with('/') ? remote_path(host, whole) : whole;  // (another machine's: its paths there)
                    // (MATLAB's: its source as the system resolves it, a Mac's /tmp as /private/tmp; and
                    // its test files too, which it counts as code none of whose lines ran.)
                    if (r.kind == CoverageKind::kCobertura) {
                        if (!path.starts_with(u.root + "/") && path.starts_with("/private" + u.root + "/")) path.erase(0, 8);
                        const std::string base = path.substr(path.rfind('/') + 1);
                        if (base.starts_with("test") || base.ends_with("Test.m") || base.ends_with("_test.m")) continue;
                    }
                    if (!path.starts_with(u.root + "/") || path_inside(path, u.root).find("/_deps/") != std::string_view::npos || path_inside(path, u.root).find("/CMakeFiles/") != std::string_view::npos) continue;  // (the project's own)
                    u.cov_files.push_back(path);
                    merge_coverage(&u.coverage[path], std::move(c));  // (a source built in two folders: what either's tests ran)
                }
        }
        for (const auto& [path, c] : u.coverage) hit += c.hit.size(), all += c.hit.size() + c.missed.size();
        for (const TestUi::CovReport& r : u.cov_reports)
            if (r.kind == CoverageKind::kGcovJson)
                if (const std::string& v = texts[k++]; !v.empty()) llvm = v;
        u.cov_reports.clear();
        std::ranges::sort(u.cov_files);
        u.cov_files.erase(std::ranges::unique(u.cov_files).begin(), u.cov_files.end());
        u.cov_shown = !u.coverage.empty();
        // (A whole run's share of lines is kept at the commit, for "What changed": a few tests' says nothing of the project.)
        if (all && u.last_run.empty() && !u.stopping && !u.replay && uncollected.empty()) {
            const std::string root = feed_root(u.root, workspace_.open_folder());
            const std::string name = "line coverage" + (root == u.root ? std::string() : ": " + std::string(path_inside(u.root, root)));
            tasks_.job_at(remote, [root, m = FeedMetric{name, 100.0 * static_cast<double>(hit) / static_cast<double>(all), "%"}](std::stop_token) -> std::function<void()> {
                feed_keep_metrics(root, {m});
                return {};
            });
        }
        while (!llvm.empty() && (llvm.back() == '\n' || llvm.back() == ' ')) llvm.pop_back();
        status_.notify(!uncollected.empty()                    ? uncollected
               : u.coverage.empty() && !llvm.empty() ? "No coverage could be read: the gcov here is LLVM's (" + llvm + "), which cannot write the JSON blit reads; GCC's gcov can"
               : u.coverage.empty() && cobertura ? std::string("No coverage was recorded (matlab.unittest's CodeCoveragePlugin wrote none: the tests' code in the folder, or the one above tests/?)")
               : u.coverage.empty() && any_suites ? std::string("No coverage was recorded (Vitest needs @vitest/coverage-v8, of its own version: npm install -D @vitest/coverage-v8)")
               : u.coverage.empty() ? std::string(python ? "No coverage was recorded (coverage.py installed for " + python_.python_named(u.python, u.root) + "?)"
                                                 : "No coverage was recorded (built with --coverage, or Clang's -fprofile-instr-generate -fcoverage-mapping?)")
                                    : "Coverage: " + std::to_string(static_cast<int>(100.0 * static_cast<double>(hit) / static_cast<double>(std::max<size_t>(all, 1)) + 0.5)) + "% of the lines in " + std::to_string(u.cov_files.size()) + " files");
        ++gen_;
        status_.redraw();
        return;
    }
    // A run until it fails: which run it ended on (the loop's mark). One
    // that failed after passing the runs before it is flaky.
    std::string repeat_said;
    if (!u.repeat_mark.empty()) {
        std::string n;
        u32 runs = 0;
        if (!remote && fs_read(u.repeat_mark, &n, 64)) runs = static_cast<u32>(std::atoi(n.c_str()));
        std::error_code ec;
        if (!remote) std::filesystem::remove(u.repeat_mark, ec);
        u.repeat_mark.clear();
        std::string names;
        for (TestCase& t : u.tests)
            if (t.result == TestCase::kFailed && (u.last_run.empty() || std::ranges::find(u.last_run, t.id) != u.last_run.end())) {
                if (runs > 1) t.flaky = true;
                names += (names.empty() ? "" : ", ") + t.name;
            }
        const std::string of = std::to_string(u.repeated);
        repeat_said = !names.empty() ? names + " failed" + (runs ? " on run " + std::to_string(runs) + " of " + of + (runs > 1 ? " (flaky: it passed the runs before)" : "") : std::string())
                                     : "Passed " + of + " runs";
    }
    // (One that failed over an expected file: where those are looked over.)
    const bool expected = failed && std::ranges::any_of(u.tests, [](const TestCase& t) {
        if (t.result != TestCase::kFailed || t.adapter) return false;
        std::string text = t.message + "\n" + t.failure_output.substr(0, 64u << 10);
        for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return text.find("snapshot") != std::string::npos || text.find("golden") != std::string::npos || text.find(".approved.") != std::string::npos;
    });
    const std::string golden = expected ? ". e in the Tests tab reviews the expected files" : "";
    if (!uncollected.empty()) status_.notify(uncollected);
    else if (!repeat_said.empty()) status_.notify(repeat_said);
    else if (passed + failed) status_.notify(failed ? std::to_string(failed) + " failed, " + std::to_string(passed) + " passed" + golden : "All " + std::to_string(passed) + " passed");
    ++gen_;
    status_.redraw();
}

// A report of Vitest's or Jest's taken in: each outcome to its test; one of
// a table of cases (test.each) that is one test here is failed if any case
// failed; one whose name is known only as it runs is added to the list.
// Where each failed, a problem.
void TestsFeature::take_suites(const std::string& of, const std::vector<JsOutcome>& outcomes, std::vector<BuildProblem>* problems, u32* passed, u32* failed) {
    TestUi& u = *testui_;
    std::string host, there;
    const bool remote = split_remote(u.root, &host, &there);
    std::unordered_map<std::string, std::vector<size_t>> by_file;  // (as the report names it)
    for (size_t i = 0; i < u.tests.size(); ++i)
        if (report_is(u.tests[i], of)) by_file[u.tests[i].cwd + "/" + u.tests[i].file].push_back(i);
    std::set<size_t> seen;
    auto take = [&](size_t i, const JsOutcome& o) {
        TestCase& t = u.tests[i];
        const bool first = seen.insert(i).second;
        // (Of a table's cases: a failed one says how the test went, then a passed one.)
        auto rank = [](TestCase::Result r) { return r == TestCase::kFailed ? 2 : r == TestCase::kPassed ? 1 : 0; };
        t.seconds = (first ? 0 : t.seconds) + o.seconds;
        if (!first && rank(o.result) <= rank(t.result)) return;
        if (o.result == TestCase::kFailed) u.failed_at[t.id] = u.saves;
        else if (const auto f = u.failed_at.find(t.id); o.result == TestCase::kPassed && f != u.failed_at.end() && f->second == u.saves) t.flaky = true;
        t.result = o.result;
        t.message = o.message;
        t.failure_text = t.failure_output = o.text;
        t.fail_path.clear();
        if (o.result == TestCase::kFailed) {
            std::string path = o.fail_path;
            if (path.starts_with(t.cwd + "/")) path = t.dir + path.substr(t.cwd.size());
            else if (remote) path = remote_path(host, path);
            t.fail_path = path;
            t.fail_line = o.fail_line;
        }
    };
    const std::set<std::string> asked(u.last_run.begin(), u.last_run.end());
    for (const JsOutcome& o : outcomes) {
        const auto at = by_file.find(o.file);
        if (o.names.empty()) {  // (the file itself: every test of it that was asked for)
            if (at != by_file.end())
                for (const size_t i : at->second)
                    if (asked.empty() || asked.contains(u.tests[i].id)) take(i, o);
        } else {
            size_t is = ~size_t{0};
            if (at != by_file.end())
                for (const size_t i : at->second)
                    if (js_names_fit(u.tests[i].names, o.names) && (is == ~size_t{0} || u.tests[i].names == o.names)) is = i;
            if (o.result == TestCase::kSkipped && !asked.empty() && (is == ~size_t{0} || !asked.contains(u.tests[is].id))) continue;  // (one the names left out)
            if (is == ~size_t{0}) {
                if (at == by_file.end()) continue;
                const TestCase like = u.tests[at->second.front()];
                TestCase t;
                t.runner = like.runner, t.framework = like.framework, t.dir = like.dir, t.cwd = like.cwd, t.file = like.file, t.group = like.group;
                t.names = o.names;
                t.name = o.names.back();
                t.id = t.group + "::" + js_shown(o.names);
                // (After its file's others: the tab lists a file's tests in a row.)
                const size_t to = at->second.back() + 1;
                u.tests.insert(u.tests.begin() + static_cast<std::ptrdiff_t>(to), std::move(t));
                for (auto& [f, list] : by_file)
                    for (size_t& i : list) i += i >= to;
                std::set<size_t> moved;
                for (const size_t i : seen) moved.insert(i + (i >= to));
                seen = std::move(moved);
                at->second.push_back(to);
                is = to;
                ++gen_;
            }
            take(is, o);
        }
        *passed += o.result == TestCase::kPassed;
        *failed += o.result == TestCase::kFailed;
        if (o.result != TestCase::kFailed || o.fail_line == 0) continue;
        BuildProblem b;
        b.path = o.fail_path;
        if (at != by_file.end())
            if (const TestCase& t = u.tests[at->second.front()]; b.path.starts_with(t.cwd + "/")) b.path = t.dir + b.path.substr(t.cwd.size());
        if (remote && !is_remote(b.path)) b.path = remote_path(host, b.path);
        b.line = o.fail_line;
        b.col = o.fail_col;
        b.message = o.names.empty() ? "The test file failed" + (o.message.empty() ? std::string() : ": " + o.message) : test_problem(o.message, js_shown(o.names));
        b.code = of.substr(of.rfind('\n') + 1);
        problems->push_back(std::move(b));
    }
}

// "Run the test until it fails": the test at the cursor (or the one
// chosen in the Tests tab) run again and again, test.max_runs times at most
// (or `times`), until a run fails; the run it failed on said, and it is
// marked flaky if it passed the runs before.
// The test meant: the one chosen, from the Tests tab's keys (in_tab); from a
// command the one at the cursor, else that.
std::vector<size_t> TestsFeature::meant(bool in_tab) {
    const TestUi& u = *testui_;
    std::vector<size_t> which = in_tab ? std::vector<size_t>{} : at_cursor();
    if (which.empty() && u.sel < u.rows.size()) which = row_tests(u.sel);
    return which;
}

void TestsFeature::until_fails(size_t times, bool in_tab) {
    TestUi& u = *testui_;
    if (tests_unready()) {
        find();
        return status_.notify("Looking for the tests\xE2\x80\xA6 (ask again once they are found)");
    }
    const std::vector<size_t> which = meant(in_tab);
    if (which.empty()) return status_.notify("No test here (the cursor on one, or one chosen in the Tests tab)");
    u.repeat = static_cast<u32>(times ? times : static_cast<size_t>(workspace_.config().test_repeat));
    run(which);
    u.repeat = 0;
}

// "Stress the test": the same test, many times at once (appteststress.cpp
// asks how many, and runs them).
void TestsFeature::stress(bool in_tab) {
    TestUi& u = *testui_;
    if (tests_unready()) {
        find();
        return status_.notify("Looking for the tests\xE2\x80\xA6 (ask again once they are found)");
    }
    const std::vector<size_t> which = meant(in_tab);
    if (which.empty()) return status_.notify("No test here (the cursor on one, or one chosen in the Tests tab)");
    StressOf of;
    for (const size_t i : which) of.tests.push_back(u.tests[i]);
    of.root = u.root;
    of.pytest = u.pytest();
    const TestCase& t = of.tests[0];
    of.framework = t.framework;
    // (CTest's fixtures: set up once before all of them, cleared up after.)
    const auto needs = [&](const TestCase& c, std::string_view what) {
        std::vector<std::string> out;
        for (const auto& [prop, values] : c.ctest_shared)
            if (prop == what) out = values;
        return out;
    };
    const auto fixtures = [&](std::string_view what) {
        const std::vector<std::string> wanted = needs(t, "FIXTURES_REQUIRED");
        std::string names;
        for (const TestCase& c : u.tests)
            if (c.runner == TestCase::kCTest && c.dir == t.dir && std::ranges::any_of(needs(c, what), [&](const std::string& f) { return std::ranges::find(wanted, f) != wanted.end(); }))
                names += (names.empty() ? "" : "|") + exactly(c.id);
        return names.empty() ? names : "ctest --test-dir " + sh_word(on_host(t.dir)) + " --output-on-failure -R " + sh_word("^(" + names + ")$");
    };
    if (t.runner == TestCase::kCTest) of.before = fixtures("FIXTURES_SETUP"), of.after = fixtures("FIXTURES_CLEANUP");
    stress_->ask(std::move(of));
}

StressHooks TestsFeature::stress_hooks() {
    // (The test as it is listed now: they may have been found again since.)
    const auto listed = [this](const TestCase& t) {
        const std::vector<TestCase>& all = testui_->tests;
        const auto at = std::ranges::find_if(all, [&](const TestCase& c) { return c.runner == t.runner && c.dir == t.dir && c.id == t.id; });
        return at == all.end() ? SIZE_MAX : static_cast<size_t>(at - all.begin());
    };
    StressHooks h;
    h.may_run = [this] {
        const TestUi& u = *testui_;
        if (!u.running && !u.reading && !u.preparing) return true;
        status_.notify("Tests are running: s in the Tests tab stops them", 1);
        return false;
    };
    h.began = [this](u64 term) {
        TestUi& u = *testui_;
        u.term = term;
        u.running = true;
        u.stopping = false;
        ++gen_;
        status_.redraw();
    };
    h.stop = [this] {
        TestUi& u = *testui_;
        terms_.term_stop(u.term, u.stopping);
        u.stopping = true;
    };
    h.took = [this, listed](const StressOf& of, const StressState& s) {
        TestUi& u = *testui_;
        for (const TestCase& one : of.tests) {
            const size_t i = listed(one);
            if (i == SIZE_MAX || !s.count.ended) continue;
            TestCase& t = u.tests[i];
            // (Of a parametrised test's cases: those the failures name.)
            const auto f = std::ranges::find_if(s.failures, [&](const StressFailure& x) { return of.tests.size() == 1 || x.output.find(t.id) != std::string::npos; });
            t.result = f == s.failures.end() ? TestCase::kPassed : TestCase::kFailed;
            t.message.clear(), t.failure_output.clear(), t.failure_text.clear(), t.fail_path.clear();
            t.fail_line = 0;
            t.seconds = 0;
            if (f == s.failures.end()) continue;
            t.flaky = s.count.failed < s.count.ended;
            t.message = stress_sum(s.count) + ": " + f->message;
            t.failure_output = f->output;
            u.failed_at[t.id] = u.saves;
        }
        keep_results();
        ++gen_;
        status_.redraw();
    };
    h.debug = [this, listed](const TestCase& t, const TestSeed& seed) {
        if (const size_t i = listed(t); i != SIZE_MAX) debug(i, &seed);
        else status_.notify(t.name + " is no longer among the tests");
    };
    h.show = [this, listed](const TestCase& t, const StressFailure& f) {
        const size_t i = listed(t);
        if (i == SIZE_MAX) return status_.notify(t.name + " is no longer among the tests");
        TestCase& c = testui_->tests[i];
        c.result = TestCase::kFailed;
        c.message = "Run " + std::to_string(f.run) + ", seed " + std::to_string(f.seed) + ": " + f.message;
        c.failure_output = f.output;
        failure_show(i);
        ++gen_;
    };
    return h;
}

bool TestsFeature::stress_key(const SDL_KeyboardEvent& k) { return testui_ && stress_->key(k); }

void TestsFeature::stressed(u64 doc, std::vector<BuildScan::TestResult>* results) {
    if (!testui_ || !stress_->running() || doc != testui_->term) return;
    std::erase_if(*results, [&](const BuildScan::TestResult& r) {
        if (r.framework != kStressResult) return false;
        stress_->heard(r.name);
        return true;
    });
}

std::string TestsFeature::stress_dump() {
    dump();
    return stress_->dump();
}

// "Record the test until it fails (rr chaos mode)": as "Run the test until
// it fails", each run recorded by rr with its chaos mode on (threads
// scheduled at random, so that a failure that comes once in a while comes
// sooner), only the failing run's recording kept, in blit's cache, for
// "Replay an rr recording" (newest first) to replay. Linux, a C or C++
// test (a test program's, or CTest's: the test's own process replayed).
void TestsFeature::until_fails_recorded() {
#if defined(__APPLE__)
    return status_.notify("rr records on Linux alone");
#else
    TestUi& u = *testui_;
    if (tests_unready()) {
        find();
        return status_.notify("Looking for the tests\xE2\x80\xA6 (ask again once they are found)");
    }
    std::vector<size_t> which = at_cursor();
    if (which.empty() && u.sel < u.rows.size()) which = row_tests(u.sel);
    if (which.empty()) return status_.notify("No test here (the cursor on one, or one chosen in the Tests tab)");
    for (const size_t i : which)
        if (u.tests[i].runner != TestCase::kFramework && u.tests[i].runner != TestCase::kCTest)
            return status_.notify("rr records a program's own tests or CTest's (C and C++): " + u.tests[i].name + " is not one");
    if (is_remote(u.root)) return status_.notify("rr records here: the tests are on another machine");
    char when[32];
    const std::time_t now = std::time(nullptr);
    std::strftime(when, sizeof when, "%Y%m%d-%H%M%S", std::localtime(&now));
    std::string name = which.size() == 1 ? u.tests[which[0]].name : std::string("tests");
    for (char& c : name)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' && c != '_') c = '_';
    std::string err;
    if (!fs_mkdirs(cache_dir() + "/rr", &err)) return status_.notify("Cannot make " + cache_dir() + "/rr: " + err, 1);
    u.chaos = cache_dir() + "/rr/" + name + "-" + when;
    u.repeat = static_cast<u32>(std::max<i64>(2, workspace_.config().test_repeat));
    run(which);
    u.repeat = 0;
    u.chaos.clear();
#endif
}

// "Show the test's failure": the values the assertion compared, as a diff
// (each a line where both are short: where they differ lit; else a line
// diff, a long list or dict a line an item), above the failure's whole
// text, in a tab of its own.
void TestsFeature::failure_show(size_t i, bool next) {
    TestUi& u = *testui_;
    if (i >= u.tests.size()) return;
    const TestCase& t = u.tests[i];
    if (t.result != TestCase::kFailed) return status_.notify(t.name + " has not failed");
    if (t.adapter && t.adapter->suite) {  // (a file of checks: the one that failed at its line, what was there beside it)
        if (!checks_->of(t).empty()) return checks_->show(t, next);
        if (!t.failure_output.empty() && std::exchange(u.reading_checks, t.id) != t.id)
            return checks_->read({t}, [this, id = t.id, next] {
                TestUi& v = *testui_;
                const auto at = std::ranges::find(v.tests, id, &TestCase::id);
                if (at != v.tests.end() && at->result == TestCase::kFailed) failure_show(static_cast<size_t>(at - v.tests.begin()), next);  // (none read: as it is, below)
                v.reading_checks.clear();
            });
        if (u.running && t.failure_output.empty()) return status_.notify("What " + t.name + " failed on is read once the run has ended (its output has it meanwhile)");
    }
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto put = [&](const std::string& s, u8 st) {
        off.push_back(static_cast<u32>(text.size())), style.push_back(st);
        text += s;
    };
    put(t.group + " \xC2\xB7 " + t.name + " failed" + (t.flaky ? " (flaky)" : "") + "\n", 3);
    if (!t.message.empty()) put(t.message + "\n", 6);
    if (const std::vector<PropCase>* const cases = props_->cases(t)) {
        put(cases->size() == 1 ? "\nThe case that fails\n" : "\nThe cases that fail\n", 4);
        for (const PropCase& c : *cases) put(c.shown + "\n", 0);
    }
    FailureValues fv;
    if (failure_values(t.failure_output + "\n" + t.message, &fv)) {
        put("\n", 0);
        const std::vector<std::string> a = value_lines(fv.left), b = value_lines(fv.right);
        if (a.size() == 1 && b.size() == 1) {
            // (Each on a line under the other, where they differ lit.)
            const std::string& l = a[0];
            const std::string& r = b[0];
            size_t pre = 0, post = 0;
            while (pre < l.size() && pre < r.size() && l[pre] == r[pre]) ++pre;
            while (post + pre < l.size() && post + pre < r.size() && l[l.size() - 1 - post] == r[r.size() - 1 - post]) ++post;
            const size_t w = std::max(fv.left_name.size(), fv.right_name.size()) + 2;
            auto value = [&](const std::string& name, const std::string& v, u8 lit) {
                put(name + ":" + std::string(w - name.size() - 1, ' '), 4);
                put(v.substr(0, pre), 0);
                put(v.substr(pre, v.size() - pre - post), lit);
                put(v.substr(v.size() - post) + "\n", 0);
            };
            value(fv.left_name, l, 6);
            value(fv.right_name, r, 5);
        } else {
            put("- " + fv.left_name + "\n+ " + fv.right_name + "\n", 4);
            for (const auto& [c, line] : line_diff(a, b)) put((c == '=' ? "  " : c == '-' ? "- " : "+ ") + line + "\n", c == '=' ? 0 : c == '-' ? 6 : 5);
        }
    }
    if (!t.failure_output.empty()) {
        put("\nThe failure\n", 4);
        put(t.failure_output + "\n", 0);
    }
    Doc* d = panels_.view_open(&u.failure_doc, "Test failure");
    d->title = "Failure: " + t.name;
    panels_.view_fill(d->id, std::move(text), std::move(off), std::move(style), 0, 0);
    d->style_bits[5] = kInkAdded << kCellInkShift;
    d->style_bits[6] = kInkDiagnostic << kCellInkShift;
    status_.redraw();
}

// A compiler's suite's tests that failed: each one's checks read, and a
// problem made of each (of the first kChecksShown tests: a broken compiler
// fails thousands). FileCheck's own errors, which the run's output gave,
// go, being the same.
void TestsFeature::suites_took(const std::vector<size_t>& failed, bool alone) {
    TestUi& u = *testui_;
    build_.forget_problems(u.check_problems);
    if (failed.empty()) return;
    std::vector<TestCase> read;
    for (size_t k = 0; k < std::min(failed.size(), kChecksShown); ++k) read.push_back(u.tests[failed[k]]);
    checks_->read(read, [this, read, alone, all = read.size() == failed.size(), run = u.runs, term = u.term] {
        TestUi& v = *testui_;
        if (v.runs != run) return;
        std::vector<BuildProblem> problems;
        std::unordered_map<std::string, TestCase*> at;
        for (TestCase& t : v.tests)
            if (t.adapter && t.adapter->suite) at.emplace(t.dir + "\n" + t.id, &t);
        for (const TestCase& t : read) {
            const std::vector<CheckFailure>& of = checks_->of(t);
            const auto now = at.find(t.dir + "\n" + t.id);
            if (of.empty() || now == at.end()) continue;
            now->second->fail_path = of[0].path;
            now->second->fail_line = of[0].line;
            now->second->message = check_line(of[0]) + (of.size() > 1 ? " (+" + std::to_string(of.size() - 1) + " more)" : "");
            for (const CheckFailure& c : of) {
                BuildProblem p;
                p.path = c.path;
                p.line = std::max(1u, c.line);
                p.message = check_line(c);
                p.code = t.cwd;
                problems.push_back(std::move(p));
            }
        }
        if (alone && !problems.empty()) build_.forget_problems(term);
        if (!problems.empty()) panels_.problems(&v.check_problems, all ? std::string("Checks that failed") : "Checks that failed in the first " + std::to_string(kChecksShown) + " tests", std::move(problems));
        keep_results();
        ++gen_;
        status_.redraw();
    });
}

// The command's: the failed test at the cursor, else the one chosen in the
// Tests tab, else the first that failed.
void TestsFeature::failure_chosen() {
    TestUi& u = *testui_;
    if (checks_->page() && docs_.front_id() == checks_->page()) return checks_->show_next();
    for (const size_t i : at_cursor())
        if (u.tests[i].result == TestCase::kFailed) return failure_show(i);
    if (u.sel < u.rows.size() && u.rows[u.sel].test >= 0 && u.tests[static_cast<size_t>(u.rows[u.sel].test)].result == TestCase::kFailed)
        return failure_show(static_cast<size_t>(u.rows[u.sel].test));
    for (size_t i = 0; i < u.tests.size(); ++i)
        if (u.tests[i].result == TestCase::kFailed) return failure_show(i);
    status_.notify("No test has failed");
}

namespace {
// Where a test failed: what its runner said (blit's pytest plugin, a
// runner's report), else the first place in what it printed, read as a
// build's output is, that is a file.
bool failure_place(const TestCase& t, const std::string& root, std::string* path, u32* line) {
    std::string host, there;
    const bool remote = split_remote(root, &host, &there);
    const auto full = [&](const std::string& p) {
        if (is_remote(p)) return p;
        if (!p.starts_with('/')) return root + "/" + p;
        return remote ? remote_path(host, p) : p;
    };
    if (!t.fail_path.empty()) {
        *path = full(t.fail_path), *line = std::max(1u, t.fail_line);
        return true;
    }
    const auto is_file = [](const std::string& p) { return fs_kind(p) == 1; };
    // (A CTest's or a runner's test prints paths from where it ran; pytest's, from the project's folder.)
    std::string in = t.runner == TestCase::kPytest || t.runner == TestCase::kOutput ? root : !t.cwd.empty() && t.cwd.starts_with('/') ? t.cwd : t.dir;
    if (in.empty()) in = root;
    BuildScan scan(full(in), is_file);
    scan.feed((t.failure_output.empty() ? t.failure_text.empty() ? t.message : t.failure_text : t.failure_output) + "\n");
    scan.finish();
    for (const BuildProblem& p : scan.found())
        if (p.line && is_file(full(p.path))) {
            *path = full(p.path), *line = p.line;
            return true;
        }
    return false;
}
}  // namespace

// The command's, and o's in the Tests tab: to where a test failed. The
// failed test at the cursor, else the one chosen in the Tests tab, else
// the first that failed (in the tab, only the one chosen there).
void TestsFeature::failure_line(bool in_tab) {
    TestUi& u = *testui_;
    std::vector<size_t> of;
    const auto failed = [&](size_t i) { return i < u.tests.size() && u.tests[i].result == TestCase::kFailed; };
    if (!in_tab) std::ranges::copy_if(at_cursor(), std::back_inserter(of), failed);
    if (const int chosen = u.sel < u.rows.size() ? u.rows[u.sel].test : -1; chosen >= 0) {
        if (in_tab && !failed(static_cast<size_t>(chosen))) return status_.notify(u.tests[static_cast<size_t>(chosen)].name + " has not failed");
        if (failed(static_cast<size_t>(chosen))) of.push_back(static_cast<size_t>(chosen));
    }
    if (in_tab && of.empty()) return status_.notify("Choose a failed test: o goes to the line it failed at");
    const bool any = !of.empty();
    if (!any)
        for (size_t i = 0; i < u.tests.size(); ++i)
            if (failed(i)) of.push_back(i);
    if (of.empty()) return status_.notify("No test has failed");
    std::string path;
    u32 line = 0;
    if (!any) of.resize(std::min<size_t>(of.size(), 20));  // (each one's output is read)
    for (const size_t i : of)
        if (failure_place(u.tests[i], u.root, &path, &line)) {
            docs_.open_at(path, line - 1, 0);
            if (in_tab) panels_.panel_focus(false);
            return status_.notify(u.tests[i].name + " failed here" + (u.tests[i].message.empty() ? std::string() : ": " + u.tests[i].message.substr(0, u.tests[i].message.find('\n'))));
        }
    status_.notify("What " + u.tests[of.front()].name + " printed names no line: \"Show the test's failure\" has all of it");
}

// For the tests: the failure tab's lines, " | " between them.
std::string TestsFeature::failure_dump() {
    TestUi& u = *testui_;
    tasks_.settle_until([&] { return checks_->idle(); }, 30'000);
    Doc* d = checks_->page() ? docs_.find_doc(checks_->page()) : nullptr;  // (a failed check's, else a failed test's)
    if (!d) d = u.failure_doc ? docs_.find_doc(u.failure_doc) : nullptr;
    if (!d) return "no failure shown";
    std::string text = d->ed.buf.text(0, d->ed.buf.size()), out;
    for (size_t at = 0; at < text.size();) {
        const size_t nl = std::min(text.find('\n', at), text.size());
        out += (out.empty() ? "" : " | ") + text.substr(at, nl - at);
        at = nl + 1;
    }
    return out;
}

namespace {
// The name an output's test is listed by: a file's (a compiler's suite's, named by its path), its own.
std::string_view listed_name(const BuildScan::TestResult& r) { return r.program.ends_with(r.name) ? path_base(r.name) : std::string_view(r.name); }
}  // namespace

// A task's output's results (buildtests.cpp: GoogleTest's, Catch2's,
// doctest's, Unity's, CTest's), as they come: each marks the folder's CTest
// test of its name, or the one the output gave before; one in neither is
// added, under the task's name and its framework.
void TestsFeature::output(const std::string& task, const std::string& key, const std::vector<BuildScan::TestResult>& results) {
    TestUi& u = *testui_;
    // (The tests looked through once for all the results: those of their names.)
    std::unordered_map<std::string_view, std::vector<size_t>> adapted, own;
    for (const BuildScan::TestResult& r : results) {
        if (!r.program.empty()) adapted[listed_name(r)];
        own[r.name];
    }
    std::vector<std::string> dirs;  // (the build folders, as listed)
    for (size_t i = 0; i < u.tests.size(); ++i) {
        const TestCase& t = u.tests[i];
        if (t.adapter) {
            if (const auto at = adapted.find(t.name); at != adapted.end()) at->second.push_back(i);
        }
        if (t.runner != TestCase::kCTest && t.runner != TestCase::kFramework && t.runner != TestCase::kOutput) continue;
        if (t.runner != TestCase::kOutput && std::ranges::find(dirs, t.dir) == dirs.end()) dirs.push_back(t.dir);
        if (const auto at = own.find(t.id); at != own.end()) at->second.push_back(i);
    }
    // Which of the build folders a result is of: the one CTest said, else the
    // one the task's command names; nullopt: not known, "": none of them.
    const std::optional<std::string> by_command = task_dir(key, dirs);
    std::unordered_map<std::string_view, std::optional<std::string>> by_ctest;
    const auto dir_of = [&](const BuildScan::TestResult& r) -> const std::optional<std::string>& {
        if (r.dir.empty()) return by_command;
        const auto [at, first] = by_ctest.try_emplace(r.dir);
        if (!first) return at->second;
        const auto same = std::ranges::find_if(dirs, [&](const std::string& d) { return on_host(d) == r.dir; });
        if (same != dirs.end()) return at->second = *same;
        if (is_remote(u.root) || fs_kind(r.dir) != 2) return at->second = by_command;  // (a container's own path, say)
        std::error_code ec;
        const auto linked = std::ranges::find_if(dirs, [&](const std::string& d) { return std::filesystem::equivalent(d, r.dir, ec); });
        return at->second = linked == dirs.end() ? std::string() : *linked;
    };
    std::vector<std::pair<std::string, std::vector<TestCase>>> added;  // (those in no list, by their group)
    std::unordered_map<std::string, std::pair<size_t, size_t>> added_at;
    const auto take = [](const BuildScan::TestResult& r, TestCase* t) {
        // (CTest's line in the output says only "Failed": the message its
        // report gave, what the test said, is kept.)
        if (!r.message.empty() || r.result != static_cast<int>(TestCase::kFailed)) t->message = r.message;
        t->result = static_cast<TestCase::Result>(r.result);
        t->seconds = 0;
    };
    for (const BuildScan::TestResult& r : results) {
        if (!r.program.empty())
            if (const int i = adapter_test(u.tests, adapted[listed_name(r)], listed_name(r), r.program, {}); i >= 0) {
                mark_live(&u.tests[static_cast<size_t>(i)], r);
                continue;
            }
        const std::string group = task + " (" + r.framework + ")";
        bool marked = false;
        for (const size_t i : own[r.name]) {
            TestCase& t = u.tests[i];
            if (t.runner == TestCase::kOutput ? t.group != group : dir_of(r).value_or(t.dir) != t.dir) continue;
            take(r, &t);
            marked = true;
        }
        if (marked) continue;
        const auto [at, first] = added_at.try_emplace(group + "\n" + r.name);
        if (!first) {
            take(r, &added[at->second.first].second[at->second.second]);
            continue;
        }
        auto g = std::ranges::find(added, group, &std::pair<std::string, std::vector<TestCase>>::first);
        if (g == added.end()) g = added.insert(g, {group, {}});
        TestCase t;
        t.runner = TestCase::kOutput;
        t.id = t.name = r.name;
        t.group = group;
        t.dir = key;
        take(r, &t);
        at->second = {static_cast<size_t>(g - added.begin()), g->second.size()};
        g->second.push_back(std::move(t));
    }
    for (auto& [group, its] : added) {  // (after the others of its group)
        size_t after = u.tests.size();
        for (size_t i = 0; i < u.tests.size(); ++i)
            if (u.tests[i].runner == TestCase::kOutput && u.tests[i].group == group) after = i + 1;
        u.tests.insert(u.tests.begin() + static_cast<std::ptrdiff_t>(after), std::make_move_iterator(its.begin()), std::make_move_iterator(its.end()));
    }
    ++gen_;
    status_.redraw();
}

// The build folder a task's command names, of those the tests are in.
std::optional<std::string> TestsFeature::task_dir(const std::string& key, const std::vector<std::string>& dirs) {
    if (key.empty() || dirs.size() < 2) return std::nullopt;
    for (const BuildTask& t : build_.build_tasks()) {
        if (t.system + "\t" + t.name != key) continue;
        std::vector<std::string> there;
        for (const std::string& d : dirs) there.push_back(on_host(d));
        const std::string in = command_test_dir(t.cmd, on_host(folder_in(testui_->root, t.cwd)), there);
        if (!in.empty()) return dirs[static_cast<size_t>(std::ranges::find(there, in) - there.begin())];
        break;
    }
    return std::nullopt;
}

// A Build tab task the Tests tab lists as an entry of its own (`make
// test`): passed or failed as it ended (stopped: not run).
void TestsFeature::task_ended(const std::string& task, int status, bool stopped) {
    if (!testui_) return;
    const bool next = !testui_->tasks_left.empty() && task == testui_->task_now;
    if (next && (stopped || status < 0)) testui_->tasks_left.clear();
    bool any = false;
    for (TestCase& t : testui_->tests)
        if (t.runner == TestCase::kOutput && t.group == "Build tab" && t.id == task) {
            t.result = stopped || status < 0 ? TestCase::kNotRun : status == 0 ? TestCase::kPassed : TestCase::kFailed;
            any = true;
        }
    keep_results();  // (and what the task's output said of the others)
    if (any) {
        ++gen_;
        status_.redraw();
    }
    if (next && !testui_->tasks_left.empty()) tasks_.main_queue().post([this] { task_next(); });  // (once its end is dealt with)
}

// The next of the test tasks asked for.
void TestsFeature::task_next() {
    TestUi& u = *testui_;
    if (u.tasks_left.empty()) return;
    const std::string key = u.tasks_left.front();
    u.tasks_left.erase(u.tasks_left.begin());
    u.task_now = key.substr(key.find('\t') + 1);
    if (build_.run_task_key(key)) return;
    u.tasks_left.clear();
    status_.notify("The task those tests came from is not there");
}

// The Tests tab's run's pytest tests and an adapter's, each as it ends
// (blit's plugin's word or the runner's own, through the output's scan): marked at once, a failure with where
// in its file it failed.
void TestsFeature::live(u64 doc, const std::vector<BuildScan::TestResult>& results) {
    if (!testui_) return;
    TestUi& u = *testui_;
    if (!u.running || u.trial || doc != u.term) return;
    bool any = false;
    // (The tests looked through once for all the results.)
    std::unordered_map<std::string_view, std::vector<size_t>> adapted, own;
    for (const BuildScan::TestResult& r : results) {
        if (!r.program.empty()) adapted[listed_name(r)];
        else if (r.framework == "pytest") own[r.name];
    }
    for (size_t i = 0; i < u.tests.size(); ++i) {
        const TestCase& t = u.tests[i];
        if (!t.adapter && t.runner != TestCase::kPytest) continue;
        auto& in = t.adapter ? adapted : own;
        if (const auto at = in.find(t.adapter ? t.name : t.id); at != in.end()) at->second.push_back(i);
    }
    for (const BuildScan::TestResult& r : results) {
        if (!r.program.empty()) {
            if (const int i = adapter_test(u.tests, adapted[listed_name(r)], listed_name(r), r.program, u.last_run); i >= 0) mark_live(&u.tests[static_cast<size_t>(i)], r), any = true;
        } else if (const auto at = own.find(r.name); at != own.end() && !at->second.empty()) {
            mark_live(&u.tests[at->second.front()], r);
            any = true;
        }
    }
    if (!any) return;
    ++gen_;
    status_.redraw();
}

// "Test on each save": a file of the tests' folder saved, the last
// run again (where some of it failed, those alone), unless one is going on.
void TestsFeature::on_save_toggle() {
    TestUi& u = *testui_;
    u.on_save = !u.on_save;
    status_.notify(u.on_save ? "The tests run on each save" : "The tests no longer run on each save");
}

void TestsFeature::saved(const std::string& path) {
    if (!testui_) return;
    TestUi& u = *testui_;
    ++u.saves;  // (a failure before it, then a pass: not flaky, the code may have changed)
    hardware_->saved();
    // (A file that makes tests saved here: they are found again.)
    if (const std::string name = path.substr(path.rfind('/') + 1);
        !u.root.empty() && path.starts_with(u.root + "/") && (formal_tool(name) || name.ends_with("_unit_test.sv") || name.ends_with(kHwTestEnds) || (u.tests.empty() && name.starts_with("test_") && name.ends_with(".py")))) {
        if (!u.running) find();
        return;
    }
    // (A JavaScript test file whose tests are no longer those listed: found
    // again; "Test on each save" then runs the last run's.)
    if (js_file(path) && !u.running && !u.looking && u.looked && !u.root.empty() && path.starts_with(u.root + "/")) {
        std::vector<std::vector<std::string>> were, are;
        std::string text;
        for (const TestCase& t : u.tests)
            if (t.runner == TestCase::kSuite && path == t.dir + "/" + t.file) were.push_back(t.names);
        if ((!were.empty() || js_test_file(path)) && fs_read(path, &text, 1u << 20)) {
            for (JsTestDef& d : find_js_tests(text))
                if (!d.suite) are.push_back(std::move(d.match));
            for (const std::vector<std::string>& a : are)
                if (std::ranges::find(were, a) == were.end()) {
                    find();
                    break;
                }
        }
    }
    if (!u.on_save || u.running || u.root.empty() || !path.starts_with(u.root + "/")) return;
    std::vector<size_t> which, failed;
    for (size_t i = 0; i < u.tests.size(); ++i) {
        const bool asked = u.last_run.empty() || std::ranges::find(u.last_run, u.tests[i].id) != u.last_run.end();
        if (!asked || u.tests[i].runner == TestCase::kHardware) continue;  // (a save alone writes to no board)
        if (!u.last_run.empty()) which.push_back(i);
        if (u.tests[i].result == TestCase::kFailed) failed.push_back(i);
    }
    if ((!u.last_run.empty() && which.empty()) || std::ranges::all_of(u.tests, [](const TestCase& t) { return t.runner == TestCase::kHardware; })) return;
    const std::vector<std::string> kept = u.last_run;
    run(!failed.empty() ? failed : which);
    u.last_run = kept;  // (the run that comes after it is the same)
}

// A JUnit report's results (twister's, pio test's --junit-output-path, a
// board's test runner's), each test under the report's name; the report
// remembered, and read again whenever a task's run ends and it has changed.
void TestsFeature::junit_read(const std::string& path, bool say, i64 was) {
    constexpr u64 kMost = 64u << 20;
    if (!is_remote(path)) {
        const i64 when = file_stamp(path);
        std::string xml;
        const bool read = when != was && fs_read(path, &xml, kMost);
        if (when != was) junit_take(path, xml, read, when, say);
        return;
    }
    // (Another machine's: asked there, off this thread.)
    tasks_.remote_errand([this, path, say, was, root = workspace_.build_root()](std::stop_token) -> std::function<void()> {
        const i64 when = fs_stamp(path);
        if (when == was || (!when && !say)) return {};
        std::string xml;
        const bool read = fs_read(path, &xml, kMost);
        return [this, path, say, root, when, read, xml = std::move(xml)] {
            if (workspace_.build_root() == root) junit_take(path, xml, read, when, say);
        };
    });
}

void TestsFeature::junit_take(const std::string& path, const std::string& xml, bool read, i64 when, bool say) {
    TestUi& u = *testui_;
    const std::string leaf(path_base(path));
    if (!read) return say ? status_.notify("Cannot read " + path, 1) : void();
    std::vector<TestOutcome> got = parse_junit(xml);
    if (got.empty()) return say ? status_.notify(leaf + " has no test cases (a JUnit report has <testcase>s)", 1) : void();
    // (Those of tests listed here are how they went; the rest, rows of the report's own.)
    std::vector<BuildScan::TestResult> results;
    u32 passed = 0, failed = 0, skipped = 0;
    const OutcomeNames names(u.tests);
    for (TestOutcome& o : got) {
        (o.result == TestCase::kFailed ? failed : o.result == TestCase::kSkipped ? skipped : passed)++;
        o.from = path;
        const std::vector<size_t> its = outcome_tests(u.tests, names, o);
        for (const size_t i : its) outcome_put(o, &u.tests[i]);
        if (!its.empty()) continue;
        BuildScan::TestResult r;
        // (Its name, with its class where that is not in it already: "kernel.common.timing", "suite.test".)
        r.name = o.classname.empty() || o.name.starts_with(o.classname) ? o.name : o.classname + "." + o.name;
        r.framework = "JUnit";
        r.result = o.result == TestCase::kFailed ? 2 : o.result == TestCase::kSkipped ? 3 : 1;
        r.message = o.message;
        results.push_back(std::move(r));
    }
    output(leaf, {}, results);
    keep_results();
    if (auto it = std::ranges::find_if(u.junit, [&](const auto& p) { return p.first == path; }); it != u.junit.end()) it->second = when;
    else u.junit.emplace_back(path, when);
    if (say || failed)
        status_.notify(leaf + ": " + (failed ? std::to_string(failed) + " failed, " : std::string()) + std::to_string(passed) + " passed" + (skipped ? ", " + std::to_string(skipped) + " skipped" : std::string()), failed ? 1 : 0);
}

void TestsFeature::junit_pick() {
    status_.ask_file("Read test results from a JUnit report", {}, [this](const std::string& typed) {
        if (typed.empty()) return;
        const std::string root = workspace_.build_root();
        junit_read(typed_path(root, typed), true);
    });
}

// After a task's run: the reports read before, and twister's own
// (twister-out/twister_report.xml in the folder), read if they changed.
void TestsFeature::junit_again() {
    if (!testui_) return;
    TestUi& u = *testui_;
    const std::vector<std::pair<std::string, i64>> was = u.junit;
    for (const auto& [path, when] : was)
        if (is_remote(path) || file_stamp(path)) junit_read(path, false, when);
    if (const std::string root = workspace_.build_root(); !root.empty() && !is_remote(root)) {
        const std::string twister = root + "/twister-out/twister_report.xml";
        const bool known = std::ranges::any_of(u.junit, [&](const auto& p) { return p.first == twister; });
        if (!known && file_stamp(twister) > u.twister_seen) junit_read(twister, false);
    }
}

// ---------------------------------------------------------------- in the text

void TestsFeature::doc_closed(u64 doc) { testui_->defs.erase(doc); }

// The tests defined in a document, where (line, test or -1), kept until its
// text or the tests change.
const std::vector<std::pair<u32, int>>& TestsFeature::defs(const Doc& d) {
    TestUi& u = *testui_;
    TestUi::Defs& x = u.defs[d.id];
    if (x.rev == d.ed.revision() && x.gen == gen_) return x.at;
    x.rev = d.ed.revision();
    x.gen = gen_;
    x.at.clear();
    const std::string& path = d.ed.path;
    // (A compiler's test: the whole file is one, marked where it says how it
    // is run, and at each check that failed.)
    if (!path.empty() && d.ed.buf.size() < (8u << 20)) {
        const std::string its = full_path(path);
        std::vector<size_t> tests;  // (one in each build that has it)
        for (size_t i = 0; i < u.tests.size(); ++i)
            if (u.tests[i].adapter && u.tests[i].adapter->suite && u.tests[i].source == its) tests.push_back(i);
        if (!tests.empty()) {
            const std::vector<std::pair<u32, std::string>> top = u.tests[tests[0]].adapter->defs(d.ed.buf.text(0, d.ed.buf.size()));
            std::set<u32> lines{top.empty() ? 0 : top[0].first};
            for (const size_t i : tests)
                for (const CheckFailure& c : checks_->of(u.tests[i]))
                    if (c.line && c.path == its) lines.insert(c.line - 1);
            for (const u32 l : lines)
                for (const size_t i : tests) x.at.emplace_back(l, static_cast<int>(i));
            return x.at;
        }
    }
    if (path.ends_with(kHwTestEnds)) {  // (each of its tests, on every board)
        const std::string its = full_path(path);
        if (d.ed.buf.size() > (4u << 20)) return x.at;
        const std::vector<HwTest> found = hw_tests_in(d.ed.buf.text(0, d.ed.buf.size()));
        if (!found.empty() && tests_stale()) find();
        for (const HwTest& t : found) {
            const size_t before = x.at.size();
            for (size_t i = 0; i < u.tests.size(); ++i)
                if (u.tests[i].runner == TestCase::kHardware && u.tests[i].source == its && u.tests[i].name == t.name) x.at.emplace_back(t.line - 1, static_cast<int>(i));
            if (x.at.size() == before) x.at.emplace_back(t.line - 1, -1);
        }
        return x.at;
    }
    const bool py = python_path(path), js = js_file(path);
    // (Test files are small: a larger file is not looked through, nor any
    // once the project is known to have no tests.)
    // (A project with none found, found for the folder worked in: a file's
    // own folder's, before the project's was chosen, is looked at again.)
    const TestAdapter* const adapter = test_adapter_for(path);
    if ((!py && !js && !adapter && !cpp_path(path)) || d.ed.buf.size() > (256u << 10) || (!cpp_path(path) && u.looked && u.tests.empty() && u.root == workspace_.build_root())) return x.at;
    const std::string text = d.ed.buf.text(0, d.ed.buf.size());
    const std::string full = full_path(path);
    if (js) {
        // (A script with tests' calls in it is a test file where a runner lists it, or by its name.)
        const bool listed = std::ranges::any_of(u.tests, [&](const TestCase& t) { return t.runner == TestCase::kSuite && full == t.dir + "/" + t.file; });
        if (!listed && !js_test_file(full)) return x.at;
        const std::vector<JsTestDef> found = find_js_tests(text);
        if (!found.empty() && tests_stale()) find();
        match_js_defs(u.tests, full, found, &x.at);
        return x.at;
    }
    if (!adapter && !py) {
        match_cpp_defs(u.tests, u.sources, full, text, &x.at);
        if (!x.at.empty() && tests_stale()) find();
        return x.at;
    }
    const std::vector<std::pair<u32, std::string>> defs = adapter ? adapter->defs(text) : find_test_defs(text, true);
    if (!defs.empty() && tests_stale()) find();  // (a file with tests in it: the project's are looked for)
    match_defs(u.tests, u.root, full, defs, &x.at);
    return x.at;
}

// The first gutter cell of a line a test is defined on: how its last run
// went (a tick, a cross; an open triangle, not run yet). A parametrised
// test's: a cross if a case failed, a tick if all passed. One in no list
// yet, a C++ library's: a triangle too, which has its program built first.
u32 TestsFeature::gutter(const Doc& d, u64 line) {
    if (hdl_tools_.hdl_bench_at(d, line, nullptr)) return (frame_.font().glyph(0x25B7) & (Font::kWide - 1)) | (kInkMuted << kCellInkShift);  // (a Verilog testbench's: appfpgagen.cpp)
    if (!testui_ || d.ed.path.empty() || line > ~0u) return 0;
    const std::vector<std::pair<u32, int>>& at = defs(d);  // (in the order of their lines: a def's cases together)
    bool any = false, failed = false, passed = true;
    for (auto it = std::ranges::lower_bound(at, static_cast<u32>(line), {}, &std::pair<u32, int>::first); it != at.end() && it->first == line; ++it) {
        if (it->second == kUnlisted) any = true, passed = false;
        if (it->second < 0) continue;
        const TestCase& t = testui_->tests[static_cast<size_t>(it->second)];
        any = true;
        failed = failed || t.result == TestCase::kFailed;
        passed = passed && t.result == TestCase::kPassed;
    }
    if (!any) return 0;
    const u32 cp = failed ? 0x2717 : passed ? 0x2713 : 0x25B7;
    const u32 in = failed ? kInkDiagnostic : passed ? kInkAdded : kInkMuted;
    return (frame_.font().glyph(cp) & (Font::kWide - 1)) | (in << kCellInkShift);
}

// The cell after it: a bug, which debugs the test, where it can be.
u32 TestsFeature::gutter_debug(const Doc& d, u64 line) {
    if (!testui_ || d.ed.path.empty() || line > ~0u) return 0;
    const std::vector<std::pair<u32, int>>& at = defs(d);
    const auto it = std::ranges::lower_bound(at, static_cast<u32>(line), {}, &std::pair<u32, int>::first);
    if (it == at.end() || it->first != line || (it->second < 0 ? it->second != kUnlisted : !debuggable(testui_->tests[static_cast<size_t>(it->second)]))) return 0;
    return (frame_.font().icon(Font::kIconBug) & (Font::kWide - 1)) | (kInkMuted << kCellInkShift);
}

// A click on that mark runs the test (debugs it, with Option held, or on
// the button beside it).
bool TestsFeature::gutter_click(const SDL_MouseButtonEvent& b) {
    const bool hdl = docs_.front_doc() && !hdl_tools_.hdl_benches(*docs_.front_doc()).empty();  // (a Verilog testbench's mark: it runs, appfpgagen.cpp)
    if ((!hdl && !testui_) || b.button != SDL_BUTTON_LEFT || !workspace_.config().line_numbers) return false;
    u64 line = 0;
    const bool bug = tests_.gutter_line(b.x, b.y, &line, true);
    if (bug && !gutter_debug(*docs_.front_doc(), line)) return false;
    if (!bug && !tests_.gutter_line(b.x, b.y, &line)) return false;
    if (std::string bench; hdl && hdl_tools_.hdl_bench_at(*docs_.front_doc(), line, &bench)) {
        hdl_tools_.hdl_run_testbench(bench);
        return true;
    }
    if (!testui_) return false;
    std::vector<size_t> which;  // (a parametrised test's: all its cases)
    bool unlisted = false;
    for (const auto& [l, i] : defs(*docs_.front_doc())) {
        if (l != line) continue;
        if (i >= 0) which.push_back(static_cast<size_t>(i));
        unlisted = unlisted || i == kUnlisted;
    }
    if (which.empty() && !unlisted) return false;
    press(line, which, bug || (SDL_GetModState() & SDL_KMOD_ALT));
    return true;
}

void TestsFeature::press(u64 line, const std::vector<size_t>& which, bool debugged) {
    if (!which.empty()) return debugged ? debug_these(which) : run(which);
    // (Written since its program was built, or that never was: built, the
    // tests looked for again, then this one of them.)
    const Doc& d = *docs_.front_doc();
    if (testui_->running) return status_.notify("Tests are running: s in the Tests tab stops them", 1);
    for (CppTestDef& def : find_cpp_tests(d.ed.buf.text(0, d.ed.buf.size()))) {
        if (def.line != line) continue;
        status_.notify("Building, to find " + def.name + "\xE2\x80\xA6");
        return build_.build_first("the tests", [this, p = TestUi::Press{full_path(d.ed.path), std::move(def), debugged}] {
            testui_->pending_press = p;
            find();
        });
    }
}

// The test defined at or above the cursor, in the file in front (a
// parametrised one's cases; none: the nearest such definition is not a
// test the runner has).
std::vector<size_t> TestsFeature::at_cursor() {
    const Doc& d = *docs_.front_doc();
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    std::vector<size_t> out;
    u32 at = ~0u;
    for (const auto& [l, i] : defs(d)) {
        if (l > line) break;
        if (l != at) out.clear(), at = l;
        if (i >= 0) out.push_back(static_cast<size_t>(i));
    }
    if (out.empty())  // (above where a compiler's test says how it is run: it is the whole file)
        for (const auto& [l, i] : defs(d))
            if (l == defs(d)[0].first && i >= 0 && testui_->tests[static_cast<size_t>(i)].adapter && testui_->tests[static_cast<size_t>(i)].adapter->suite) out.push_back(static_cast<size_t>(i));
    return out;
}

// The line of the C++ test at the cursor that is in no list yet (-1: none).
i64 TestsFeature::unlisted_at_cursor() {
    const Doc& d = *docs_.front_doc();
    const u64 line = d.ed.buf.line_of(d.ed.cursor());
    i64 out = -1;
    for (const auto& [l, i] : defs(d))
        if (l <= line) out = i == kUnlisted ? static_cast<i64>(l) : -1;
    return out;
}

std::vector<std::tuple<size_t, std::string, u8>> TestsFeature::tests_about(const std::string& word, const std::string& path, size_t most) {
    std::vector<std::tuple<size_t, std::string, u8>> out;
    if (!testui_) return out;
    const TestUi& u = *testui_;
    auto add = [&](size_t i) {
        if (out.size() >= most || i >= u.tests.size()) return;
        for (const auto& t : out)
            if (std::get<0>(t) == i) return;
        out.emplace_back(i, u.tests[i].name.empty() ? u.tests[i].id : u.tests[i].name, static_cast<u8>(u.tests[i].result));
    };
    // (Defined at the cursor; then named after the word; then failing in this file.)
    if (docs_.front_doc() && !docs_.front_doc()->ed.path.empty() && full_path(docs_.front_doc()->ed.path) == path)
        for (const size_t i : at_cursor()) add(i);
    std::string w = word;
    for (char& ch : w) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (w.size() >= 3)
        for (size_t i = 0; i < u.tests.size(); ++i) {
            std::string n = u.tests[i].name.empty() ? u.tests[i].id : u.tests[i].name;
            for (char& ch : n) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (n.find(w) != std::string::npos) add(i);
        }
    for (size_t i = 0; i < u.tests.size(); ++i)
        if (!u.tests[i].fail_path.empty() && u.tests[i].fail_path.starts_with(path)) add(i);
    return out;
}

double TestsFeature::suspect_in(const std::string& path, u32 first, u32 last, u32* line) {
    if (!testui_) return 0;
    for (const Suspect& s : testui_->located)  // (most suspect first)
        if (s.path == path && s.line >= first && s.line <= last) {
            *line = s.line;
            return s.score;
        }
    return 0;
}

u64 TestsFeature::gen() const {
    if (!testui_) return 0;
    const TestUi& u = *testui_;
    u64 g = u.runs * 1000003ull + u.tests.size() * 7919ull + u.located.size() * 31ull + u.coverage.size();
    for (const TestCase& t : u.tests) g = g * 3 + t.result;
    return g;
}

void TestsFeature::run_here() {
    TestUi& u = *testui_;
    if (tests_unready()) {  // (found first; then it runs)
        u.pending_here = true;
        find();
        return status_.notify("Looking for the tests\xE2\x80\xA6");
    }
    const std::vector<size_t> which = at_cursor();
    if (const i64 l = which.empty() ? unlisted_at_cursor() : -1; l >= 0) return press(static_cast<u64>(l), {}, false);
    if (which.empty()) {
        // (A compiler's test written since they were listed: looked for once more.)
        const std::string path = docs_.front_path().empty() ? std::string() : full_path(docs_.front_path());
        if (!path.empty() && u.sought != path && std::ranges::any_of(u.tests, [](const TestCase& t) { return t.adapter && t.adapter->suite; })) {
            const std::string text = docs_.front_text();
            if (std::ranges::any_of(builtin_test_runners(), [&](const TestRunner& r) { return r.adapter && r.adapter->suite && r.adapter->suite->mark(text) >= 0; })) {
                u.sought = path;
                u.pending_here = true;
                find();
                return status_.notify("Looking for the tests\xE2\x80\xA6");
            }
        }
        return status_.notify("No test here");
    }
    u.sought.clear();
    run(which);
}

// The tests of the file in front, or of the class around the cursor, as its
// runner says which is whose: pytest by its ids (a base's tests too, which
// the file does not define), the others by where they are defined.
struct TestsFeature::Around {
    std::string path, what;  // ("TestCart", "test_cart.py"; what "": in no class)
    std::vector<size_t> which;
    size_t unlisted = 0;  // (defined there, in no list)
    bool build = false;   // (and their program is to be built first)
};
TestsFeature::Around TestsFeature::around(bool in_class) {
    const TestUi& u = *testui_;
    Around out;
    const Doc& d = *docs_.front_doc();
    out.path = full_path(d.ed.path);
    const std::string text = d.ed.buf.size() < (8u << 20) ? d.ed.buf.text(0, d.ed.buf.size()) : std::string();
    const u32 line = static_cast<u32>(d.ed.buf.line_of(d.ed.cursor()));
    const std::vector<std::pair<u32, int>> at = defs(d);
    const bool py = python_path(out.path);
    std::set<u32> lines;  // (the class's tests')
    if (!in_class) {
        out.what = out.path.substr(out.path.rfind('/') + 1);
    } else if (py) {
        out.what = python_class_around(text, line);
    } else {
        const TestAdapter* const adapter = test_adapter_for(out.path);
        TestClass c;
        if (adapter) c = adapter->around ? adapter->around(text, line) : TestClass{};
        else c = js_file(out.path) ? js_class_around(text, line) : cpp_class_around(text, line);
        out.what = c.name;
        lines.insert(c.lines.begin(), c.lines.end());
    }
    if (out.what.empty()) return out;
    for (const auto& [l, i] : at) {
        if (in_class && !py && !lines.contains(l)) continue;
        if (i >= 0) out.which.push_back(static_cast<size_t>(i));
        else ++out.unlisted, out.build = out.build || i == kUnlisted;
    }
    if (py) {
        std::string cls = out.what;
        const std::vector<size_t> its = pytest_tests_in(u.tests, u.root, out.path, in_class ? &cls : nullptr);
        if (in_class) out.which = its;
        else out.which.insert(out.which.end(), its.begin(), its.end());
        if (!cls.empty()) out.what = cls;
    }
    std::ranges::sort(out.which);
    out.which.erase(std::ranges::unique(out.which).begin(), out.which.end());
    return out;
}

void TestsFeature::run_around(bool in_class) {
    TestUi& u = *testui_;
    const Doc* const d = docs_.front_doc();
    if (!d || d->ed.path.empty()) return status_.notify("No test file in front");
    if (u.running) return status_.notify("Tests are running: s in the Tests tab stops them", 1);
    const std::pair<std::string, u64> now{full_path(d->ed.path), d->ed.revision()};
    if (tests_unready()) {  // (found first; then they run)
        u.pending_around = in_class ? 2 : 1;
        find();
        return status_.notify("Looking for the tests\xE2\x80\xA6");
    }
    const Around a = around(in_class);
    if (a.what.empty()) return status_.notify("No test class around the cursor");
    // (Some written since they were listed: looked for once more, those of a
    // C++ library once their program is built.)
    if (a.unlisted && u.around_sought != now) {
        u.around_sought = now;
        const auto look = [this, in_class] {
            testui_->pending_around = in_class ? 2 : 1;
            find();
        };
        status_.notify(a.build ? "Building, to find the tests of " + a.what + "\xE2\x80\xA6" : "Looking for the tests\xE2\x80\xA6");
        return a.build ? build_.build_first("the tests", look) : look();
    }
    if (a.which.empty()) return status_.notify(u.tests.empty() && !u.note.empty() ? u.note : "No tests in " + a.what);
    status_.notify("Running the " + std::to_string(a.which.size()) + (a.which.size() == 1 ? " test" : " tests") + " of " + a.what + (a.unlisted && !python_path(a.path) ? " (" + std::to_string(a.unlisted) + " more not listed by a runner)" : ""));
    run(a.which);
}

void TestsFeature::debug(size_t i, const TestSeed* seed) {
    TestUi& u = *testui_;
    if (i >= u.tests.size()) return;
    const TestCase& t = u.tests[i];
    if (t.runner == TestCase::kPytest && u.unittest) return debug_unittest(i, seed);
    if (t.runner == TestCase::kPytest && seed) {
        std::vector<std::string> args = {"-p", "blit_seed"}, env = seed->env;
        const char* const path = is_remote(u.root) ? nullptr : std::getenv("PYTHONPATH");
        args[1] = seed->module;
        args.insert(args.end(), seed->pytest.begin(), seed->pytest.end());
        env.push_back("PYTHONPATH=" + on_host(seed->plugin) + (path && *path ? ":" + std::string(path) : std::string()));
        return debug_.debug_pytest(u.root, t.id, args, env);
    }
    if (t.runner == TestCase::kPytest) return debug_.debug_pytest(u.root, t.id);  // (under debugpy, with the project's Python)
    if (t.runner == TestCase::kHdl && t.cwd == "cocotb") return debug_cocotb(i);
    if (t.adapter) return debug_adapted(i, seed);
    if (t.runner == TestCase::kSuite) return debug_suite(i, seed);
    if (t.runner == TestCase::kHardware) return status_.notify("A hardware test cannot be debugged: t:log says a value as it runs, and Debug runs the board's program");
    if ((t.runner != TestCase::kCTest && t.runner != TestCase::kFramework) || t.command.empty()) return status_.notify("Only CTest's, pytest's, Rust's, Go's, Vitest's, Jest's and a test program's own tests can be debugged");
    debug_program(t, seed);
}

// unittest's, where there is no pytest: blit's module run under debugpy in
// its place, from the folder it is written in first.
void TestsFeature::debug_unittest(size_t i, const TestSeed* seed) {
    TestUi& u = *testui_;
    const std::string tmp = test_tmp(u.root);
    if (tmp.empty()) return status_.notify("Nowhere to write blit's module that runs the test (not connected?)", 1);
    const std::string dir = tmp + "/blit-pytest-" + std::to_string(::getpid());
    const char* const path = is_remote(u.root) ? nullptr : std::getenv("PYTHONPATH");
    std::vector<std::string> env = seed ? seed->env : std::vector<std::string>();
    env.push_back("PYTHONPATH=" + on_host(dir) + (path && *path ? ":" + std::string(path) : std::string()));
    tasks_.job_at(is_remote(u.root), [this, dir, env, root = u.root, id = u.tests[i].id](std::stop_token) -> std::function<void()> {
        const bool ok = plugins_write(dir);
        return [this, dir, env, root, id, ok] {
            testui_->plugins[dir] = ok;
            if (!ok) return status_.notify("Cannot write blit's module that runs the test in " + dir, 1);
            debug_.debug_pytest(root, id, {}, env, "blit_unittest");
        };
    });
}

void TestsFeature::debug_program(const TestCase& t, const TestSeed* seed) {
    // (The program after a launcher CTest puts before it, valgrind's, env's:
    // that is what is debugged, in the test's own environment, after the
    // run configuration's, as ctest runs it.)
    std::vector<std::string> env;
    if (const BuildTask* c = build_.run_config()) env = c->env;
    std::string emulator;
    const size_t at = ctest_launcher(t.command, &env, &emulator);
    if (!emulator.empty())
        return status_.notify(t.name + " runs under " + emulator + " (CTest's CROSSCOMPILING_EMULATOR): its program is another machine's, which the debugger cannot run here. Run it under " + emulator +
                          " -g PORT in a terminal and attach a gdb for that machine to it (gdb-multiarch, target remote :PORT)",
                      1);
    std::string args;
    for (size_t k = at + 1; k < t.command.size(); ++k) args += (args.empty() ? "" : " ") + sh_word(t.command[k]);
    if (seed)
        for (const std::string& a : seed->args) args += (args.empty() ? "" : " ") + sh_word(a);
    const bool local = !is_remote(t.dir);
    for (std::string& e : ctest_env(t, [&](const std::string& name) {
             for (size_t k = env.size(); k-- > 0;)
                 if (env[k].starts_with(name + "=")) return env[k].substr(name.size() + 1);
             const char* v = local ? std::getenv(name.c_str()) : nullptr;  // (the machine's own: another machine's is not known here)
             return std::string(v ? v : "");
         })) {
        const std::string name = e.substr(0, e.find('='));
        std::erase_if(env, [&](const std::string& o) { return o.starts_with(name + "="); });
        env.push_back(std::move(e));
    }
    if (seed) env.insert(env.end(), seed->env.begin(), seed->env.end());
    debug_.debug_once_in(t.command[at], args, t.cwd.empty() ? t.dir : t.cwd, env);  // (the Debug tab's own program kept for after)
}

// An adapter's test debugged: its program built as it is now (what is to
// be done said if that fails), then run in the debugger with the arguments
// that run that test alone.
void TestsFeature::debug_adapted(size_t i, const TestSeed* seed) {
    const TestCase t = testui_->tests[i];
    const std::string build = t.adapter->build(t);
    if (build.empty() && t.adapter->suite) return status_.notify(t.name + " is a file of checks, with no program of its own to debug");
    if (build.empty()) return status_.notify(t.name + " has no program of its own the debugger can start (a documentation test, a script): Run runs it");
    std::string host, there;
    split_remote(t.dir, &host, &there);
    status_.notify("Building " + t.group + "\xE2\x80\xA6");
    const std::string cmd = project_env_exports(project_env(t.dir).vars) + "cd " + sh_word(on_host(t.dir)) + " && " + build;
    tasks_.host_run(host, {"sh", "-c", cmd}, host.empty() ? t.dir : std::string(), [this, t, host, more = seed ? seed->env : std::vector<std::string>{}](int status, const std::string& out, const std::string& err) {
        std::vector<std::string> env;
        if (const BuildTask* c = build_.run_config()) env = c->env;
        env.insert(env.end(), more.begin(), more.end());
        env.insert(env.end(), t.adapter->debug_env.begin(), t.adapter->debug_env.end());
        const std::string program = t.adapter->built(t, out, &env);
        if (status != 0 || program.empty()) return status_.notify("Cannot debug " + t.name + ", its program does not build: " + runner_said_line(err.empty() ? out : err), 1);
        std::string args;
        for (size_t k = 1; k < t.command.size(); ++k) args += (args.empty() ? "" : " ") + sh_word(t.command[k]);
        debug_.debug_once_in(host.empty() ? program : remote_path(host, program), args, t.home, env);
    });
}

// One of Vitest's or Jest's debugged: the runner's own program under Node's
// debugger, with that one test. (Vitest runs it in a process of its own,
// which the debugger follows.)
void TestsFeature::debug_suite(size_t i, const TestSeed* seed) {
    const TestCase& t = testui_->tests[i];
    const JsRunner* r = js_runner(t.framework);
    if (!r) return;
    std::string program;
    std::string host, there;
    const bool remote = split_remote(t.dir, &host, &there);
    for (std::string d = remote ? there : t.dir; program.empty() && !d.empty(); d.resize(d.rfind('/') == std::string::npos ? 0 : d.rfind('/'))) {
        const std::string p = d + "/node_modules/" + r->package + "/" + r->main;
        if (const std::string whole = remote ? remote_path(host, p) : p; fs_kind(whole) == 1) program = whole;
    }
    if (program.empty()) return status_.notify(t.framework + " is not installed in " + t.dir.substr(t.dir.rfind('/') + 1) + ": " + (remote ? std::string("npm install") : js_install_command(t.dir)) + " there installs it", 1);
    std::string args;
    for (const std::string& a : r->debug(t.file, js_names_pattern({t.names}))) args += (args.empty() ? "" : " ") + sh_word(a);
    std::vector<std::string> env;
    if (const BuildTask* c = build_.run_config()) env = c->env;
    if (seed) {
        for (const std::string& a : seed->args) args += " " + sh_word(a);
        env.insert(env.end(), seed->env.begin(), seed->env.end());
    }
    debug_.debug_once_in(program, args, t.dir, env);
}

// A cocotb test debugged: run as it is (make, in the output terminal), its
// simulator's Python given a sitecustomize of blit's (on PYTHONPATH) that,
// in the simulator (where cocotb's test modules are named, and Python has
// no program of its own: not make's cocotb-config) and only once
// a run, has debugpy listen on a port of its own and wait; blit's debugger
// attaches to it as it comes (Attach to debugpy listening, waiting up to
// two minutes for the simulation to be built and started). The testbench's
// breakpoints then stop it, its coroutines' frames and variables shown.
void TestsFeature::debug_cocotb(size_t i) {
    TestUi& u = *testui_;
    if (is_remote(u.root)) return status_.notify("A cocotb test is debugged on this machine (the simulator's Python and debugpy here)");
    if (u.running || u.reading || u.preparing || stress_->busy()) return run({i});  // (which says why not now)
    static constexpr std::string_view kSite =
        "# blit: debugpy in a cocotb simulation (written by blit, for Debug on a cocotb test)\n"
        "import os, sys\n"
        "_port = os.environ.get('BLIT_DEBUGPY_PORT')\n"
        "_once = os.environ.get('BLIT_DEBUGPY_ONCE')\n"
        "if _port and _once and (os.environ.get('COCOTB_TEST_MODULES') or os.environ.get('MODULE')) and not (getattr(sys, 'argv', None) or [''])[0]:\n"
        "    try:\n"
        "        os.close(os.open(_once, os.O_CREAT | os.O_EXCL | os.O_WRONLY))\n"
        "        _first = True\n"
        "    except OSError:\n"
        "        _first = False\n"
        "    if _first:\n"
        "        try:\n"
        "            import debugpy\n"
        "            debugpy.listen(('127.0.0.1', int(_port)))\n"
        "            print('blit: debugpy listening on port ' + _port + ', waiting for blit', flush=True)\n"
        "            debugpy.wait_for_client()\n"
        "        except Exception as e:\n"
        "            print('blit: debugpy could not start in the simulator: ' + str(e) + ' (pip install debugpy, in the Python cocotb uses)', flush=True)\n";
    const std::string dir = cache_dir() + "/cocotb-debug";
    std::string err;
    if (!fs_mkdirs(dir, &err) || !fs_write(dir + "/sitecustomize.py", std::string(kSite), &err)) return status_.notify("Cannot write blit's debugpy start for cocotb: " + err, 1);
    // (A port no one has now.)
    i64 port = 5690 + static_cast<i64>(::getpid() % 200);
    if (const int fd = ::socket(AF_INET, SOCK_STREAM, 0); fd >= 0) {
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        socklen_t n = sizeof a;
        if (::bind(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0 && ::getsockname(fd, reinterpret_cast<sockaddr*>(&a), &n) == 0) port = ntohs(a.sin_port);
        ::close(fd);
    }
    const std::string once = dir + "/once-" + std::to_string(port);
    ::unlink(once.c_str());
    u.debug_env = "PYDEVD_DISABLE_FILE_VALIDATION=1 BLIT_DEBUGPY_PORT=" + std::to_string(port) + " BLIT_DEBUGPY_ONCE=" + sh_word(once) + " PYTHONPATH=" + sh_word(dir) + "\"${PYTHONPATH:+:$PYTHONPATH}\" ";
    run({i});
    // (What was not started takes nothing with it: neither a debugger that
    // waits for it, nor the environment, which would be the next run's.)
    u.debug_env.clear();
    if (!u.running) return;
    debug_.debug_python_listen(port, 120);
    status_.notify("Debugging " + u.tests[i].name + ": blit attaches once the simulation's Python starts");
}

void TestsFeature::debug_here() {
    TestUi& u = *testui_;
    if (tests_unready()) {  // (found first; then it is debugged)
        u.pending_debug = true;
        find();
        return status_.notify("Looking for the tests\xE2\x80\xA6");
    }
    const std::vector<size_t> which = at_cursor();
    if (const i64 l = which.empty() ? unlisted_at_cursor() : -1; l >= 0) return press(static_cast<u64>(l), {}, true);
    if (which.empty()) return status_.notify("No test here");
    debug_these(which);
}

void TestsFeature::debug_these(const std::vector<size_t>& which) {
    TestUi& u = *testui_;
    if (which.size() > 1) {
        // (A parametrised pytest test: all its cases, as running it runs them.)
        if (const std::string& id = u.tests[which[0]].id; u.tests[which[0]].runner == TestCase::kPytest && id.ends_with(']'))
            return u.unittest ? debug(which[0]) : debug_.debug_pytest(u.root, id.substr(0, id.find('[', id.find("::"))));
        // (A C++ test's parameters and types: its program run with all of them.)
        std::vector<const TestCase*> cases;
        for (const size_t i : which)
            if (const TestCase& t = u.tests[i]; t.runner == TestCase::kCTest || t.runner == TestCase::kFramework) cases.push_back(&t);
        if (std::vector<std::string> command; cases.size() == which.size() && !(command = cases_command(cases)).empty()) {
            TestCase all = *cases[0];
            all.command = std::move(command);
            return debug_program(all);
        }
    }
    debug(which[0]);
}

// Outcomes from elsewhere (a CI run's JUnit reports): each test of the
// Tests tab's that one is, marked as it went there. How many were known.
u32 TestsFeature::take_outcomes(const std::vector<TestOutcome>& outcomes) {
    TestUi& u = *testui_;
    u32 known = 0;
    const OutcomeNames names(u.tests);
    std::unordered_set<size_t> bad;  // (one that failed in any of the reports has failed)
    for (const TestOutcome& o : outcomes) {
        const std::vector<size_t> its = outcome_tests(u.tests, names, o);
        for (const size_t i : its) {
            if (o.result == TestCase::kFailed) bad.insert(i);
            else if (bad.contains(i)) continue;
            outcome_put(o, &u.tests[i]);
        }
        known += !its.empty();
    }
    if (known) props_->took(u.root, u.tests, {}), ++gen_, status_.redraw();
    return known;
}

// Coverage from elsewhere (a CI run's lcov), shown as a run's with coverage
// is: the project's own files of it.
size_t TestsFeature::take_coverage(std::vector<std::pair<std::string, FileCoverage>> files, const std::string& root) {
    TestUi& u = *testui_;
    u.coverage.clear();
    u.cov_files.clear();
    if (u.root.empty()) u.root = root;
    for (auto& [path, c] : files) {
        if (!path.starts_with(root + "/")) continue;
        u.cov_files.push_back(path);
        merge_coverage(&u.coverage[path], std::move(c));
    }
    std::ranges::sort(u.cov_files);
    u.cov_files.erase(std::ranges::unique(u.cov_files).begin(), u.cov_files.end());
    u.cov_shown = !u.coverage.empty();
    ++gen_;
    status_.redraw();
    return u.cov_files.size();
}

const FileCoverage* TestsFeature::coverage(const Doc& d) {
    TestUi& u = *testui_;
    if (!u.cov_shown || d.ed.path.empty() || d.ed.modified()) return nullptr;
    const auto it = u.coverage.find(full_path(d.ed.path));
    return it == u.coverage.end() ? nullptr : &it->second;
}

const FileCoverage* TestsFeature::coverage_file(const std::string& full) {
    if (!testui_) return nullptr;
    const auto it = testui_->coverage.find(full);
    return it == testui_->coverage.end() || !it->second.heat.empty() ? nullptr : &it->second;
}

void TestsFeature::coverage_toggle() {
    TestUi& u = *testui_;
    if (u.coverage.empty()) return status_.notify("No coverage yet: Run the tests with coverage");
    u.cov_shown = !u.cov_shown;
    ++gen_;
    status_.redraw();
}

// For the tests: the file in front's lines run and missed, and each file's share.
std::string TestsFeature::coverage_dump() {
    TestUi& u = *testui_;
    std::string out = "here:";
    if (const FileCoverage* c = coverage(*docs_.front_doc()); c && !c->heat.empty()) {
        out += " heat";
        for (size_t k = 0; k < c->hit.size(); ++k) out += " " + std::to_string(c->hit[k]) + ":" + std::to_string(c->heat[k]);
    } else if (c) {
        out += " ran";
        for (const u32 l : c->hit) out += " " + std::to_string(l);
        out += ", missed";
        for (const u32 l : c->missed) out += " " + std::to_string(l);
    } else {
        out += " none";
    }
    out += " | files:";
    for (const std::string& f : u.cov_files) out += " " + f.substr(u.root.size() + 1) + "=" + std::to_string(static_cast<int>(u.coverage[f].percent + 0.5)) + "%";
    return out;
}

// ---------------------------------------------------------------- the tab

void TestsFeature::panel_draw(TextBox& box, bool focused) {
    TestUi& u = *testui_;
    Font& font = frame_.font();
    const u32 cols = box.cols, rows = box.rows;
    if (tests_stale()) find();
    hardware_changed();
    u.rows.clear();
    bool closed = false;
    std::vector<size_t> heads;  // (the headings the rows are under now, outermost first)
    std::vector<std::string> open;  // (pytest's: the classes, and the parametrised test, the rows are under now)
    for (size_t i = 0; !u.shown.slowest && i < u.tests.size(); ++i) {
        const TestCase& t = u.tests[i];
        if (u.rows.empty() || u.tests[i - 1].group != t.group || u.tests[i - 1].runner != t.runner) {
            u.rows.push_back({-1, t.group + (t.runner == TestCase::kCTest ? " (CTest)" : t.runner == TestCase::kPytest ? (u.unittest ? " (unittest)" : " (pytest)") : t.runner == TestCase::kFormal && formal_tool(t.cwd) ? " (" + std::string(formal_tool(t.cwd)->program) + ")" : t.runner == TestCase::kFramework || t.runner == TestCase::kSuite ? " (" + t.framework + ")" : ""), 0});
            open.clear();
            heads.assign(1, u.rows.size() - 1);
            closed = t.adapter && t.adapter->suite && u.shut.contains(u.rows.back().group);
            if (closed) u.rows.back().from = i;
        }
        if (closed) {  // (a compiler's folder that is shut: no row for each of its thousands)
            ++u.rows.back().count;
            u.rows.back().to = i + 1;
            continue;
        }
        // pytest's levels: path::Class::Inner::test[case], each class a
        // heading, and a test with cases (more than one in a row) too.
        std::vector<std::string> levels;
        if (t.runner == TestCase::kSuite) {  // (its suites, outermost first)
            for (size_t k = 0; k + 1 < t.names.size(); ++k) levels.push_back(js_shown({t.names[k]}));
        } else if (t.runner == TestCase::kPytest) {
            std::string_view id = t.id;
            if (const size_t first = id.find("::"); first != std::string_view::npos) id.remove_prefix(first + 2);
            for (size_t at; (at = id.find("::")) != std::string_view::npos && (id.find('[') == std::string_view::npos || at < id.find('['));) {
                levels.emplace_back(id.substr(0, at));
                id.remove_prefix(at + 2);
            }
            if (const size_t br = id.find('['); br != std::string_view::npos) {
                const std::string base(id.substr(0, br));
                const std::string_view next = i + 1 < u.tests.size() ? std::string_view(u.tests[i + 1].id) : std::string_view();
                const std::string stem = t.id.substr(0, t.id.size() - id.size() + br);
                const bool siblings = (next.starts_with(stem) && next.size() > stem.size() && next[stem.size()] == '[') || (!open.empty() && open.size() == levels.size() + 1 && open.back() == base);
                if (siblings) levels.push_back(base);
            }
        }
        size_t same = 0;
        while (same < open.size() && same < levels.size() && open[same] == levels[same]) ++same;
        open.resize(same);
        heads.resize(same + 1);
        for (size_t k = same; k < levels.size(); ++k) {
            heads.push_back(u.rows.size());
            u.rows.push_back({-1, levels[k], 0, -1, static_cast<u32>(k + 1)});
            open.push_back(levels[k]);
        }
        for (const size_t h : heads) ++u.rows[h].count;  // (counted in each heading it is under)
        u.rows.push_back({static_cast<int>(i), {}, 0, -1, static_cast<u32>(levels.size() + 1)});
    }
    // (The slowest first: one list, whatever they are in.)
    if (u.shown.slowest) {
        const std::vector<size_t> order = slowest_first(u.tests, u.shown);
        u.rows.push_back({-1, "Slowest first", static_cast<u32>(order.size())});
        for (const size_t i : order) u.rows.push_back({static_cast<int>(i), {}, 0, -1, 1});
    }
    // Each heading's tests and key; then the rows shown, as filtered and
    // with what is under a heading shut left out (a heading none of whose
    // tests are shown, too).
    {
        std::vector<std::pair<u32, std::string>> in;  // (the headings a row is under: level, key)
        for (size_t r = 0; r < u.rows.size(); ++r) {
            TestUi::Row& row = u.rows[r];
            if (row.test >= 0) continue;
            while (!in.empty() && in.back().first >= row.level) in.pop_back();
            row.key = (in.empty() ? std::string() : in.back().second + "\x1F") + row.group;
            in.emplace_back(row.level, row.key);
            if (row.to) continue;  // (one shut, above)
            row.from = SIZE_MAX, row.to = 0;
            for (size_t k = r + 1; k < u.rows.size() && u.rows[k].level > row.level; ++k)
                if (u.rows[k].test >= 0) row.from = std::min(row.from, static_cast<size_t>(u.rows[k].test)), row.to = std::max(row.to, static_cast<size_t>(u.rows[k].test) + 1);
            if (row.from == SIZE_MAX) row.from = 0;
        }
        std::vector<TestUi::Row> kept;
        std::vector<std::pair<u32, bool>> above;  // (the headings a row is under: level, shut)
        for (TestUi::Row& row : u.rows) {
            while (!above.empty() && row.test < 0 && above.back().first >= row.level) above.pop_back();
            while (!above.empty() && row.test >= 0 && above.back().first >= row.level) above.pop_back();
            const bool hidden = std::ranges::any_of(above, [](const auto& a) { return a.second; });
            if (row.test < 0) {
                above.emplace_back(row.level, u.shut.contains(row.key));
                bool any = false;
                for (size_t t = row.from; t < row.to && !any; ++t) any = u.shown.has(u.tests[t]);
                if (!hidden && any) kept.push_back(std::move(row));
            } else if (!hidden && u.shown.has(u.tests[static_cast<size_t>(row.test)])) {
                kept.push_back(std::move(row));
            }
        }
        u.rows = std::move(kept);
    }
    if (u.cov_shown && !u.cov_files.empty()) {  // what the last run with coverage ran: a file a row, with its share
        size_t hit = 0, all = 0;
        bool heat = false;
        for (const auto& [p, c] : u.coverage) hit += c.hit.size(), all += c.hit.size() + c.missed.size(), heat = heat || !c.heat.empty();
        // (A fault located, or a test's own lines: those, by file.)
        const std::string head = !heat ? "Coverage " + std::to_string(static_cast<int>(100.0 * static_cast<double>(hit) / static_cast<double>(std::max<size_t>(all, 1)) + 0.5)) + "%"
                                 : u.located.empty() ? std::string("Lines only one test runs") : std::string("Most suspect lines");
        u.rows.push_back({-1, head, static_cast<u32>(u.cov_files.size())});
        for (size_t i = 0; i < u.cov_files.size(); ++i) u.rows.push_back({-1, {}, 0, static_cast<int>(i)});
    }
    // Words from row r on, in lines that fit (as many as `most`); the row after them.
    auto lines = [&](const std::string& what, u32 r, u32 most, Ink ink) {
        for (size_t at = 0; at < what.size() && r < rows && most > 0; --most) {
            size_t len = std::min<size_t>(what.size() - at, cols);
            if (at + len < what.size()) {
                const size_t sp = what.rfind(' ', at + len);
                if (sp != std::string::npos && sp > at) len = sp - at;
            }
            put(box, font, r++, 0, std::string_view(what).substr(at, len), ink);
            at += len;
            while (at < what.size() && what[at] == ' ') ++at;
        }
        return r;
    };
    if (u.tests.empty()) {
        lines(u.looking ? "Looking for tests\xE2\x80\xA6" : u.note, 1, rows, ink::kMuted);
        return;
    }
    u32 passed = 0, failed = 0;
    for (const TestCase& t : u.tests) passed += t.result == TestCase::kPassed, failed += t.result == TestCase::kFailed;
    std::string head = std::to_string(u.tests.size()) + (u.tests.size() == 1 ? " test" : " tests");
    if (passed + failed) head += " \xC2\xB7 " + std::to_string(passed) + " passed, " + std::to_string(failed) + " failed";
    if (u.running) head += " \xC2\xB7 running\xE2\x80\xA6";
    if (u.shown.filtered()) head += u.shown.said().empty() ? " \xC2\xB7 Esc: by file" : " \xC2\xB7 showing" + u.shown.said() + " (Esc: all)";  // (what is shown, as filtered)
    put(box, font, 1, 0, fit_text(head, cols), failed ? ink::kError : ink::kMuted);
    // A runner not installed, whose tests these are not: under it (three lines at most), the list after.
    u.list_y = u.missing.empty() || rows < 10 ? 2 : lines(u.missing, 2, 3, ink::kWarning);
    static constexpr Hint kKeys[] = {{"Enter", "run"}, {"a", "all"}, {"f", "failed"}, {"c", "coverage"}, {"d", "debug"}, {"v", "failure"}, {"o", "its line"}, {"e", "expected files"}, {"u", "until it fails"}, {"w", "waves"}, {"/", "filter"}};
    static constexpr Hint kBoards[] = {{"Enter", "run"}, {"a", "all"}, {"f", "failed"}, {"v", "failure"}, {"o", "its line"}, {"m", "measured"}, {"u", "until it fails"}, {"/", "filter"}};  // (hardware tests)
    static constexpr Hint kCase[] = {{"Enter", "run"}, {"r", "replay the case"}, {"R", "debug it"}, {"v", "failure"}, {"o", "its line"}, {"f", "failed"}, {"/", "filter"}};  // (one with a failing case of a property)
    static constexpr Hint kFewer[] = {{"Enter", "run"}, {"a", "all"}, {"f", "failed"}, {"c", "coverage"}, {"d", "debug"}};
    static constexpr Hint kRunning[] = {{"s", "stop"}, {"Enter", "run"}, {"d", "debug"}, {"v", "failure"}, {"/", "filter"}};
    static constexpr Hint kRunningFewer[] = {{"s", "stop"}, {"v", "failure"}};
    if (u.sel >= u.rows.size() || (!u.moved && u.rows[u.sel].test < 0 && u.rows[u.sel].file < 0)) u.sel = u.rows.size() > 1 ? 1 : 0;  // (a heading chosen by hand stays: Enter runs what is under it)
    u.body = rows > u.list_y + 2 ? rows - u.list_y - 2 : 0;
    if (u.sel < u.top) u.top = u.sel;
    if (u.body && u.sel >= u.top + u.body) u.top = u.sel - u.body + 1;
    u.drawn.clear();
    for (u32 r = 0; r < u.body && u.top + r < u.rows.size(); ++r) {
        const TestUi::Row& row = u.rows[u.top + r];
        const u32 y = u.list_y + r;
        if (row.file >= 0) {
            const std::string& path = u.cov_files[static_cast<size_t>(row.file)];
            const FileCoverage& c = u.coverage[path];
            if (!c.heat.empty()) put(box, font, y, 0, std::to_string(c.hit.size()), c.heat.front() == 4 ? ink::kAccent : ink::kError);  // (how many lines)
            else put(box, font, y, 0, std::to_string(static_cast<int>(c.percent + 0.5)) + "%", c.percent >= 80 ? ink::kAdded : c.percent >= 50 ? ink::kText : ink::kError);
            put(box, font, y, 5, fit_text(path.substr(u.root.size() + 1), cols > 5 ? cols - 5 : 1, true), ink::kText);
        } else if (row.test < 0) {
            const u32 x = row.level ? std::min(cols / 2, 2 * (row.level - 1)) : 0;  // (a class, a test's cases: a level in)
            const std::string shut = u.shut.contains(row.key) ? "\xE2\x96\xB8 " : "";  // (a small triangle, kept where the name is cut)
            const u32 room = cols > x + 4 ? cols - x - 4 : 1;
            const u32 c = put(box, font, y, x, shut + fit_text(row.group, shut.empty() ? room : std::max(3u, room) - 2, true), row.level ? ink::kStrong : ink::kHeading);
            put(box, font, y, c + 1, std::to_string(row.count), ink::kMuted);
        } else {
            // How it went (in words where there is room, not only colour), and its name.
            const TestCase& t = u.tests[static_cast<size_t>(row.test)];
            const u32 x = std::min(cols / 2, row.level > 1 ? 2 * (row.level - 1) : 0);
            const char* mark = t.result == TestCase::kPassed ? "\xE2\x9C\x93" : t.result == TestCase::kFailed ? "\xE2\x9C\x97" : t.result == TestCase::kSkipped ? "-" : "\xC2\xB7";
            put(box, font, y, x, mark, t.result == TestCase::kPassed ? ink::kAdded : t.result == TestCase::kFailed ? ink::kError : ink::kMuted);
            // (A case under its test's heading: its parameters alone.)
            const bool a_case = u.top + r > 0 && t.runner == TestCase::kPytest && t.name.find('[') != std::string::npos && [&] {
                for (u32 h = u.top + r; h-- > 0;)
                    if (u.rows[h].test < 0) return u.rows[h].level + 1 == row.level && u.rows[h].level > 0 && t.name.starts_with(u.rows[h].group + "[");
                return false;
            }();
            const std::string name = a_case ? t.name.substr(t.name.find('[')) : t.name;
            // (Why it failed, its name, then how long it took: testrows.hpp.)
            const auto dotted = [](std::string a, const std::string& more) { return a.empty() ? more : more.empty() ? a : a + " \xC2\xB7 " + more; };
            const std::string took = t.seconds > 0 ? std::to_string(static_cast<int>(t.seconds * 1000 + 0.5)) + " ms" : "";
            std::string why = t.result == TestCase::kFailed ? t.message : std::string();
            std::ranges::replace(why, '\n', ' ');
            std::string tail = dotted(t.flaky ? "flaky" : "", t.result != TestCase::kFailed ? t.stats : std::string());  // (a property's cases)
            tail = dotted(std::move(tail), u.shown.slowest ? t.group : took);
            u32 c = x + 2;
            if (u.shown.slowest) {  // (the times under each other, before the rest)
                put(box, font, y, c + (took.size() < 9 ? 9 - static_cast<u32>(took.size()) : 0), took, ink::kMuted);
                c += std::max(9u, static_cast<u32>(took.size())) + 2;
            }
            const TestRowCells cells = test_row_cells(cols > c ? cols - c : 1, width_of(why), width_of(name), width_of(tail));
            u.drawn.push_back(mark + (u.shown.slowest ? " " + took : std::string()));
            const auto part = [&](const std::string& what, u32 room, Ink ink) {
                if (!room) return;
                u.drawn.back() += " | " + fit_text(what, room);
                c = put(box, font, y, c, fit_text(what, room), ink) + 2;
            };
            part(why, cells.message, ink::kError);
            part(name, cells.name, ink::kText);
            part(tail, cells.tail, ink::kMuted);
        }
        if (u.top + r == u.sel) {
            if (focused) box.select_row(y);
            else
                for (u32 k = 0; k < cols; ++k) box.cells[static_cast<size_t>(y) * cols + k] |= kCellHover;
        }
    }
    if (u.running) {
        if (rows > 3 && hints_width(kRunning, font) <= cols) put_hints(box, font, rows - 1, 0, kRunning);
        else if (rows > 3 && hints_width(kRunningFewer, font) <= cols) put_hints(box, font, rows - 1, 0, kRunningFewer);
    } else if (rows > 3 && hints_width(kBoards, font) <= cols && u.sel < u.rows.size() && u.rows[u.sel].from < u.tests.size() && u.tests[u.rows[u.sel].test >= 0 ? static_cast<size_t>(u.rows[u.sel].test) : u.rows[u.sel].from].runner == TestCase::kHardware) {
        put_hints(box, font, rows - 1, 0, kBoards);
    } else if (rows > 3 && u.sel < u.rows.size() && u.rows[u.sel].test >= 0 && props_->cases(u.tests[static_cast<size_t>(u.rows[u.sel].test)]) && hints_width(kCase, font) <= cols) {
        put_hints(box, font, rows - 1, 0, kCase);
    } else if (rows > 3 && hints_width(kKeys, font) <= cols) {
        put_hints(box, font, rows - 1, 0, kKeys);
    } else if (rows > 3 && hints_width(kFewer, font) <= cols) {
        put_hints(box, font, rows - 1, 0, kFewer);
    }
}

// The tests a row stands for: a test, or every one under a heading.
std::vector<size_t> TestsFeature::row_tests(u32 row) {
    TestUi& u = *testui_;
    std::vector<size_t> out;
    if (row >= u.rows.size()) return out;
    if (u.rows[row].test >= 0) return {static_cast<size_t>(u.rows[row].test)};
    if (u.rows[row].file >= 0) return out;
    // (A heading: every test under it, its classes' too, shut or not, as
    // filtered.)
    for (size_t t = u.rows[row].from; t < u.rows[row].to && t < u.tests.size(); ++t)
        if (u.shown.has(u.tests[t])) out.push_back(t);
    // (The slowest first are every runner's in one: what writes to a board
    // is run when it is asked for by itself.)
    const auto hw = [&](size_t i) { return u.tests[i].runner == TestCase::kHardware; };
    if (u.shown.slowest && !std::ranges::all_of(out, hw)) std::erase_if(out, hw);
    return out;
}

// Enter on a row, or a double click: a file's coverage opens the file, a
// test or a heading runs what is under it, if anything (run with nothing
// named would run every test there is).
void TestsFeature::row_open(u32 row) {
    TestUi& u = *testui_;
    if (u.rows[row].file >= 0) {
        docs_.open_file(u.cov_files[static_cast<size_t>(u.rows[row].file)].c_str());
        return;
    }
    if (const std::vector<size_t> under = row_tests(row); !under.empty()) run(under);
}

void TestsFeature::panel_click(int row, int col, const SDL_MouseButtonEvent& b) {
    (void)col;
    TestUi& u = *testui_;
    if (b.button != SDL_BUTTON_LEFT || row < static_cast<int>(u.list_y) || static_cast<u32>(row) - u.list_y >= u.body) return;
    const u32 i = u.top + (static_cast<u32>(row) - u.list_y);
    if (i >= u.rows.size()) return;
    u.sel = i;
    u.moved = true;
    if (b.clicks >= 2) row_open(i);
    ++gen_;
    status_.redraw();
}

bool TestsFeature::panel_key(const SDL_KeyboardEvent& k) {
    TestUi& u = *testui_;
    const bool cmd = k.mod & kPrimaryMod;
    if (cmd && k.key == SDLK_R) {  // found again
        find();
        return true;
    }
    if (cmd) return false;
    const u32 n = static_cast<u32>(u.rows.size());
    const auto only = [&](TestShown::Only which) { u.shown.only = u.shown.only == which ? TestShown::kAll : which; };  // (again: all)
    if (k.key == SDLK_UP || k.key == SDLK_DOWN || k.key == SDLK_PAGEUP || k.key == SDLK_PAGEDOWN || k.key == SDLK_HOME || k.key == SDLK_END || k.key == SDLK_LEFT) u.moved = true;
    switch (k.key) {
        case SDLK_UP:
        case SDLK_DOWN:  // (headings too: Enter runs what is under one)
            if (n) u.sel = (u.sel + (k.key == SDLK_UP ? n - 1 : 1)) % n;
            break;
        case SDLK_PAGEUP: u.sel = u.sel > std::max(1u, u.body) ? u.sel - std::max(1u, u.body) : 0; break;
        case SDLK_PAGEDOWN: u.sel = n ? std::min(n - 1, u.sel + std::max(1u, u.body)) : 0; break;
        case SDLK_HOME: u.sel = 0; break;
        case SDLK_END: u.sel = n ? n - 1 : 0; break;
        case SDLK_LEFT:  // a heading shut; on a test, to its heading
        case SDLK_RIGHT:  // a heading opened
            if (u.sel >= n || u.rows[u.sel].file >= 0) break;
            if (u.rows[u.sel].test < 0) {
                if (k.key == SDLK_LEFT) u.shut.insert(u.rows[u.sel].key);
                else u.shut.erase(u.rows[u.sel].key);
            } else if (k.key == SDLK_LEFT) {
                for (u32 h = u.sel; h-- > 0;)
                    if (u.rows[h].test < 0 && u.rows[h].file < 0 && u.rows[h].level < u.rows[u.sel].level) {
                        u.sel = h;
                        break;
                    }
            }
            break;
        case SDLK_SLASH:  // the tests whose name has what is typed
            status_.ask("Show the tests whose name has (nothing: all)", u.shown.text, [this](const std::string& typed) {
                const size_t from = typed.find_first_not_of(" \t"), to = typed.find_last_not_of(" \t");
                testui_->shown.text = from == std::string::npos ? std::string() : typed.substr(from, to - from + 1);
                testui_->sel = 0;
                ++gen_;
                status_.redraw();
            });
            break;
        case SDLK_N:  // with Shift: only those not run (again: all)
            if (!(k.mod & SDL_KMOD_SHIFT)) return false;
            only(TestShown::kNotRun);
            break;
        case SDLK_P:  // with Shift: only those that passed
            if (!(k.mod & SDL_KMOD_SHIFT)) return false;
            only(TestShown::kPassed);
            break;
        case SDLK_L:  // with Shift: only the flaky ones
            if (!(k.mod & SDL_KMOD_SHIFT)) return false;
            only(TestShown::kFlaky);
            break;
        case SDLK_ESCAPE:  // filtered: all shown again
            if (!u.shown.filtered()) return false;
            u.shown = {};
            break;
        case SDLK_S:  // the run stopped (again: killed); with Shift, the slowest first (again: as listed)
            if (k.mod & SDL_KMOD_SHIFT) {
                u.shown.slowest = !u.shown.slowest;
                u.sel = u.top = 0, u.moved = false;
                break;
            }
            if (!u.running) {
                status_.notify("No tests are running");
                break;
            }
            if (hardware_->running()) hardware_->stop();
            else terms_.term_stop(u.term, u.stopping);
            u.stopping = true;
            break;
        case SDLK_RETURN:
        case SDLK_KP_ENTER:
            if (u.sel < n) row_open(u.sel);
            break;
        case SDLK_C: run({}, true); break;
        case SDLK_A: run({}); break;
        case SDLK_F:  // the failed run again; with Shift, only those shown (again: all)
            if (k.mod & SDL_KMOD_SHIFT) only(TestShown::kFailed);
            else run_failed();
            break;
        case SDLK_D:
            if (u.sel < n && u.rows[u.sel].test >= 0) debug(static_cast<size_t>(u.rows[u.sel].test));
            break;
        case SDLK_W:
            if (u.sel < n && u.rows[u.sel].test >= 0) waves(static_cast<size_t>(u.rows[u.sel].test));
            break;
        case SDLK_V:  // (its failure: matlab.unittest's Actual and Expected and their differences; else the values compared, as a diff)
            if (u.sel < n && u.rows[u.sel].test >= 0) {
                const size_t i = static_cast<size_t>(u.rows[u.sel].test);
                const TestCase& t = u.tests[i];
                MatlabDiff md;
                if (t.result == TestCase::kFailed && matlab_test_diff(t.failure_text.empty() ? t.message : t.failure_text, &md)) matlab_.matlab_test_diff_show(t.name, t.failure_text.empty() ? t.message : t.failure_text);
                else failure_show(i, true);
            }
            break;
        case SDLK_U:  // (with Shift: many at once)
            if (k.mod & SDL_KMOD_SHIFT) stress(true);
            else until_fails(0, true);
            break;
        case SDLK_O: failure_line(true); break;
        case SDLK_M: hardware_show(); break;
        case SDLK_R: property_replay(k.mod & SDL_KMOD_SHIFT, true); break;  // (a property's failing case; with Shift, in the debugger)
        case SDLK_E: golden_review(row_tests(u.sel)); break;  // (the expected files of those that failed)
        default: return false;
    }
    ++gen_;
    status_.redraw();
    return true;
}

void TestsFeature::tests_changed() {
    if (!testui_) return;  // (init.lua's blit.tests.add runs before the Tests tab is made)
    TestUi& u = *testui_;
    if (u.looked && !u.looking) find();
}

// A test's waves: its counterexample (a formal run's), the cursor at its
// end, the step that failed, or what its tool says a trace shows first (one
// chosen, where the run left several); else the dump its last run wrote, under the
// folder it ran in (one whose path names the test first: VUnit's own
// folder for each test).
void TestsFeature::waves(size_t i) {
    TestUi& u = *testui_;
    if (i >= u.tests.size()) return;
    const TestCase& t = u.tests[i];
    if (!t.waves.empty()) {
        auto show = [this, tool = formal_tool(t.cwd)](const std::string& path) {
            panels_.show_waves(path, true, true);
            Doc* const d = docs_.front_doc();
            if (!d || !d->wave) return;
            if (tool && tool->first) hdl_tools_.wave_first_rows(*d->wave, tool->first);
            else WaveTabs::cursor_to_end(*d->wave);
        };
        if (const auto many = u.traces.find(t.id); many != u.traces.end()) {
            std::vector<std::string> items;
            for (const auto& [name, path] : many->second) items.push_back(name);
            status_.choose("Which difference of " + t.name + "?", std::move(items), [show, traces = many->second](int k) {
                if (k >= 0 && static_cast<size_t>(k) < traces.size()) show(traces[static_cast<size_t>(k)].second);
            });
            return;
        }
        show(t.waves);
        return;
    }
    if (t.runner == TestCase::kFormal) return status_.notify(t.result == TestCase::kPassed ? "Passed: no counterexample" : "No counterexample: " + t.name + (t.result == TestCase::kNotRun ? " has not run" : " wrote no trace"));
    if (!u.started) return status_.notify("No waves yet: run the tests first");
    const std::string dir = t.runner == TestCase::kHdl ? t.dir : u.root;
    const i64 ago = std::max<i64>(0, now_seconds() - u.started);
    const auto show = [this, dir, id = t.id, name = t.name](const std::vector<SimDump>& found) {
        if (found.empty()) return status_.notify("No waves were written by the last run (a .vcd or .fst under " + dir.substr(dir.rfind('/') + 1) + ")");
        const auto named = std::ranges::find_if(found, [&](const SimDump& d) { return d.path.find(id) != std::string::npos || d.path.find(name) != std::string::npos; });
        const SimDump& d = named != found.end() ? *named : found.front();
        panels_.show_waves(d.path.starts_with('/') || is_remote(d.path) ? d.path : dir + "/" + d.path, true, true);
    };
    if (!is_remote(dir)) return show(files_written_here(dir, u.started - 2, is_wave_file));
    tasks_.remote_errand([this, dir, ago, show](std::stop_token stop) -> std::function<void()> {
        std::string out;
        const bool ran = fs_run(dir, files_written_command(ago, {"*.vcd", "*.fst"}), &out, 20'000, stop);
        return [this, dir, show, found = ran ? sim_find_read(out, ago) : std::vector<SimDump>{}] {
            if (testui_->root == dir || dir.starts_with(testui_->root + "/")) show(found);  // (not over another project)
        };
    });
}

void TestsFeature::waves_chosen() {
    TestUi& u = *testui_;
    if (u.sel < u.rows.size() && u.rows[u.sel].test >= 0) return waves(static_cast<size_t>(u.rows[u.sel].test));
    for (size_t i = 0; i < u.tests.size(); ++i)
        if (u.tests[i].result == TestCase::kFailed) return waves(i);
    status_.notify(u.tests.empty() ? "No tests found" : "No test chosen in the Tests tab");
}

// For the tests: the tests found, by group, and how each went.
std::string TestsFeature::dump(const std::string& how) {
    TestUi& u = *testui_;
    if (how.starts_with("twice:")) {
        SDL_MouseButtonEvent b{};
        b.button = SDL_BUTTON_LEFT, b.clicks = 2;
        panel_click(static_cast<int>(u.list_y) + std::atoi(how.c_str() + 6) - static_cast<int>(u.top), 0, b);
    }
    if (how.starts_with("live:")) {  // (as the run goes on: N tests marked, its end not waited for)
        const size_t want = static_cast<size_t>(std::atoi(how.c_str() + 5));
        auto marked = [&] { return static_cast<size_t>(std::ranges::count_if(u.tests, [](const TestCase& t) { return t.result != TestCase::kNotRun; })); };
        tasks_.settle_until([&] { return marked() >= want || (!u.running && !u.reading && !build_.build_first_busy() && u.looked); }, 30'000);
        std::string out = u.running ? "running:" : "ended:";
        for (const TestCase& t : u.tests)
            if (t.result != TestCase::kNotRun)
                out += std::string(" ") + (t.result == TestCase::kPassed ? "+" : t.result == TestCase::kFailed ? "x" : "-") + t.name + (t.fail_line ? "@" + t.fail_path.substr(t.fail_path.rfind('/') + 1) + ":" + std::to_string(t.fail_line) : "") + (t.result == TestCase::kFailed && !t.message.empty() ? " (" + t.message + ")" : "");
        return out;
    }
    if (how == "stats") {  // (each test's property-based cases, as Hypothesis's observability counted them)
        dump();
        std::string out;
        for (const TestCase& t : u.tests)
            if (!t.stats.empty()) out += (out.empty() ? "" : " | ") + t.name + ": " + t.stats;
        return out.empty() ? "none" : out;
    }
    if (how.starts_with("drawn:")) {  // (the tests' rows as a tab of so many columns draws them)
        TextBox box;
        box.resize(static_cast<u32>(std::atoi(how.c_str() + 6)), 40);
        panel_draw(box, false);
        std::string out;
        for (const std::string& r : u.drawn) out += (out.empty() ? "" : " ;; ") + r;
        return out;
    }
    if (how == "rows") {  // (the tab's rows as last drawn: a level two spaces in)
        std::string out;
        for (const TestUi::Row& r : u.rows) {
            if (r.file >= 0) continue;
            out += (out.empty() ? "" : " | ") + std::string(2 * r.level, ' ');
            if (r.test < 0) {
                out += r.group + " " + std::to_string(r.count);
                continue;
            }
            const TestCase& t = u.tests[static_cast<size_t>(r.test)];
            out += std::string(t.result == TestCase::kPassed ? "+" : t.result == TestCase::kFailed ? "x" : t.result == TestCase::kSkipped ? "-" : ".") + t.name;
        }
        return out;
    }
    // (A look under way for another folder, waited for, then the folder's.)
    for (int round = 0; round < 2 && (round == 0 || tests_stale()); ++round) {
        if (tests_stale()) find();
        hardware_changed();
        // (Finding them, the build before them, what is asked on another
        // machine, and running them, waited for: 60 s at most.)
        tasks_.settle_until(
            [&] {
                if (u.running && !hardware_->running()) {  // (its end: its reports read)
                    build_.build_wait();
                    ended(u.term);
                }
                return !(u.looking || u.running || u.preparing || u.reading || !checks_->idle() || !golden_->idle() || stress_->busy() || build_.build_first_busy());
            },
            60'000);
    }
    if (u.tests.empty()) return u.note.empty() ? "none" : u.note;
    std::string here;  // (the marks in the file in front: line from 1, and how its test went)
    for (const auto& [l, i] : defs(*docs_.front_doc())) {
        if (i < 0) continue;
        const TestCase& t = u.tests[static_cast<size_t>(i)];
        here += " " + std::to_string(l + 1) + (t.result == TestCase::kPassed ? "+" : t.result == TestCase::kFailed ? "x" : ".");
    }
    std::string out, group;
    for (const TestCase& t : u.tests) {
        if (t.group != group) out += (out.empty() ? "" : " | ") + (group = t.group) + ":";
        const char* mark = t.result == TestCase::kPassed ? "+" : t.result == TestCase::kFailed ? "x" : t.result == TestCase::kSkipped ? "-" : ".";
        out += std::string(" ") + mark + t.name;
        if (how == "said" && !t.message.empty()) out += " (" + t.message + ")";
    }
    if (!u.missing.empty()) out = u.missing + " | " + out;
    return here.empty() ? out : out + " | here:" + here;
}

// ------------------------------------------------- each test alone, with coverage

namespace {
bool covers(const TestCase& t) { return t.runner == TestCase::kCTest || t.runner == TestCase::kFramework || t.runner == TestCase::kPytest || t.runner == TestCase::kSuite; }
std::string two(double v) {
    char b[16];
    std::snprintf(b, sizeof b, "%.2f", v);
    return b;
}
}  // namespace

void TestsFeature::each(std::vector<size_t> which, std::function<void()> done) {
    TestUi& u = *testui_;
    TestUi::Each e;
    e.total = which.size();
    e.queue = test_keys(u.tests, which);
    std::ranges::reverse(e.queue);
    e.done = std::move(done);
    u.each = std::move(e);
    each_next();
}

// A run of the chain has ended (or none has started): what it ran kept,
// and the next run alone; none left, what was asked done with them.
void TestsFeature::each_next() {
    TestUi& u = *testui_;
    if (!u.each) return;
    TestUi::Each& e = *u.each;
    if (const std::vector<size_t> ran = tests_of_keys(u.tests, {e.current}); !e.current.empty() && !ran.empty()) {
        SpectrumRun r;
        r.id = u.tests[ran[0]].name;
        r.failed = u.tests[ran[0]].result == TestCase::kFailed;
        r.cov = std::move(u.coverage);
        u.coverage.clear();
        u.cov_files.clear();
        e.ran.push_back(std::move(r));
    }
    e.current.clear();
    while (!e.queue.empty()) {
        const std::string key = std::move(e.queue.back());
        e.queue.pop_back();
        const std::vector<size_t> at = tests_of_keys(u.tests, {key});
        if (at.empty()) continue;
        const size_t i = at[0];
        e.current = key;
        u.tests[i].result = TestCase::kNotRun;  // (as this run alone says)
        run({i}, true);
        status_.notify("Running each test alone with coverage: " + std::to_string(e.ran.size() + 1) + " of " + std::to_string(e.total) + " (" + u.tests[i].name + ")");
        return;
    }
    auto done = std::move(e.done);
    if (done) done();
    u.each.reset();
    ++gen_;
    status_.redraw();
}

// "Locate the fault": each of the tests (CTest's, pytest's, a test
// program's own: those that can be run with coverage) run alone, and each
// line scored as the failing ones ran it and the passing ones did not.
void TestsFeature::locate_fault() {
    TestUi& u = *testui_;
    if (tests_unready()) {
        find();
        return status_.notify("Looking for the tests\xE2\x80\xA6 (ask again once they are found)");
    }
    if (u.each && (u.running || build_.build_first_busy())) return status_.notify("Tests are being run one by one already");
    u.each.reset();
    if (u.running) return status_.notify("Tests are running: ask again once they end");
    std::vector<size_t> which;
    for (size_t i = 0; i < u.tests.size(); ++i)
        if (covers(u.tests[i])) which.push_back(i);
    if (which.empty()) return status_.notify("Locating a fault runs CTest's, pytest's or a test program's own tests one at a time with coverage: there are none here");
    constexpr size_t kMost = 200;  // (each run alone: more would take long)
    size_t left = 0;
    if (which.size() > kMost) {  // (those that failed last first)
        std::ranges::stable_partition(which, [&](size_t i) { return u.tests[i].result == TestCase::kFailed; });
        left = which.size() - kMost;
        which.resize(kMost);
    }
    each(std::move(which), [this, left] {
        TestUi& v = *testui_;
        const std::vector<SpectrumRun>& ran = v.each->ran;
        const u32 failing = static_cast<u32>(std::ranges::count_if(ran, &SpectrumRun::failed));
        const u32 passing = static_cast<u32>(ran.size()) - failing;
        const std::string of = std::to_string(ran.size()) + " tests" + (left ? " (" + std::to_string(left) + " more left out)" : "");
        if (!failing) return status_.notify("All " + of + " passed when run alone: no failure to locate");
        if (std::ranges::all_of(ran, [](const SpectrumRun& r) { return r.cov.empty(); }))
            return status_.notify("No coverage was recorded (built with --coverage, or coverage.py installed?): a fault is located by what each test ran");
        v.located = ochiai(ran);
        v.coverage.clear();
        v.cov_files.clear();
        if (v.located.empty()) {  // (only what passed wrote its coverage: a crash, or _exit, ends a program before it does)
            v.cov_shown = false;
            return status_.notify("The failing " + std::string(failing == 1 ? "test" : "tests") + " recorded no coverage (ended by a signal, or by _exit?): a fault is located by what each test ran", 1);
        }
        const double top = v.located[0].score;
        for (const Suspect& s : v.located) {
            const u8 level = s.score >= top * 0.95 ? 3 : s.score >= top * 0.7 ? 2 : s.score >= top * 0.4 ? 1 : 0;
            if (!level) continue;
            FileCoverage& c = v.coverage[s.path];
            c.hit.push_back(s.line);
            c.heat.push_back(level);
        }
        for (auto& [path, c] : v.coverage) {
            std::vector<std::pair<u32, u8>> by;
            for (size_t k = 0; k < c.hit.size(); ++k) by.emplace_back(c.hit[k], c.heat[k]);
            std::ranges::sort(by);
            for (size_t k = 0; k < by.size(); ++k) c.hit[k] = by[k].first, c.heat[k] = by[k].second;
            v.cov_files.push_back(path);
        }
        std::ranges::sort(v.cov_files);
        v.cov_shown = !v.coverage.empty();
        std::vector<ResultHit> hits;
        for (size_t k = 0; k < v.located.size() && k < 10; ++k) {
            const Suspect& s = v.located[k];
            ResultHit h;
            h.path = s.path;
            h.line = s.line - 1;
            h.label = two(s.score) + ": run by " + std::to_string(s.failed) + " of " + std::to_string(failing) + " failing, " + std::to_string(s.passed) + " of " + std::to_string(passing) + " passing";
            h.severity = k == 0 || s.score >= top * 0.95 ? 1 : 2;
            hits.push_back(std::move(h));
        }
        views_.results_show("Most suspect lines", std::move(hits));
        const Suspect& best = v.located.front();
        status_.notify("From " + of + ", " + std::to_string(failing) + " failing: most suspect " + best.path.substr(best.path.rfind('/') + 1) + ":" + std::to_string(best.line) + " (" + two(best.score) +
                   "); the line numbers show how suspect each line is");
    });
}

// "Lines only this test runs": the test at the cursor (or chosen in the
// Tests tab) and another, or all the others, each run alone; the lines the
// first ran and they did not, the code of its feature.
void TestsFeature::feature_lines() {
    TestUi& u = *testui_;
    if (tests_unready()) {
        find();
        return status_.notify("Looking for the tests\xE2\x80\xA6 (ask again once they are found)");
    }
    if (u.each && (u.running || build_.build_first_busy())) return status_.notify("Tests are being run one by one already");
    u.each.reset();
    if (u.running) return status_.notify("Tests are running: ask again once they end");
    size_t one = ~size_t{0};
    for (const size_t i : at_cursor())
        if (covers(u.tests[i])) {
            one = i;
            break;
        }
    if (one == ~size_t{0} && u.sel < u.rows.size() && u.rows[u.sel].test >= 0 && covers(u.tests[static_cast<size_t>(u.rows[u.sel].test)])) one = static_cast<size_t>(u.rows[u.sel].test);
    if (one == ~size_t{0}) return status_.notify("Put the cursor in a test (CTest's, pytest's, a test program's own), or choose one in the Tests tab");
    std::vector<size_t> others;
    std::vector<std::string> items{"All the other tests"};
    for (size_t i = 0; i < u.tests.size(); ++i)
        if (i != one && covers(u.tests[i])) others.push_back(i), items.push_back(u.tests[i].group + " \xC2\xB7 " + u.tests[i].name);
    if (others.empty()) return status_.notify("There is no other test to compare it with");
    status_.choose("What " + u.tests[one].name + " runs and which do not?", std::move(items), [this, one, others](int k) {
        if (k < 0) return;
        std::vector<size_t> which{one};
        if (k == 0) which.insert(which.end(), others.begin(), others.end());
        else if (static_cast<size_t>(k - 1) < others.size()) which.push_back(others[static_cast<size_t>(k - 1)]);
        const std::string name = testui_->tests[one].name;
        each(std::move(which), [this, name] {
            TestUi& v = *testui_;
            const std::vector<SpectrumRun>& ran = v.each->ran;
            if (ran.empty()) return;
            if (ran.front().cov.empty()) return status_.notify("No coverage was recorded for " + name + " (built with --coverage, or coverage.py installed?)");
            std::vector<const SpectrumRun*> rest;
            for (size_t i = 1; i < ran.size(); ++i) rest.push_back(&ran[i]);
            const auto only = lines_only_in(ran.front(), rest);
            v.coverage.clear();
            v.cov_files.clear();
            v.located.clear();
            std::vector<ResultHit> hits;
            size_t n = 0;
            for (const auto& [path, lines] : only) {
                FileCoverage& c = v.coverage[path];
                c.hit = lines;
                c.heat.assign(lines.size(), 4);
                v.cov_files.push_back(path);
                n += lines.size();
                for (const u32 l : lines)
                    if (hits.size() < 500) hits.push_back({path, l - 1, 0, 0, {}, {}, 0});
            }
            v.cov_shown = !v.coverage.empty();
            const std::string against = ran.size() == 2 ? ran[1].id : "the " + std::to_string(ran.size() - 1) + " other tests";
            if (!n) return status_.notify(name + " runs no line that " + against + " do" + (ran.size() == 2 ? "es" : "") + " not");
            views_.results_show("Lines only " + name + " runs", std::move(hits));
            status_.notify(std::to_string(n) + " lines in " + std::to_string(only.size()) + (only.size() == 1 ? " file" : " files") + " that " + name + " runs and " + against + " do" + (ran.size() == 2 ? "es" : "") + " not");
        });
    });
}

// For the tests: the fault last located, its five most suspect lines.
std::string TestsFeature::located_dump() {
    TestUi& u = *testui_;
    if (u.located.empty()) return "none";
    std::string out;
    for (size_t k = 0; k < u.located.size() && k < 5; ++k) {
        const Suspect& s = u.located[k];
        out += (out.empty() ? "" : " | ") + s.path.substr(s.path.rfind('/') + 1) + ":" + std::to_string(s.line) + " " + two(s.score) + " (" + std::to_string(s.failed) + "f " + std::to_string(s.passed) + "p)";
    }
    return out;
}

// ------------------------------------------------- Hypothesis's observations

void TestsFeature::take_hypothesis(std::vector<HypoStats> stats) {
    TestUi& u = *testui_;
    for (const HypoStats& h : stats)
        for (TestCase& t : u.tests)
            if (t.runner == TestCase::kPytest && (t.id == h.property || h.property.ends_with("/" + t.id) || t.id.ends_with("/" + h.property))) t.stats = hypo_summary(h);
    // (Kept with those from before that this run did not run.)
    for (HypoStats& h : stats) {
        const auto it = std::ranges::find(u.hypo, h.property, &HypoStats::property);
        if (it != u.hypo.end()) *it = std::move(h);
        else u.hypo.push_back(std::move(h));
    }
    ++gen_;
    status_.redraw();
}

// "Show the property-based tests' statistics": each property's cases, as
// Hypothesis's observability counted them in the last runs.
void TestsFeature::hypothesis_show() {
    TestUi& u = *testui_;
    if (u.hypo.empty())
        return status_.notify(workspace_.config().test_hypothesis ? "No property-based test has run: Hypothesis's tests, run from the Tests tab, are counted" : "blit.opt.test.hypothesis_stats is off");
    std::string md = "# Property-based tests\n\nAs Hypothesis's observability counted each property's cases in its last run from the Tests tab.\n\n";
    md += "| Property | Cases | Unique | Passed | Gave up | Failed | Time |\n|---|---:|---:|---:|---:|---:|---:|\n";
    auto pct = [](u32 a, u32 b) { return b ? std::to_string(static_cast<int>(100.0 * a / b + 0.5)) + "%" : std::string("-"); };
    for (const HypoStats& h : u.hypo)
        md += "| `" + h.property + "` | " + std::to_string(h.cases) + " | " + std::to_string(h.unique) + " | " + std::to_string(h.passed) + " | " + std::to_string(h.gave_up) + " | " + std::to_string(h.failed) + " | " +
              std::to_string(static_cast<int>(h.seconds * 1000 + 0.5)) + " ms |\n";
    for (const HypoStats& h : u.hypo) {
        md += "\n## `" + h.property + "`\n\n" + hypo_summary(h) + ".";
        if (!h.phases.empty()) {
            md += " By phase:";
            for (size_t k = 0; k < h.phases.size(); ++k) md += std::string(k ? "," : "") + " " + h.phases[k].first + " " + std::to_string(h.phases[k].second);
            md += ".";
        }
        md += "\n";
        // (What to look at: cases thrown away, the same case again and again.)
        if (h.cases && h.gave_up * 10 > h.cases)
            md += "\n> **" + pct(h.gave_up, h.cases) + " of the cases gave up** (`assume()` or `.filter()` turned them away): a strategy that makes valid cases directly tests more.\n";
        if (h.cases >= 10 && h.unique * 10 < h.cases * 9) md += "\n> **Only " + std::to_string(h.unique) + " of " + std::to_string(h.cases) + " cases differ**: the strategy has few values to choose from.\n";
        if (!h.events.empty()) {
            md += "\n| Event | Cases | |\n|---|---:|---|\n";
            for (const auto& [e, n] : h.events) {
                const int bar = h.cases ? static_cast<int>(20.0 * n / h.cases + 0.5) : 0;
                std::string bars;
                for (int b = 0; b < bar; ++b) bars += "\xE2\x96\x88";
                md += "| " + e + " | " + std::to_string(n) + " (" + pct(n, h.cases) + ") | " + bars + " |\n";
            }
        }
        if (!h.targets.empty()) {
            md += "\n| Target | Highest |\n|---|---:|\n";
            for (const auto& [l, v] : h.targets) md += "| " + l + " | " + two(v) + " |\n";
        }
        if (!h.predicates.empty()) {
            md += "\n| Assumption | Held | Did not |\n|---|---:|---:|\n";
            for (const HypoStats::Pred& p : h.predicates) md += "| " + p.what + " | " + std::to_string(p.satisfied) + " | " + std::to_string(p.unsatisfied) + " |\n";
        }
    }
    const std::string dir = project_state(u.root, "tests");
    std::string err;
    if (!fs_mkdirs(dir, &err)) return status_.notify("Could not make " + dir + ": " + err, 1);
    const std::string path = dir + "/property-tests.md";
    if (!fs_write(path, md, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
    if (!panels_.open_report(path, nullptr)) return;
}

// The test whose failing case is meant: the one at the cursor (or chosen in
// the tab), else the only one that has any.
i64 TestsFeature::property_meant(bool in_tab) {
    TestUi& u = *testui_;
    if (u.running || u.preparing || u.reading) return status_.notify("Tests are running: ask again once they have ended", 1), -1;
    if (tests_unready()) {
        find();
        return status_.notify("Looking for the tests\xE2\x80\xA6 (ask again once they are found)"), -1;
    }
    const std::vector<size_t> which = meant(in_tab);
    for (const size_t i : which)
        if (props_->cases(u.tests[i])) return static_cast<i64>(i);
    i64 only = -1;
    for (size_t i = 0; i < u.tests.size() && !in_tab; ++i)
        if (props_->cases(u.tests[i])) {
            if (only >= 0) return status_.notify("Several tests have a failing case: put the cursor on one, or choose it in the Tests tab"), -1;
            only = static_cast<i64>(i);
        }
    if (only >= 0) return only;
    if (!which.empty()) return props_->choose(u.tests[which[0]], {}), -1;  // (which says why)
    return status_.notify("No property-based test has failed: Hypothesis's and RapidCheck's, run from the Tests tab, name the case they fail on"), -1;
}

// "Replay the failing case": the test run on that case alone, which its
// library makes the same each time; or debugged on it.
void TestsFeature::property_replay(bool debugged, bool in_tab) {
    const i64 i = property_meant(in_tab);
    if (i < 0) return;
    const TestCase& t = testui_->tests[static_cast<size_t>(i)];
    props_->choose(t, [this, id = t.id, name = t.name, message = props_->cases(t)->size() == 1 ? t.message : std::string(), debugged](PropCase c) {
        TestUi& u = *testui_;
        const auto at = std::ranges::find(u.tests, id, &TestCase::id);
        if (at == u.tests.end()) return status_.notify(name + " is no longer among the tests");
        if (c.token.empty() && c.seed.empty())
            return status_.notify(c.written ? "This case is in the test's file: every run of " + name + " tries it first" : name + "'s output does not say how to replay this case: run the test again from the Tests tab", c.written ? 0 : 1);
        if (at->runner == TestCase::kPytest && u.unittest) return status_.notify("Replaying a case takes pytest, which " + name + "'s Python does not have", 1);
        const size_t which = static_cast<size_t>(at - u.tests.begin());
        PropReplay given = (c.library ? c.library : &prop_libraries()[0])->replay(c);
        if (!debugged) return run({which}, false, {}, std::make_shared<const PropReplaying>(PropReplaying{id, message, std::move(c), std::move(given)}));
        TestSeed seed;
        seed.env = std::move(given.env);
        seed.module = "blit_replay";
        seed.pytest = std::move(given.pytest);
        if (at->runner == TestCase::kPytest) {
            seed.plugin = test_tmp(u.root);
            if (seed.plugin.empty()) return status_.notify("Nowhere to write the plugin that replays the case (not connected?)", 1);
            seed.plugin += "/blit-pytest-" + std::to_string(::getpid());
            if (!u.plugins.contains(seed.plugin) && !is_remote(u.root)) u.plugins[seed.plugin] = plugins_write(seed.plugin);
            if (!u.plugins[seed.plugin]) return status_.notify("Replay the case once first: that writes the plugin the debugger's run needs", 1);
        }
        debug(which, &seed);
    });
}

void TestsFeature::property_save() {
    const i64 i = property_meant(false);
    if (i < 0) return;
    const TestCase t = testui_->tests[static_cast<size_t>(i)];
    props_->choose(t, [this, t](PropCase c) { props_->save(testui_->root, t, c); });
}

// "Show the tests' fixtures": the last run's, with what each cost; before
// any run, as pytest lists them.
void TestsFeature::fixtures_show() {
    TestUi& u = *testui_;
    if (tests_unready()) {
        find();
        return status_.notify("Looking for the tests\xE2\x80\xA6 (ask again once they are found)");
    }
    std::string dir = test_tmp(u.root);
    if (dir.empty()) return status_.notify("Nowhere to write the list of fixtures (not connected?)", 1);
    dir += "/blit-fixtures-" + std::to_string(::getpid());
    std::string collect;
    if (!u.unittest && std::ranges::any_of(u.tests, [](const TestCase& t) { return t.runner == TestCase::kPytest; }))
        collect = project_env_exports(project_env(u.root).vars) + "BLIT_FIXTURES=" + sh_word(on_host(dir + "/fixtures.json")) + " PYTHONPATH=" + sh_word(on_host(dir)) + "\"${PYTHONPATH:+:$PYTHONPATH}\" " +
                  u.pytest() + " --collect-only -q -p blit_fixtures >/dev/null 2>&1";
    props_->fixtures_show(u.root, u.tests, collect, dir);
}

void TestsFeature::fixtures_settle() {
    tasks_.settle_until([&] { return !props_->busy(); }, 60'000);
}

// ------------------------------------------------- a failure made smaller

namespace {
std::string leaf_of(const std::string& path) { return std::string(path_base(path)); }
// Delta debugging over a file's lines (Zeller's ddmin, its complements):
// a chunk taken away while the file still fails the same way (the
// interestingness script exits 0); the file put back as it was, whatever
// happens, and what is left written beside it, FILE.reduced.
constexpr const char* kDdmin = R"PY(import os, shutil, signal, subprocess, sys, time

path, script = sys.argv[1], sys.argv[2]
backup = path + ".blit-orig"
shutil.copyfile(path, backup)
with open(path, "rb") as f:
    lines = f.read().splitlines(keepends=True)
first = len(lines)
tests = 0


def stop(*_):
    raise SystemExit(130)


signal.signal(signal.SIGTERM, stop)
signal.signal(signal.SIGHUP, stop)


def put(data):
    # (A new file in its place, not the file written where it is: an
    # editor that has it open keeps the text it read.)
    tmp = path + ".blit-try"
    with open(tmp, "wb") as f:
        f.write(data)
    shutil.copymode(backup, tmp)
    os.replace(tmp, path)


# (How long one try may take: ten times what the file as it was took, and at
# least a minute, as a build in it can have more to do. One that goes on
# longer, a loop that lost its end, is stopped, and is not that failure.)
limit = None


def interesting(ls):
    global tests, limit
    tests += 1
    put(b"".join(ls))
    began = time.monotonic()
    p = subprocess.Popen(["sh", script], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    try:
        status = p.wait(limit)
    except subprocess.TimeoutExpired:
        print("blit: a try stopped after %g s" % limit, flush=True)
        status = 1
    finally:
        if p.poll() is None:  # (with all it started: in a session of its own, where ^C is not sent to it)
            os.killpg(p.pid, signal.SIGKILL)
            p.wait()
    if limit is None:
        limit = float(os.environ.get("BLIT_REDUCE_LIMIT") or max(60, 10 * (time.monotonic() - began)))
    return status == 0


try:
    if not interesting(lines):
        print("blit: the file as it is does not fail that way: nothing to reduce")
        sys.exit(2)
    n = 2
    while len(lines) >= 2:
        size = -(-len(lines) // n)
        chunks = [lines[i:i + size] for i in range(0, len(lines), size)]
        for i in range(len(chunks)):
            rest = [l for k, c in enumerate(chunks) if k != i for l in c]
            if interesting(rest):
                lines = rest
                n = max(n - 1, 2)
                print("blit: %d lines (%d tests)" % (len(lines), tests), flush=True)
                break
        else:
            if n >= len(lines):
                break
            n = min(n * 2, len(lines))
    with open(path + ".reduced", "wb") as f:
        f.write(b"".join(lines))
    print("blit: reduced from %d lines to %d, in %d tests: %s.reduced" % (first, len(lines), tests, os.path.basename(path)))
finally:
    with open(backup, "rb") as f:
        put(f.read())
    os.remove(backup)
)PY";
}  // namespace

// "Reduce this failure…": the file in front made as small as it can be
// while a command still fails with the same text in its output. The
// command and the text asked for (from the failed test: its command, its
// message); C-Vise for C and C++ and sv-bugpoint for SystemVerilog where
// installed, else delta debugging over its lines. The file is put back
// as it was; what is left, FILE.reduced, shown against it.
void TestsFeature::reduce() {
    const Doc& d = *docs_.front_doc();
    if (d.ed.path.empty() || d.read_only) return status_.notify("Reduce a failure: open the file to make smaller (the source the failure needs)");
    if (d.ed.modified()) return status_.notify("Save the file first: the reduction works on it as saved");
    const std::string path = full_path(d.ed.path);
    if (is_remote(path)) return status_.notify("Reducing a failure works on this machine's files");
    TestUi& u = *testui_;
    // (The command: the failed test's; its message, the text to keep.)
    const TestCase* t = nullptr;
    for (const size_t i : at_cursor())
        if (u.tests[i].result == TestCase::kFailed) t = &u.tests[i];
    if (!t && u.sel < u.rows.size() && u.rows[u.sel].test >= 0 && u.tests[static_cast<size_t>(u.rows[u.sel].test)].result == TestCase::kFailed) t = &u.tests[static_cast<size_t>(u.rows[u.sel].test)];
    if (!t)
        for (const TestCase& c : u.tests)
            if (c.result == TestCase::kFailed) {
                t = &c;
                break;
            }
    std::string cmd, text;
    if (t && t->runner == TestCase::kPytest && u.unittest) cmd = u.python + " -m unittest " + sh_word(pytest_junit_name(t->id));
    else if (t && t->runner == TestCase::kPytest) cmd = u.pytest() + " -x -q -p no:cacheprovider " + sh_word(t->id);
    else if (t && t->runner == TestCase::kCTest) cmd = "cmake --build " + sh_word(t->dir) + " && ctest --test-dir " + sh_word(t->dir) + " --output-on-failure -R " + sh_word("^" + exactly(t->id) + "$");
    if (t) {
        text = t->message.substr(0, t->message.find('\n'));
        if (text.size() > 60) text.resize(60);
    }
    const std::string root = u.root.empty() ? path.substr(0, path.rfind('/')) : u.root;
    status_.ask("The command that fails (run in " + leaf_of(root) + ")", cmd, [this, path, root, text](const std::string& command) {
        if (command.empty()) return;
        status_.ask("Text its output has when it fails the same way (none: any failure)", text, [this, path, root, command](const std::string& keep) -> std::string {
            // (One of its own, not blit's for this run: the file as it was is
            // in it, for the script to put back, also once blit has quit.)
            std::string err;
            const std::string dir = private_tmp_new("reduce", &err);
            if (dir.empty()) return status_.notify("Could not make a folder for the reduction: " + err, 1), std::string();
            // Interesting: the command fails, and says the text.
            std::string check = "#!/bin/sh\ncd " + sh_word(root) + " || exit 1\nout=$( (" + command + ") 2>&1 ) && exit 1\n";
            check += keep.empty() ? "exit 0\n" : "case $out in *" + sh_word(keep) + "*) exit 0 ;; esac\nexit 1\n";
            const std::string interesting = dir + "/interesting.sh", ddmin = dir + "/ddmin.py";
            // (Those tools try each candidate where they keep it: copied over the file first.)
            const std::string copied = dir + "/candidate.sh";
            // (Each put in a new file moved into the file's place, never written where it is.)
            const std::string tmp = sh_word(path + ".blit-try");
            const std::string cand = "#!/bin/sh\ncp -p \"${1:-$PWD/" + leaf_of(path) + "}\" " + tmp + " && mv -f " + tmp + " " + sh_word(path) + " && exec $(command -v timeout >/dev/null 2>&1 && echo timeout 300) sh " + sh_word(interesting) + "\n";  // (one that never ends: C-Vise's own limit, which sv-bugpoint has not)
            if (!fs_write(interesting, check, &err) || !fs_write(ddmin, kDdmin, &err) || !fs_write(copied, cand, &err)) return status_.notify("Could not write the reduction's scripts: " + err, 1), std::string();
            ::chmod(interesting.c_str(), 0755);
            ::chmod(copied.c_str(), 0755);
            const std::string ext = path.substr(path.rfind('.') + 1);
            const bool c_like = ext == "c" || ext == "cc" || ext == "cpp" || ext == "cxx" || ext == "h" || ext == "hpp" || ext == "hh";
            const bool sv = ext == "sv" || ext == "v" || ext == "svh";
            const std::string f = sh_word(path), back = sh_word(dir + "/original"), work = sh_word(dir + "/work"), out = sh_word(path + ".reduced");
            const std::string py = "python3 " + sh_word(ddmin) + " " + f + " " + sh_word(interesting);
            std::string run = "rm -f " + out + "; ";
            // (The tool's, where it is installed; the file put back however it ends.)
            const std::string guard = "cp -p " + f + " " + back + "; trap " + sh_word("cp -p " + back + " " + tmp + " && mv -f " + tmp + " " + f) + " EXIT INT TERM HUP; rm -rf " + work + "; mkdir -p " + work + "; ";
            if (c_like)
                run += "if command -v cvise >/dev/null 2>&1; then echo 'blit: reducing with C-Vise'; (" + guard + "cp " + f + " " + work + "/ && cd " + work + " && sh " + sh_word(interesting) +
                       " && cvise --n 1 " + sh_word(copied) + " " + sh_word(leaf_of(path)) + " && cp " + sh_word(leaf_of(path)) + " " + out + ") || echo 'blit: the file as it is does not fail that way: nothing to reduce'; else " + py + "; fi";
            else if (sv)
                // (Its check script named from where it runs: it is started as ./NAME.)
                run += "if command -v sv-bugpoint >/dev/null 2>&1; then echo 'blit: reducing with sv-bugpoint'; (" + guard + "sh " + sh_word(interesting) + " && cd " + sh_word(dir) + " && sv-bugpoint --force " + work + " candidate.sh " + f + " && cp " + work + "/minimized/" +
                       sh_word(leaf_of(path)) + " " + out + ") || echo 'blit: the file as it is does not fail that way: nothing to reduce'; else " + py + "; fi";
            else
                run += py;
            tasks_.run_command(root, run, "Reduce " + leaf_of(path), [this, path, dir](int status) {
                if (status == TaskRunner::kClosed) return status_.notify("The reduction was stopped: its terminal was closed", 1);  // (its script may be putting the file back still, from its folder)
                std::error_code ec;
                std::filesystem::remove_all(dir, ec);
                std::string was, now;
                if (!fs_read(path + ".reduced", &now) || !fs_read(path, &was)) return status_.notify("Nothing was reduced: its terminal says why", 1);
                auto count = [](const std::string& s) { return std::ranges::count(s, '\n') + (!s.empty() && s.back() != '\n'); };
                std::string shown;
                std::vector<u32> off;
                std::vector<u8> style;
                i64 first = 0;
                diff_text(was, now, &shown, &off, &style, &first);
                Doc* tab = panels_.view_open(&testui_->reduce_doc, "Reduced");
                tab->title = "Reduced: " + leaf_of(path);
                panels_.view_fill(tab->id, std::move(shown), std::move(off), std::move(style), std::max<i64>(0, first), 0);
                frame_.theme_pick();
                status_.notify("Reduced from " + std::to_string(count(was)) + " lines to " + std::to_string(count(now)) + ": " + leaf_of(path) + ".reduced (the file itself is as it was)");
                status_.redraw();
            });
            return {};
        });
    });
}

}  // namespace blit
