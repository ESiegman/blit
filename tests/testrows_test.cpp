// What the Tests tab lists, in what order, and what of a row fits
// (src/editor/testrows.cpp).
#include <cstdio>
#include <string>
#include <vector>

#include "testrows.hpp"
#include "tests.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static TestCase test(const std::string& name, TestCase::Result result, double seconds, bool flaky = false) {
    TestCase t;
    t.runner = TestCase::kPytest;
    t.name = name;
    t.id = "tests/test_cart.py::" + name;
    t.result = result;
    t.seconds = seconds;
    t.flaky = flaky;
    return t;
}

static std::string cells(u32 cols, u32 message, u32 name, u32 tail) {
    const TestRowCells c = test_row_cells(cols, message, name, tail);
    const u32 used = c.message + c.name + c.tail + 2 * ((c.message != 0) + (c.name != 0) + (c.tail != 0) - 1);
    return std::to_string(c.message) + " " + std::to_string(c.name) + " " + std::to_string(c.tail) + (used > cols ? " too wide" : "");
}

int main() {
    const std::vector<TestCase> tests = {test("test_total", TestCase::kPassed, 0.02), test("test_sync", TestCase::kFailed, 1.5, true), test("test_tax", TestCase::kPassed, 0.3, true),
                                         test("test_later", TestCase::kNotRun, 0),    test("test_cart_sync", TestCase::kPassed, 2.5, true), test("test_never", TestCase::kNotRun, 0)};
    const auto names = [&](const TestShown& s) {
        std::string out;
        for (const size_t i : slowest_first(tests, s)) out += (out.empty() ? "" : " ") + tests[i].name.substr(5);
        return out;
    };
    check("the slowest first; those with no time last, as listed", names({.slowest = true}), "cart_sync sync tax total later never");
    check("only the flaky ones", names({.only = TestShown::kFlaky, .slowest = true}), "cart_sync sync tax");
    check("with a text, whatever its case", names({.text = "SYNC", .only = TestShown::kFlaky, .slowest = true}), "cart_sync sync");
    check("only those that passed", names({.only = TestShown::kPassed, .slowest = true}), "cart_sync tax total");
    check("failed", names({.only = TestShown::kFailed}), "sync");
    check("not run", names({.only = TestShown::kNotRun}), "later never");
    check("by the id", names({.text = "test_cart.py::test_t"}), "tax total");
    check("what is shown, in words", TestShown{.text = "cart", .only = TestShown::kFlaky, .slowest = true}.said(), " \"cart\" flaky, slowest first");
    check("the order alone", TestShown{.slowest = true}.said(), " slowest first");
    check("nothing filtered", TestShown{}.filtered() ? "filtered" : "all", "all");

    check("room for all of it", cells(98, 20, 30, 7), "20 30 7");
    check("a name of 90 at 100 columns: the message whole, the time kept", cells(98, 30, 90, 7), "30 57 7");
    check("a long message: what still says which test it is", cells(98, 200, 90, 7), "72 24 0");
    check("a short name is not cut", cells(98, 200, 10, 7), "86 10 0");
    check("a name that fits whole, before the time", cells(60, 30, 27, 7), "30 27 0");
    check("a narrow panel", cells(36, 60, 90, 7), "25 9 0");
    check("too narrow for two: why", cells(20, 60, 90, 7), "20 0 0");
    check("one that passed: its name, then its time", cells(40, 0, 12, 5), "0 12 5");
    check("its name alone where that fills it", cells(40, 0, 90, 5), "0 40 0");
    for (u32 cols = 1; cols < 130; ++cols)
        for (const u32 m : {0u, 3u, 40u, 300u})
            for (const u32 n : {1u, 9u, 90u})
                for (const u32 t : {0u, 5u, 40u})
                    if (const std::string c = cells(cols, m, n, t); c.ends_with("wide")) check("never past the edge", std::to_string(cols) + ": " + c, "");
    if (!failed) std::puts("testrows_test: ok");
    return failed ? 1 : 0;
}
