#pragma once
// Python's unittest tests where pytest is not installed (apptest.cpp): a
// module of blit's, run by the project's Python, that lists them and runs
// them as pytest would: named by pytest's node ids (path.py::Class::test),
// said one by one as they end (blit-test, buildscan.hpp) and reported as
// pytest's JUnit XML has them. So the rest of the Tests tab need not know
// which of the two ran a test.
#include <string>
#include <string_view>
#include <vector>

#include "tests.hpp"

namespace blit {

// The module (blit_unittest.py): `--list` lists the tests in the folder it
// runs in; without it those named, or all, are run, a report written to
// --junitxml's file. pytest's other options are passed over.
extern const std::string_view kUnittestModule;

// Whether what pytest printed, asked for its tests, says that it is not installed.
bool pytest_missing(std::string_view said);
// What `--list` printed: the tests; *wrong, the files that could not be
// imported ("tests/test_a.py: ImportError: ...").
std::vector<TestCase> parse_unittest_list(std::string_view text, std::vector<std::string>* wrong);

}  // namespace blit
