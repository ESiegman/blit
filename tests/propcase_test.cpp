// A property-based test's failing case (propcase.hpp): read out of what
// Hypothesis (its older words and its newer ones, several failures at once,
// a state machine) and RapidCheck print, the run that replays it, and the
// case written into a test's file as an @example, or why it cannot be.
#include <cstdio>
#include <string>
#include <vector>

#include "propcase.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}

static std::string read(std::string_view text) {
    std::string out;
    for (const PropCase& c : prop_cases(text)) {
        out += (out.empty() ? "" : " | ") + std::string(c.library->name) + " " + c.shown;
        if (!c.said.empty()) out += " <" + c.said + ">";
        for (const auto& [name, value] : c.args) out += " " + name + ":" + value;
        if (c.written) out += " written";
        if (c.drawn) out += " drawn";
        if (c.token.empty() && c.seed.empty()) continue;
        const PropReplay r = c.library->replay(c);
        for (const std::string& e : r.env) out += " env " + e;
        for (const std::string& a : r.pytest) out += " arg " + a;
    }
    return out;
}

// pytest 9.2 and Hypothesis 6.177's, as a JUnit report has it.
static constexpr const char* kNew = R"(xs = [1000], s = '0'

    def test_sum(xs, s):
>       assert sum(xs) < 1000 or not s
E       AssertionError: assert (1000 < 1000 or not '0')
E       Failing test case: test_sum(
E           xs=[1000],
E           s='a, (b # c',  # or any other generated value
E       )
E       
E       You can reproduce this test case by temporarily adding @reproduce_failure('6.177.3', b'AEFk+/=') as a decorator on your test function

test_a.py:7: AssertionError)";

static void test_read() {
    check("Hypothesis's", read(kNew),
          "Hypothesis test_sum(xs=[1000], s='a, (b # c') <AssertionError: assert (1000 < 1000 or not '0')> xs:[1000] s:'a, (b # c' env BLIT_REPLAY=6.177.3 AEFk+/=");
    check("its older words", read("E   Falsifying example: test_db(\nE       db={},\nE       x=100,\nE   )\nE   \nE   You can reproduce this example by temporarily adding @reproduce_failure('6.80.0', b'AAAAyA==') as a decorator on your test case\n"),
          "Hypothesis test_db(db={}, x=100) db:{} x:100 env BLIT_REPLAY=6.80.0 AAAAyA==");
    check("two failures of one test", read("  +-+---------------- 1 ----------------\n    | Traceback (most recent call last):\n    | KeyError: 'y'\n    | Failing test case: test_two(\n    |     a=-11,\n    | )\n    | \n"
                                           "    | You can reproduce this test case by temporarily adding @reproduce_failure('6.1', b'AA') as a decorator\n    +---------------- 2 ----------------\n    | ValueError: x\n"
                                           "    | Failing test case: test_two(\n    |     a=11,\n    | )\n    | \n    | You can reproduce this test case by temporarily adding @reproduce_failure('6.1', b'BB') as a decorator\n"),
          "Hypothesis test_two(a=-11) <KeyError: 'y'> a:-11 env BLIT_REPLAY=6.1 AA | Hypothesis test_two(a=11) <ValueError: x> a:11 env BLIT_REPLAY=6.1 BB");
    check("a state machine's steps", read("E       Falsifying example:\nE       state = M()\nE       state.inc(k=7)\nE       state.teardown()\nE       \nE       You can reproduce this example by temporarily adding @reproduce_failure('6.80.0', b'AA==') as\n"),
          "Hypothesis state = M(); state.inc(k=7); state.teardown() drawn env BLIT_REPLAY=6.80.0 AA==");
    check("the same, in newer words", read("Failing test case: <state machine>\nstate = M()\nstate.teardown()\n"), "Hypothesis state = M(); state.teardown() drawn");
    check("data drawn as it runs", read("E       Failing test case: test_d(\nE           data=data(...),\nE       )\nE       Draw 1: 7\n"), "Hypothesis test_d(data=data(...)) data:data(...) drawn");
    check("one the file has", read("E   Falsifying explicit example: test_a(\nE       n=3,\nE   )\n"), "Hypothesis test_a(n=3) n:3 written");
    check("a seed alone", read("Unreliable test timings!\nYou can reproduce this failure by adding @seed(302934307671667531413257853548643485645) to this test or by running pytest with --hypothesis-seed=302934307671667531413257853548643485645."),
          "Hypothesis the cases of seed 302934307671667531413257853548643485645 drawn arg --hypothesis-seed=302934307671667531413257853548643485645");
    check("said twice: once", read("E   Failing test case: test_a(\nE       n=3,\nE   )\n---- Hypothesis ----\nFailing test case: test_a(\n    n=3,\n)\n"), "Hypothesis test_a(n=3) n:3");
    check("cut short: none", read("E   Failing test case: test_a(\nE       n=[1, 2"), "");
    check("no property", read("E   assert 1 == 2\nFailing test case reported"), "");
    const std::string rapid = "Using configuration: seed=9928307433081493900\n\n- sorting\nFalsifiable after 12 tests and 10 shrinks\n\nstd::tuple<std::vector<int>>:\n([1, 0])\n\nmain.cpp:12:\nRC_ASSERT(sorted(v))\n\nExpands to:\nfalse\n";
    check("RapidCheck's, by its seed", read(rapid), "RapidCheck std::tuple<std::vector<int>>: ([1, 0]) <main.cpp:12: RC_ASSERT(sorted(v))> env RC_PARAMS=seed=9928307433081493900");
    const std::string end = "Some of your RapidCheck properties had failures. To reproduce these, run with:\nRC_PARAMS=\"reproduce=BwQ3-_x\"\n";
    check("and by its own words for it", read(rapid + end), "RapidCheck std::tuple<std::vector<int>>: ([1, 0]) <main.cpp:12: RC_ASSERT(sorted(v))> env RC_PARAMS=reproduce=BwQ3-_x");
    check("what the run says of all of them", prop_run_lines(rapid + end), "Using configuration: seed=9928307433081493900\nRC_PARAMS=\"reproduce=BwQ3-_x\"\n");
    check("the same failure, at another address", prop_same_failure("<Box at 0x7f12ab> != 3", "<Box at 0x55e0> != 3") ? "same" : "other", "same");
    check("the case below the first one", prop_same_failure("assert 3 < 3\nFalsifying example: test_a(\n    n=3,\n)", "assert 3 < 3") ? "same" : "other", "same");
    check("a longer message", prop_same_failure("assert 3 < 3", "assert 3 < 31") ? "same" : "other", "other");
    check("another", prop_same_failure("assert 3 < 3", "assert 4 < 3") ? "same" : "other", "other");
}

