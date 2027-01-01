#pragma once
// What the Tests tab lists: the tests its filters leave, the slowest first
// when asked for so, and how wide each part of a row is where there is not
// room for all of it. Numbers and tests in, no drawing: apptest.cpp draws.
#include <string>
#include <vector>

#include "common.hpp"

namespace blit {

struct TestCase;

struct TestShown {
    enum Only : u8 { kAll, kFailed, kNotRun, kPassed, kFlaky };
    std::string text = {};  // in the name or the id, whatever the case ("": any)
    Only only = kAll;
    bool slowest = false;  // the order: those that took longest first, under no headings

    bool filtered() const { return !text.empty() || only != kAll || slowest; }
    bool has(const TestCase& t) const;
    std::string said() const;  // (" \"cart\" flaky, slowest first")
};
// The tests shown, those that took longest first; those with no time as listed, last.
std::vector<size_t> slowest_first(const std::vector<TestCase>& tests, const TestShown& shown);

// The cells each part of a row gets, of `cols` after its mark, two between
// each two (0: left out). Why it failed has the room first, a name cut for
// it down to what still says which test it is; what is left is the tail's (how long
// it took), which a name cut anyway makes room for.
struct TestRowCells {
    u32 message = 0, name = 0, tail = 0;
};
TestRowCells test_row_cells(u32 cols, u32 message, u32 name, u32 tail);

}  // namespace blit
