#pragma once
// TestAccess: the tests: those found again, their runners, the outcomes and
// coverage they take in, their marks in the gutter.
// One of the interfaces AppCore is made of (appcore.hpp): a feature that
// needs no more than these takes them, not the whole of AppCore. App lends
// it (App::Lent, appcore.cpp); calls are from the main thread.
#include <string>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

struct FileCoverage;
struct Doc;
struct TestOutcome;
struct TestRunner;

class TestAccess {
public:
    virtual ~TestAccess() = default;

    // Lines run, from coverage another run measured (lcov's, a simulator's),
    // taken as the Tests tab's for the files under `root`: how many files.
    virtual size_t test_take_coverage(std::vector<std::pair<std::string, FileCoverage>> files, const std::string& root) = 0;

    // Tests' outcomes from elsewhere (a CI run's JUnit reports) taken as the
    // Tests tab's: how many were its tests.
    virtual u32 test_take_outcomes(const std::vector<TestOutcome>& outcomes) = 0;

    // The folder's tests looked for again (the Tests tab's).
    virtual void tests_find() = 0;

    // The test runners (init.lua's and the built-in ones); the line whose
    // gutter is at a window point in the text in front (its first cell, the
    // signs'; `second`: the one after it, a test's debug button's).
    virtual std::vector<TestRunner> test_runners() = 0;
    virtual bool gutter_line(float x, float y, u64* line, bool second = false) = 0;

    // The Tests tab's runners looked for again.
    virtual void tests_changed() = 0;

    // Hardware armed for scripts, by the user (a button they pressed).
    virtual void hardware_arm() = 0;

    // A test's mark in the gutter.
    virtual bool test_gutter(const Doc& d, u64 line) = 0;
};

}  // namespace blit
