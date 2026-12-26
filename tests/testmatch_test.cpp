// Which test a report's outcome, a command's output or a definition is
// (src/editor/testmatch.cpp), two build folders and two files of the same
// names among them; the coverage of one file from two reports.
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "process.hpp"
#include "testmatch.hpp"
#include "tests.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static TestCase ctest(const std::string& dir, const std::string& id) {
    TestCase t;
    t.id = t.name = id;
    t.dir = t.group = dir;
    return t;
}

static TestCase gtest(const std::string& dir, const std::string& program, const std::string& id) {
    TestCase t = ctest(dir, id);
    t.runner = TestCase::kFramework;
    t.framework = "GoogleTest";
    t.name = id.substr(id.find('.') + 1);
    t.command = {dir + "/" + program};
    return t;
}

static TestCase pytest(const std::string& file, const std::string& rest) {
    TestCase t;
    t.runner = TestCase::kPytest;
    t.group = file;
    t.id = file + "::" + rest;
    const size_t at = t.id.rfind("::");
    t.name = t.id.substr(at + 2);
    return t;
}

static std::string which(const std::vector<TestCase>& tests, const std::string& classname, const std::string& name, const std::string& from = {}) {
    TestOutcome o;
    o.name = name;
    o.classname = classname;
    o.from = from;
    std::string out;
    for (const size_t i : outcome_tests(tests, OutcomeNames(tests), o)) out += (out.empty() ? "" : " ") + std::to_string(i);
    return out;
}

static std::string defs_of(const std::vector<TestCase>& tests, const std::string& full, const std::vector<std::pair<u32, std::string>>& defs) {
    std::vector<std::pair<u32, int>> at;
    match_defs(tests, "/w", full, defs, &at);
    std::string out;
    for (const auto& [line, i] : at) out += (out.empty() ? "" : " ") + std::to_string(line) + ":" + std::to_string(i);
    return out;
}

static std::string lines(const FileCoverage& c) {
    std::string out;
    for (const u32 l : c.hit) out += std::to_string(l) + " ";
    out += "/";
    for (const u32 l : c.missed) out += " " + std::to_string(l);
    return out + ", " + std::to_string(static_cast<int>(c.percent));
}

