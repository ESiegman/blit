#pragma once
// lit's tests for the Tests tab (LLVM's test runner, and that of projects
// built on LLVM or that took it up): its suites found and listed, some of
// them run, and what FileCheck says of a check that failed: its line, what
// it wanted, and the line of its input nearest to that. clang's -verify and
// MLIR's -verify-diagnostics too; any other failure is its RUN line's. A row
// of builtin_test_runners (tests.cpp); only reading here, apptest.cpp runs
// the commands.
#include <string>
#include <string_view>
#include <vector>

#include "checkfail.hpp"
#include "tests.hpp"

namespace blit {

const char* lit_test_list();
const TestAdapter& lit_adapter();

// What a lit test printed as it failed: its checks that did. `path` and
// `source` are the test file's.
std::vector<CheckFailure> lit_checks(std::string_view printed, const std::string& path, std::string_view source);

}  // namespace blit
