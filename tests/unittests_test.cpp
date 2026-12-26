// Python's unittest tests where pytest is not installed (src/editor/
// unittests.hpp): what says that it is not, and the tests listed, read.
#include <cstdio>
#include <string>

#include "unittests.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAIL %s\n  got  %s\n  want %s\n", what, got.c_str(), want.c_str());
}

static std::string listed(std::string_view text) {
    std::vector<std::string> wrong;
    std::string out;
    for (const TestCase& t : parse_unittest_list(text, &wrong)) out += (out.empty() ? "" : " | ") + t.id + " (" + t.name + ")" + (t.runner == TestCase::kPytest ? "" : " of another runner");
    for (const std::string& w : wrong) out += (out.empty() ? "" : " | ") + ("wrong " + w);
    return out;
}

int main() {
    check("python -m pytest, not installed", pytest_missing("/usr/bin/python3: No module named pytest\n") ? "missing" : "there", "missing");
    check("a test file's import of it alone", pytest_missing("E   ModuleNotFoundError: No module named 'pytester'\n") ? "missing" : "there", "there");
    check("nothing collected", pytest_missing("no tests ran in 0.01s\n") ? "missing" : "there", "there");
    check("the tests, by pytest's ids; what the files printed passed over",
          listed("a banner\nblit-test\ttests/test_m.py::TestM::test_adds\nblit-test\ttest_top.py::T::test_b\n"),
          "tests/test_m.py::TestM::test_adds (test_adds) | test_top.py::T::test_b (test_b)");
    check("a file that cannot be imported", listed("blit-wrong\ttests/test_x.py\tModuleNotFoundError: No module named 'nosuch'\n"), "wrong tests/test_x.py: ModuleNotFoundError: No module named 'nosuch'");
    check("none", listed(""), "");
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("unittests: all passed\n");
    return failed ? 1 : 0;
}