// MATLAB's tests as its runner lists them (R2026b's own names, from
// testsuite), and a report's outcome of one with parameters.
static void matlab(const std::string& dir) {
    const TestRunner* runner = nullptr;
    for (const TestRunner& r : builtin_test_runners())
        if (r.name == "MATLAB") runner = &r;
    if (!runner) return check("a runner for MATLAB's", "none", "one");
    TestRunner list = *runner;
    list.run = list.list, list.some.clear();
    static const struct {
        const char *file, *text, *tests;
    } kFiles[] = {
        {"test_a.m", "% a header comment\nx = 3;\n%% Test 1: Is it 3? (yes)\nassert(x == 3)\n%%\nassert(x == 3)\n%%% not one\n%%not one either?\nassert(true)\n  %% indented Title here\nassert(true)\n%% adds\nassert(true)\n%% adds\nassert(true)\n%% 2nd thing_x \303\251-ok\nassert(true)\n%% for\nif true\n  %% inside a block\n  assert(true)\nend\n%% Copyright only\n% nothing here\n",
         "test_a.Test1_IsIt3__yes_ test_a.test test_a.indentedTitleHere test_a.adds test_a.adds_1 test_a.test2ndThing_x__ok test_a.testFor test_a.CopyrightOnly"},
        {"test_b.m", "assert(true)\n",
         "test_b"},
        {"test_c.m", "% only\n%% One\nassert(true)\n%% \nassert(true)\n",
         "test_c.One test_c.test"},
        {"test_d.m", "\n%% First Section\nx = 1;\n%% second\nassert(true)\n",
         "test_d.FirstSection test_d.second"},
        {"test_e.m", "x = 1;\n%%\nassert(true)\n%%\nassert(true)\n",
         "test_e.test test_e.test_1"},
        {"test_f.m", "%% single\nassert(true)\n",
         "test_f.single"},
        {"test_g.m", "%{\n%% in a comment\n%}\n%%\ttab title\nassert(true)\nfunction y = f(x)\n%% in a function\ny = x;\nend\n",
         "test_g.tabTitle"},
        {"test_h.m", "x = 1;\n%% last one\nassert(true)\n",
         "test_h.lastOne"},
        {"test_i.m", "%% Section with a very long title that goes on and on well past the sixty-three characters names have\nassert(true)\n%% while\nassert(true)\n%% x+y=z & \"q\" <b>\nassert(true)\n%% \303\274n\303\257 code\nassert(true)\n%% camelCase already Here\nassert(true)\n%% 1\nassert(true)\n%% _under\nassert(true)\n",
         "test_i.SectionWithAVeryLongTitleThatGoesOnAndOnWellPastTheSixty_threeCharactersNamesHave test_i.testWhile test_i.x_y_z__q__b_ test_i.test_n_Code test_i.camelCaseAlreadyHere test_i.test1 test_i.test_under"},
        {"test_a.m", "%% a\nassert(true)\n%%\n",
         "test_a.a test_a.test"},
        {"test_b.m", "%% a\n%% b\nassert(true)\n%% c\n\n\n",
         "test_b.a test_b.b test_b.c"},
        {"test_c.m", "%% \360\237\231\202 face\nassert(true)\n%% x\360\237\231\202\nassert(true)\n%% end\nassert(true)\n%% a\tb  c\nassert(true)\n%% A.b\nassert(true)\n%% test\nassert(true)\n%%\nassert(true)\n%% test\nassert(true)\n",
         "test_c.test_Face test_c.x_ test_c.testEnd test_c.aBC test_c.A_b test_c.test test_c.test_2 test_c.test_1"},
        {"test_d.m", "%% only words\n% and more\n",
         "test_d.onlyWords"},
        {"test_e.m", "% nothing\n",
         "test_e"},
        {"test_g.m", "%% One\r\nassert(true)\r\n%% two x\r\nassert(true)\r\n",
         "test_g.One test_g.twoX"},
        {"sidesTest.m", "classdef (SharedTestFixtures = {}) sidesTest < matlab.unittest.TestCase\n    properties (TestParameter)\n        side = {1, 2, 3};\n        kind = struct('small', 1, 'big', 100);\n    end\n    methods (TestClassSetup)\n        function prepare(tc), end\n    end\n    methods (TestMethodSetup)\n        function each(tc), end\n    end\n    methods(Test, ParameterCombination = 'sequential')\n        function area(tc, side)\n            tc.verifyLessThan(side, 2);\n        end\n    end\n    methods (Test)\n        function both(tc, side, kind)\n            tc.verifyGreaterThan(side * kind, 0);\n        end\n        function alone(tc)\n        end\n    end\n    methods (Access = private)\n        function helperTest(tc), end\n    end\n    methods (Test = true)\n        function on(tc), end\n    end\nend\n",
         "sidesTest.area sidesTest.both sidesTest.alone sidesTest.on"},
        {"testfun.m", "function tests = testfun\ntests = functiontests(localfunctions);\nend\nfunction testOne(tc)\nverifyEqual(tc, areaof(2), 4);\nend\nfunction testTwo(tc)\nverifyEqual(tc, areaof(3), 8, 'AbsTol', 0.1);\nend\n",
         "testfun.testOne testfun.testTwo"},
    };
    for (const auto& f : kFiles) {
        std::ofstream(dir + "/" + f.file) << f.text;
        ProcessSpec spec;
        spec.argv = {"/bin/sh", "-c", test_runner_command(list, {}, {}, "python3") + " 2>&1"};
        spec.cwd = dir;
        std::string out, got;
        (void)process_run(spec, &out);
        for (const std::string& t : parse_test_list(out)) got += (got.empty() ? "" : " ") + t;
        check(std::string("MATLAB: ") + f.text, got, f.tests);
        std::filesystem::remove(dir + "/" + f.file);
    }
    std::vector<TestCase> tests;
    for (const char* const id : {"sidesTest.area", "sidesTest.areas", "test_a.adds", "test_b"}) {
        tests.push_back(ctest(dir, id));
        tests.back().runner = TestCase::kHdl;
    }
    const OutcomeNames names(tests);
    const auto of = [&](const char* classname, const char* name) {
        TestOutcome o;
        o.classname = classname, o.name = name;
        std::string s;
        for (const size_t i : outcome_tests(tests, names, o)) s += tests[i].id + " ";
        return s;
    };
    check("a test with parameters", of("sidesTest", "area(side=2,kind=a.b)"), "sidesTest.area ");
    check("a script's section", of("test_a", "adds"), "test_a.adds ");
    check("a script", of("test_b", "test_b"), "test_b ");
}

