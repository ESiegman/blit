#pragma once
// Go's tests for the Tests tab, as `go test` runs them: what it lists read
// into tests, the command that runs some of them, what a run printed, and
// where in a _test.go file tests are written. A row of
// builtin_test_runners (tests.cpp) has this as its adapter; only reading
// here, apptest.cpp runs the commands.
#include <string>
#include <string_view>
#include <vector>

#include "tests.hpp"

namespace blit {

// The command that lists them: each package's folder, then `go test -list`
// (every test program built and asked), of the module's packages, or of
// all the modules' of a workspace (go.work).
const char* go_test_list();
const TestAdapter& go_test_adapter();

// What `go test -v` printed, as outcomes: each test's class its package, a
// failure with what it logged (its subtests' too) as its message.
std::vector<TestOutcome> parse_go_test_output(std::string_view text);

// Where a _test.go file has tests: each line (from 0) of a TestX, ExampleX
// or FuzzX function, and its name.
std::vector<std::pair<u32, std::string>> find_go_tests(std::string_view text);
// The testify suite whose method (or type) a line is in, and the test of this
// file that runs it: Go has no classes of its own.
TestClass go_class_around(std::string_view text, u32 line);

}  // namespace blit
