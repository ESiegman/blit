#pragma once
// Rust's tests for the Tests tab, as cargo test runs them and as
// cargo-nextest does (a project with a .config/nextest.toml): what each
// lists read into tests, the command that runs some of them, what a run
// reported, and where in a source file tests are written. The runners are
// rows of builtin_test_runners (tests.cpp), each with one of these as its
// adapter; only reading here, apptest.cpp runs the commands.
#include <string>
#include <string_view>
#include <vector>

#include "tests.hpp"

namespace blit {

// The commands that list them (a runner's `list`), and what reads each.
// cargo test: its build's messages (a JSON object a line: each test
// program, its package and source), then every program's own --list, a
// line a test under the line that names its program.
const char* cargo_test_list();
const TestAdapter& cargo_test_adapter();
// cargo-nextest: `cargo nextest list --message-format json`, and a JUnit report.
const char* nextest_test_list();
const TestAdapter& nextest_adapter();

// What `cargo test` printed (colours and all), as outcomes: each test's
// class its program (its source and its file's name, "src/lib.rs app-0f3c",
// or "doc:app"), a failure with its
// panic's message and what it printed.
std::vector<TestOutcome> parse_cargo_test_output(std::string_view text);

// Where a Rust file has tests: each line (from 0) of a function with a
// #[test] attribute (tokio's #[tokio::test], rstest's and the like too),
// its name with the modules in the file it is in ("tests::adds").
std::vector<std::pair<u32, std::string>> find_rust_tests(std::string_view text);
// The module around a line, the innermost that has tests ("tests").
TestClass rust_class_around(std::string_view text, u32 line);

}  // namespace blit
