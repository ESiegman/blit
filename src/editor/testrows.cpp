#include "testrows.hpp"

#include <algorithm>
#include <cctype>
#include <string_view>

#include "tests.hpp"

namespace blit {

bool TestShown::has(const TestCase& t) const {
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

std::string TestShown::said() const {
    static constexpr const char* kSaid[] = {"", " failed", " not run", " passed", " flaky"};
    std::string out = text.empty() ? std::string() : " \"" + text + "\"";
    out += kSaid[only];
    if (slowest) out += out.empty() ? " slowest first" : ", slowest first";
    return out;
}

std::vector<size_t> slowest_first(const std::vector<TestCase>& tests, const TestShown& shown) {
    std::vector<size_t> out;
    for (size_t i = 0; i < tests.size(); ++i)
        if (shown.has(tests[i])) out.push_back(i);
    std::ranges::stable_sort(out, std::ranges::greater{}, [&](size_t i) { return tests[i].seconds; });
    return out;
}

TestRowCells test_row_cells(u32 cols, u32 message, u32 name, u32 tail) {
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