int main() {
    // Two build folders with the same tests, a program of the same test's name in one.
    const std::vector<TestCase> two = {ctest("/w/build", "math"), ctest("/w/build", "math_slow"), ctest("/w/build-asan", "math"), gtest("/w/build", "unit", "Add.Small"),
                                       gtest("/w/build-asan", "unit", "Add.Small"), gtest("/w/build", "unit_fast", "Add.Small")};
    check("a report that says no folder: the test in each", which(two, "", "math"), "0 2");
    check("its whole path", which(two, "", "math", "/w/build-asan/Testing/r.xml"), "2");
    check("a path in an artefact", which(two, "", "math", "build/r.xml"), "0");
    check("a path that says nothing of it", which(two, "", "math", "reports/r.xml"), "0 2");
    check("a name another only starts with", which(two, "", "math_slow"), "1");
    check("a program's tests: not another program's", which(two, "Add", "Small"), "3 4");
    check("a program's tests, in one folder", which(two, "Add", "Small", "/w/build-asan/r.xml"), "4");
    check("none of the name", which(two, "", "mat"), "");
    const std::vector<TestCase> py = {pytest("tests/test_a.py", "test_x"), pytest("tests/test_a.py", "TestK::test_x"), pytest("tests/sub/test_a.py", "test_x"), pytest("tests/test_a.py", "test_p[1-2]"),
                                      pytest("tests/test_a.py", "test_p[a::b]")};
    check("pytest's, by its class", which(py, "tests.test_a", "test_x"), "0");
    check("pytest's, a method", which(py, "tests.test_a.TestK", "test_x"), "1");
    check("pytest's, the other file of that name", which(py, "tests.sub.test_a", "test_x"), "2");
    // (A folder whose path ends as another's: the whole class first, whichever is listed first.)
    const std::vector<TestCase> ends = {pytest("tests/test_x.py", "test_a"), pytest("a/tests/test_x.py", "test_a")}, turned = {ends[1], ends[0]};
    check("pytest's, a file whose path another's ends with", which(ends, "a.tests.test_x", "test_a") + which(ends, "tests.test_x", "test_a") + which(turned, "a.tests.test_x", "test_a") + which(turned, "tests.test_x", "test_a"), "1001");
    check("run from the folder above: the longest that fits", which(ends, "py.a.tests.test_x", "test_a"), "1");
    std::vector<size_t> order = {0, 1};
    TestOutcome of_a;
    of_a.name = "test_a", of_a.classname = "a.tests.test_x";
    best_first(ends, of_a, &order);
    check("a run's report: the same", std::to_string(order[0]), "1");

    const std::vector<std::string> dirs = {"/w/build", "/w/build-asan", "/w/build/sub"};
    check("--test-dir", command_test_dir("ctest --test-dir build-asan -V", "/w", dirs), "/w/build-asan");
    check("a program in one", command_test_dir("cmake --build build && ./build/unit", "/w", dirs), "/w/build");
    check("the innermost", command_test_dir("./build/sub/unit", "/w", dirs), "/w/build/sub");
    check("run in one", command_test_dir("../build/unit", "/w/src", dirs), "/w/build");
    check("two of them", command_test_dir("./build/unit; ./build-asan/unit", "/w", dirs), "");
    check("a name that only starts so", command_test_dir("ls build-other", "/w", dirs), "");

    check("a function", pytest_junit_name("tests/test_a.py::test_x"), "tests.test_a.test_x");
    check("a method", pytest_junit_name("tests/test_a.py::TestK::test_y"), "tests.test_a.TestK.test_y");
    check("parameters are left as they are", pytest_junit_name("tests/test_a.py::test_p[a::b/c.py]"), "tests.test_a.test_p[a::b/c.py]");

    check("the file itself", pytest_file_is("/w", "tests/test_a.py", "/w/tests/test_a.py") ? "yes" : "no", "yes");
    check("pytest's folder above the project's", pytest_file_is("/w/py", "py/tests/test_a.py", "/w/py/tests/test_a.py") ? "yes" : "no", "yes");
    check("a file of that name further in", pytest_file_is("/w", "tests/test_a.py", "/w/sub/tests/test_a.py") ? "yes" : "no", "no");
    check("half a folder's name", pytest_file_is("/w", "test_a.py", "/w/my_test_a.py") ? "yes" : "no", "no");
    check("definitions: each its own, its cases", defs_of(py, "/w/tests/test_a.py", {{1, "test_x"}, {5, "TestK::test_x"}, {9, "test_p"}, {12, "test_new"}}), "1:0 5:1 9:3 9:4 12:-1");
    check("definitions of the file further in", defs_of(py, "/w/tests/sub/test_a.py", {{1, "test_x"}, {5, "TestK::test_x"}}), "1:2 5:-1");

    FileCoverage a{{1, 2, 5}, {3, 4}, 60, {}}, b{{2, 3}, {1, 4, 7}, 40, {}};
    merge_coverage(&a, std::move(b));
    check("two reports of one file", lines(a), "1 2 3 5 / 4 7, 66");

    std::string dir = (std::filesystem::temp_directory_path() / "blit-testmatch-XXXXXX").string();
    if (::mkdtemp(dir.data())) {
        matlab(dir);
        std::filesystem::remove_all(dir);
    }
    if (!failed) std::puts("testmatch_test: ok");
    return failed ? 1 : 0;
}
