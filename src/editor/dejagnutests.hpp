#pragma once
// DejaGnu's tests for the Tests tab, with what GCC's test suites put in them
// (gcc, g++, gfortran, libstdc++, libgomp ...): the builds that have such a
// suite found, its test files listed (each run by the .exp script that has
// it), some of them run by `make check-...`, and the log read: which
// directive of a test file failed ({ dg-error }, { dg-output }, a
// scan-assembler, a scan-tree-dump, check-function-bodies), what it wanted,
// and what was there. A row of builtin_test_runners (tests.cpp); only
// reading here, apptest.cpp runs the commands.
#include <string>
#include <string_view>
#include <vector>

#include "checkfail.hpp"
#include "tests.hpp"

namespace blit {

const char* dejagnu_test_list();
const TestAdapter& dejagnu_adapter();

// What a test file's part of the log says of its directives that failed, one
// for each (`runs` says with which options). `path` and `source` are the file's.
std::vector<CheckFailure> dejagnu_checks(std::string_view log, const std::string& path, std::string_view source);

}  // namespace blit
