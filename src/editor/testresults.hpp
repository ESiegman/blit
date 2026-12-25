#pragma once
// How each test went, kept between runs of blit (state.db's test_results,
// blitstate.cpp): the Tests tab has them again when its folder is opened
// next (apptest.cpp). A test is known by its runner, the folder that runs
// in and its name, so a project's build folders have results of their own.
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "common.hpp"
#include "tests.hpp"

namespace blit {

class StateDb;

// What a test's result is kept by; "" for one that is not: a test known
// only by what a task printed is listed again only by running that task.
std::string test_result_key(const TestCase& t);
// How `from` went (its result, message, where it failed...), and nothing
// of what it is, given to `to`.
void test_result_copy(const TestCase& from, TestCase* to);

using KeptResults = std::unordered_map<std::string, TestCase>;  // (by their keys; only how each went)

// What is to be written: the tests whose results are not as they were
// kept, and the keys of those that are not run any more.
struct ResultChanges {
    std::string root;
    std::vector<std::pair<std::string, TestCase>> put;
    std::vector<std::string> gone;
};

// Which results a folder has kept, and as what: so that only those that
// changed are written.
class ResultsKept {
public:
    // Those read for a folder (another than before: those of that one are let go).
    void loaded(const std::string& root, const KeptResults& rows);
    ResultChanges changed(const std::string& root, const std::vector<TestCase>& tests);

private:
    std::string root_;
    std::unordered_map<std::string, u64> as_;  // (key to its result's hash)
};

KeptResults test_results_load(StateDb& db, const std::string& root);
// `now` in seconds since 1970. What failed tests printed is kept for the
// first of them, kResultText in all: a broken compiler fails thousands.
inline constexpr size_t kResultText = 8u << 20;
bool test_results_keep(StateDb& db, const ResultChanges& c, i64 now, std::string* why = nullptr);

}  // namespace blit
