#pragma once
// Which of the Tests tab's tests a name from elsewhere is: an outcome's in a
// report, one a task's output says, a definition's in a file. Several build
// folders have tests of the same names, so where a folder is told by what
// named them, it says whose they are.
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct TestCase;
struct TestOutcome;

// The tests by the names a report can give each, made once for a batch of
// outcomes: each is looked up, not matched against every test.
class OutcomeNames {
public:
    explicit OutcomeNames(const std::vector<TestCase>& tests);
    void add(const TestCase& t, size_t i);
    // Those an outcome may be, in order (whether each is it is outcome_is's to say).
    void of(const TestOutcome& o, std::vector<size_t>* out) const;

private:
    std::unordered_multimap<std::string, size_t> by_;
};

// The tests an outcome may be, put in order: the one it fits best first
// (pytest's by its whole class, before one of a folder whose end is the same).
void best_first(const std::vector<TestCase>& tests, const TestOutcome& o, std::vector<size_t>* which);

// The tests an outcome of a report from elsewhere is (a CI run's, a JUnit
// file's): the one of its name, in each build folder that has it; where the
// report's own path says which folder (it is in it, or in one of its name),
// that folder's alone.
std::vector<size_t> outcome_tests(const std::vector<TestCase>& tests, const OutcomeNames& names, const TestOutcome& o);

// The build folder, of `dirs` (as the machine it runs on has them), that a
// command run in `cwd` names (ctest --test-dir build, ./build/unit_test);
// "" when it names none of them, or several.
std::string command_test_dir(std::string_view cmd, const std::string& cwd, const std::vector<std::string>& dirs);

// What a pytest test is called by a JUnit report, its class (dotted) and its
// name: "tests/test_a.py::TestK::test_y" is "tests.test_a.TestK.test_y".
std::string pytest_junit_name(std::string_view id);

// Whether a pytest node id's file (`group`) is the file `full`: from the
// folder worked in (`root`), or from a folder above it that pytest took as
// its own, never from one inside it.
bool pytest_file_is(const std::string& root, std::string_view group, std::string_view full);

// pytest's tests of a file, or of a class in it (python_class_around's; the
// one around it where that has none: a helper's in a test class), those it
// has from a base in another file too. *cls: the class they are of.
std::vector<size_t> pytest_tests_in(const std::vector<TestCase>& tests, const std::string& root, const std::string& full, std::string* cls = nullptr);

// The tests a file's definitions (find_test_defs's) are, each line with
// its test's index (-1: none known). A parametrised pytest test is a case
// for each of its parameters, "test_x[1-2]": each is the def's, one after
// another. Its id matched whole: a module's test_x is not its TestK::test_x.
void match_defs(const std::vector<TestCase>& tests, const std::string& root, const std::string& full, const std::vector<std::pair<u32, std::string>>& defs, std::vector<std::pair<u32, int>>* at);

}  // namespace blit
