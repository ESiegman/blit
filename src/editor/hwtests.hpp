#pragma once
// Hardware tests: Lua files named *.hw.lua whose tests (blit.hardware.test)
// flash a board, stimulate it, measure it and check what came. Here: the
// tests in such a file, listed without running it, what one run is, and
// what the Lua that runs them (luaapi_hardware.cpp) says as they go. The
// Tests tab shows each test once for each board there is (apptest.cpp).
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

inline constexpr std::string_view kHwTestEnds = ".hw.lua";

struct HwTest {
    std::string name;
    u32 line = 0;  // from 1
};
// The tests whose name is written out (NAME.test("...")), in order. One
// named as the file runs (in a loop) is known once it has run.
std::vector<HwTest> hw_tests_in(std::string_view lua);

// A file's tests on one board.
struct HwTestRun {
    std::string path;   // the file
    std::string board;  // the run configuration's name
    std::vector<std::string> names;  // only these (none: all of them)
};

// A figure a test measured, and its limits.
struct HwMeasure {
    std::string name, unit;
    double value = 0;
    std::optional<double> least, most;
    bool ok = true;
};

struct HwTestNews {
    enum Kind : u8 {
        kBegun,     // a test
        kLog,       // a line it said
        kMeasured,
        kPassed,
        kFailed,
        kSkipped,   // (text: why)
        kFile,      // the file could not be run (text: why)
        kRunOver,   // a run (HwTestRun) is over
        kOver,      // all of them are (text: why, when it was stopped)
    } kind = kLog;
    size_t run = 0;    // which HwTestRun
    std::string test;  // its name
    u32 line = 0;      // the test's, or the failure's (0: not known)
    std::string file;  // the failure's file ("" the test's own)
    std::string text;  // what it said, or why it failed (its values as "Expected: ..." and "Received: ...")
    double ms = 0;     // how long it took
    HwMeasure measure;
};
// One thing said, as the Lua writes it (JSON); false: it is none.
bool hw_test_news(std::string_view json, HwTestNews* out);

// A figure with its unit and as few digits as it needs ("4.95 mA" of 4950
// uA, "1.234 V"), and against its limits ("4.95 mA (at most 5 mA)").
std::string hw_figure(double value, std::string_view unit);
std::string hw_measure_text(const HwMeasure& m);

}  // namespace blit