// A file with a case written into the test on line `def`, or why not.
static std::string written(const std::string& text, u32 def, const std::string& call, u32* at = nullptr) {
    const std::vector<PropCase> c = prop_cases("Falsifying example: " + call + "\n");
    if (c.empty()) return "no case";
    std::vector<TextChange> changes;
    u32 line = 0;
    std::string why;
    if (!c[0].library->write(text, def, c[0], &changes, &line, &why)) return "no: " + why;
    if (at) *at = line;
    return apply_changes(text, changes);
}

static void test_write() {
    const std::string head = "from hypothesis import given, strategies as st\n\n\n";
    u32 at = 0;
    check("above @given, imported in its place", written(head + "@given(st.integers())\ndef test_a(n):\n    pass\n", 4, "test_a(\n    n=3,  # or any other generated value\n)", &at),
          "from hypothesis import example, given, strategies as st\n\n\n@example(n=3)\n@given(st.integers())\ndef test_a(n):\n    pass\n");
    check("the line it is on", std::to_string(at), "3");
    check("a method: no self, no fixture; its other decorators", written("import hypothesis\nclass TestK:\n    @hypothesis.settings(\n        max_examples=5,\n    )\n    @hypothesis.given(\n        hypothesis.strategies.text(),\n    )\n    # slow\n    @mark\n    def test_m(self, db, s):\n        pass\n", 10, "test_m(self=<x.TestK object at 0x7f>, db={}, s='it\\'s')"),
          "import hypothesis\nclass TestK:\n    @hypothesis.settings(\n        max_examples=5,\n    )\n    @hypothesis.example(s='it\\'s')\n    @hypothesis.given(\n        hypothesis.strategies.text(),\n    )\n    # slow\n    @mark\n    def test_m(self, db, s):\n        pass\n");
    check("strategies by name, an import over lines", written("from hypothesis import (\n    Phase,\n    given,\n)\n@given(b=x(), a=y(1, 2))\ndef test_b(a, b, *, c=(1, 2)): pass\n", 5, "test_b(a=1, b=[(2, 'x')], c=9)"),
          "from hypothesis import (\n    Phase,\n    example, given,\n)\n@example(b=[(2, 'x')], a=1)\n@given(b=x(), a=y(1, 2))\ndef test_b(a, b, *, c=(1, 2)): pass\n");
    check("nan, and a class not imported yet", written("from __future__ import annotations\n" + head + "@given(st.floats(), st.decimals())\ndef test_c(f, d): pass\n", 5, "test_c(f=[nan, -inf], d=Decimal('NaN'))", &at),
          "from __future__ import annotations\nfrom decimal import Decimal\nfrom hypothesis import example, given, strategies as st\n\n\n@example(f=[float(\"nan\"), -float(\"inf\")], d=Decimal('NaN'))\n@given(st.floats(), st.decimals())\ndef test_c(f, d): pass\n");
    check("the line it is then on", std::to_string(at), "5");
    check("a long one, an argument a line", written(head + "@given(...)\ndef test_l(a: str, b: str): pass\n", 4, "test_l(a='" + std::string(60, 'x') + "', b='" + std::string(40, 'y') + "')"),
          "from hypothesis import example, given, strategies as st\n\n\n@example(\n    a='" + std::string(60, 'x') + "',\n    b='" + std::string(40, 'y') + "',\n)\n@given(...)\ndef test_l(a: str, b: str): pass\n");
    const std::string has = "from hypothesis import example, given\n@given(st.integers())\n@example(\n    n=3,\n)\ndef test_a(n): pass\n";
    check("one it has already", written(has, 5, "test_a(n=3)"), "no: It is written in the test's file already");
    check("another beside it", written(has, 5, "test_a(n=4)"), "from hypothesis import example, given\n@example(n=4)\n@given(st.integers())\n@example(\n    n=3,\n)\ndef test_a(n): pass\n");
    check("an object with no code of its own", written(head + "@given(boxes())\ndef test_o(b): pass\n", 4, "test_o(b=<x.Box object at 0x7fb6>)"), "no: b is <x.Box object at 0x7fb6>, which is not code that makes it: the case can be replayed");
    check("a class of its own that the file has", written(head + "class Box: pass\n@given(boxes())\ndef test_o(b): pass\n", 5, "test_o(b=Box(5))"),
          "from hypothesis import example, given, strategies as st\n\n\nclass Box: pass\n@example(b=Box(5))\n@given(boxes())\ndef test_o(b): pass\n");
    check("one it has not", written(head + "@given(boxes())\ndef test_o(b): pass\n", 4, "test_o(b=Box(5))"), "no: b is made with Box, which the test's file does not import");
    check("the class datetime, where the case has the module", written("from datetime import datetime\n" + head + "@given(st.dates())\ndef test_t(d): pass\n", 5, "test_t(d=datetime.date(2000, 1, 1))"),
          "no: The case names the module datetime, and in this file datetime is the class: import the module, then save it");
    check("a parameter it no longer has", written(head + "@given(st.integers())\ndef test_a(m): pass\n", 4, "test_a(n=3)"), "no: The case has no m: the test has changed since it failed");
    check("no @given", written("def test_a(n): pass\n", 0, "test_a(n=3)"), "no: No @given is above the test");
    check("steps", written(head, 0, "\nstate = M()\nstate.teardown()\n"), "no: This case is a run of steps, not arguments: it can be replayed, not written as an @example");
    check("a file with CRLF", written("import x\r\nfrom hypothesis import given\r\n@given(x.y())\r\ndef test_a(n): pass\r\n", 3, "test_a(n=3)"),
          "import x\r\nfrom hypothesis import example, given\r\n@example(n=3)\r\n@given(x.y())\r\ndef test_a(n): pass\r\n");
}

int main() {
    test_read();
    test_write();
    if (!failed) std::printf("propcase: all good\n");
    return failed ? 1 : 0;
}
