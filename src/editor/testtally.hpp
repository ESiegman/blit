#pragma once
// How many tests a run's output says passed, and which failed: read from
// the last words of each runner (CTest, pytest, cargo, GoogleTest, Catch2
// and doctest, Vitest and Jest, unittest, go), a row each in testtally.cpp.
// For a run whose report is gone and whose output was kept (the Recent
// Runs feed's). Text in, numbers out.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct TestTally {
    const char* runner = nullptr;  // whose words they are (null: none known here)
    u32 passed = 0, failed = 0, skipped = 0;
    std::vector<std::string> names;  // those that failed, as far as it names them
};
TestTally test_tally(std::string_view output);
// "12 passed, 1 failed, 2 skipped"
std::string test_tally_text(const TestTally& t);

}  // namespace blit
