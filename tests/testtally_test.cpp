// A test run's numbers read from what it printed (src/editor/testtally.hpp):
// the last words of each runner, as each prints them.
#include "testtally.hpp"

#include <cstdio>
#include <string>

using namespace blit;

namespace {

int failures = 0;
void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failures;
    std::printf("FAILED %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
}

// "CTest: 1 passed, 1 failed; bad"
std::string said(std::string_view output) {
    const TestTally t = test_tally(output);
    if (!t.runner) return "none";
    std::string s = std::string(t.runner) + ": " + test_tally_text(t);
    for (const std::string& n : t.names) s += "; " + n;
    return s;
}

}  // namespace

int main() {
    const std::string ctest = "Test project /tmp/ct\n    Start 1: good\n1/4 Test #1: good .............................   Passed    0.01 sec\n"
                              "3/4 Test #3: skips ............................***Skipped   0.00 sec\n4/4 Test #4: off ..............................***Not Run (Disabled)   0.00 sec\n\n"
                              "67% tests passed, 1 tests failed out of 3\n\nTotal Test time (real) =   0.02 sec\n\nThe following tests did not run:\n\t  3 - skips (Skipped)\n\t  4 - off (Disabled)\n\n"
                              "The following tests FAILED:\n\t  2 - bad (Failed)\nErrors while running CTest\n";
    check("CTest", said(ctest), "CTest: 1 passed, 1 failed, 2 skipped; bad");
    check("CTest, all well", said("100% tests passed, 0 tests failed out of 12\r\n\r\nTotal Test time (real) = 1.20 sec\r\n"), "CTest: 12 passed");
    check("CTest over a runner of its own", said("1 failed, 4 passed in 0.10s\n50% tests passed, 1 tests failed out of 2\n\nThe following tests FAILED:\n\t  1 - py (Failed)\n"), "CTest: 1 passed, 1 failed; py");
    check("CTest, a test with brackets in its name", said("0% tests passed, 1 tests failed out of 1\nThe following tests FAILED:\n\t  1 - a (b) - c (Timeout)\n"), "CTest: 0 passed, 1 failed; a (b) - c");
    check("pytest", said("test_a.py .Fs   [100%]\n=== short test summary info ===\nFAILED test_a.py::test_bad - assert 1 == 2\n===== 1 failed, 1 passed, 1 skipped in 0.01s =====\n"), "pytest: 1 passed, 1 failed, 1 skipped; test_a.py::test_bad");
    check("pytest -q", said("FAILED t.py::a[1-2]\nERROR t.py::b - boom\n2 failed, 1 passed, 1 error in 61.50s (0:01:01)\n"), "pytest: 1 passed, 3 failed; t.py::a[1-2]; t.py::b");
    check("cargo, two programs",
          said("running 3 tests\ntest parser::slow ... ignored\ntest parser::empty ... FAILED\ntest parser::ok ... ok\n\ntest result: FAILED. 1 passed; 1 failed; 1 ignored; 0 measured; 0 filtered out; finished in 0.00s\n\n"
               "test result: ok. 2 passed; 0 failed; 0 ignored; 0 measured; 0 filtered out; finished in 0.00s\n"),
          "cargo: 3 passed, 1 failed, 1 skipped; parser::empty");
    check("GoogleTest",
          said("[  FAILED  ] Sum.Two (0 ms)\n[==========] 4 tests from 1 test suite ran. (0 ms total)\n[  PASSED  ] 2 tests.\n[  SKIPPED ] 1 test, listed below:\n[  SKIPPED ] Sum.Later\n[  FAILED  ] 1 test, listed below:\n"
               "[  FAILED  ] Sum.Two\n\n 1 FAILED TEST\n"),
          "GoogleTest: 2 passed, 1 failed, 1 skipped; Sum.Two");
    check("Catch2", said("test cases: 3 | 2 passed | 1 failed\nassertions: 9 | 8 passed | 1 failed\n"), "Catch2: 2 passed, 1 failed");
    check("Catch2, all well", said("All tests passed (5 assertions in 3 test cases)\n"), "Catch2: 3 passed");
    check("doctest", said("[doctest] test cases:  3 |  2 passed | 1 failed | 0 skipped\n[doctest] assertions: 5 | 4 passed | 1 failed |\n"), "Catch2: 2 passed, 1 failed");
    check("Vitest", said(" FAIL  src/a.test.ts > sums > two\n\n Test Files  1 failed (1)\n      Tests  1 failed | 5 passed (6)\n"), "Vitest: 5 passed, 1 failed; src/a.test.ts > sums > two");
    check("Jest", said("  \xE2\x97\x8F sums \xE2\x80\xBA two\n\nTest Suites: 1 failed, 1 total\nTests:       1 failed, 1 skipped, 5 passed, 7 total\n"), "Vitest: 5 passed, 1 failed, 1 skipped; sums \xE2\x80\xBA two");
    check("unittest", said("FAIL: test_a (__main__.C.test_a)\n----\nRan 4 tests in 0.000s\n\nFAILED (failures=1, skipped=1)\n"), "unittest: 2 passed, 1 failed, 1 skipped; test_a (__main__.C.test_a)");
    check("go", said("=== RUN   TestSum\n    a_test.go:3: no\n--- FAIL: TestSum (0.00s)\n    --- FAIL: TestSum/two (0.00s)\n--- PASS: TestOk (0.00s)\n--- SKIP: TestSkip (0.00s)\nFAIL\n"), "go: 1 passed, 1 failed, 1 skipped; TestSum");
    check("nothing known", said("make: *** [all] Error 2\n3 tests were passed over\n"), "none");
    check("nothing", said(""), "none");
    if (failures) std::printf("%d failed\n", failures);
    return failures ? 1 : 0;
}
