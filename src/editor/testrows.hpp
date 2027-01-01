#pragma once
// What the Tests tab lists: the tests its filters leave, the slowest first
// when asked for so, and how wide each part of a row is where there is not
// room for all of it. Numbers and tests in, no drawing: apptest.cpp draws.
#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "tests.hpp"

namespace blit {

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

inline bool TestShown::has(const TestCase& t) const {
    switch (only) {
        case kAll: break;
        case kFailed: if (t.result != TestCase::kFailed) return false; break;
        case kNotRun: if (t.result != TestCase::kNotRun) return false; break;
        case kPassed: if (t.result != TestCase::kPassed) return false; break;
        case kFlaky: if (!t.flaky) return false; break;
    }
    if (text.empty()) return true;
    const auto in = [&](std::string_view s) {
        return !std::ranges::search(s, text, [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); }).empty();
    };
    return in(t.name) || in(t.id);
}

inline std::string TestShown::said() const {
    static constexpr const char* kSaid[] = {"", " failed", " not run", " passed", " flaky"};
    std::string out = text.empty() ? std::string() : " \"" + text + "\"";
    out += kSaid[only];
    if (slowest) out += out.empty() ? " slowest first" : ", slowest first";
    return out;
}

inline std::vector<size_t> slowest_first(const std::vector<TestCase>& tests, const TestShown& shown) {
    std::vector<size_t> out;
    for (size_t i = 0; i < tests.size(); ++i)
        if (shown.has(tests[i])) out.push_back(i);
    std::ranges::stable_sort(out, std::ranges::greater{}, [&](size_t i) { return tests[i].seconds; });
    return out;
}

inline TestRowCells test_row_cells(u32 cols, u32 message, u32 name, u32 tail) {
    TestRowCells out;
    u32 left = cols;
    if (message) {
        // (Too narrow for two: why it failed alone.)
        const u32 least = cols < 24 ? 0 : std::min(name, std::clamp(cols / 4, 8u, 24u));
        out.message = std::min(message, least ? cols - least - 2 : cols);
        left -= out.message;
        if (left < 2 + std::max(least, 1u)) return out;
        left -= 2;
        if (!least && name > left) return out;
        if (name > left && tail && left >= least + 2 + tail) {
            out.tail = tail;
            left -= tail + 2;
        }
    }
    out.name = std::min(name, left);
    if (!out.tail && tail && left >= out.name + 2 + std::min(tail, 8u)) out.tail = std::min(tail, left - out.name - 2);
    return out;
}

}  // namespace blit
