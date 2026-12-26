// Which test a report's outcome, a command's output or a definition is
// (src/editor/testmatch.cpp), two build folders and two files of the same
// names among them; the coverage of one file from two reports.
#include <cstdio>
#include <string>
#include <vector>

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

    if (!failed) std::puts("testmatch_test: ok");
    return failed ? 1 : 0;
}
