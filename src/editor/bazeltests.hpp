#pragma once
// Bazel's tests for the Tests tab: each test target one test, listed by
// `bazel query`, run by `bazel test`, which runs again only those a change
// reaches, and read from its build events. A row of builtin_test_runners
// (tests.cpp) has this as its adapter; only reading here, apptest.cpp runs
// the commands.
#include <string>
#include <string_view>
#include <vector>

#include "tests.hpp"

namespace blit {

const char* bazel_test_list();
const TestAdapter& bazel_test_adapter();

// What a run's build events (--build_event_json_file: a JSON object a line)
// say of each test: its class its label, a failure with what it printed,
// one that was not built with the compiler's words.
std::vector<TestOutcome> parse_bazel_events(std::string_view text);

}  // namespace blit
