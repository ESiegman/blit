// A test run's last words read (testtally.hpp).
#include "testtally.hpp"

#include <algorithm>
#include <cstdlib>

#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kNone = std::string_view::npos;
constexpr size_t kMostNames = 1000;

using Lines = std::vector<std::string_view>;

// The number right before `word` in a line ("3 failed" for "failed"); false: none.
bool before(std::string_view line, std::string_view word, u32* out) {
    for (size_t at = line.find(word); at != kNone; at = line.find(word, at + 1)) {
        size_t e = at;
        while (e > 0 && line[e - 1] == ' ') --e;
        size_t s = e;
        while (s > 0 && line[s - 1] >= '0' && line[s - 1] <= '9') --s;
        if (s == e || e == at || e - s > 9) continue;
        *out = static_cast<u32>(std::strtoul(std::string(line.substr(s, e - s)).c_str(), nullptr, 10));
        return true;
    }
    return false;
}

// (And right after it: "failures=2".)
bool after(std::string_view line, std::string_view word, u32* out) {
    const size_t at = line.find(word);
    if (at == kNone) return false;
    size_t e = at + word.size();
    const size_t s = e;
    while (e < line.size() && line[e] >= '0' && line[e] <= '9') ++e;
    if (s == e || e - s > 9) return false;
    *out = static_cast<u32>(std::strtoul(std::string(line.substr(s, e - s)).c_str(), nullptr, 10));
    return true;
}

void name(TestTally* t, std::string_view s) {
    s = str_trim(s);
    if (!s.empty() && t->names.size() < kMostNames && std::ranges::find(t->names, s) == t->names.end()) t->names.emplace_back(s);
}

// "75% tests passed, 1 tests failed out of 4", then "3 - lexer (Failed)" for each.
bool ctest(const Lines& lines, TestTally* t) {
    bool any = false, listing = false;
    for (const std::string_view l : lines) {
        u32 of = 0, failed = 0;
        if (l.contains("% tests passed") && before(l, "tests failed", &failed) && after(l, "out of ", &of)) {
            any = true, t->names.clear();
            t->failed = failed, t->passed = of - std::min(of, failed), t->skipped = 0;
        } else if (any && l.starts_with("The following tests FAILED")) {
            listing = true;
        } else if (any && l.starts_with("The following tests did not run")) {
            listing = false;
        } else if (any && (l.starts_with(' ') || l.starts_with('\t'))) {
            const size_t dash = l.find(" - "), open = l.rfind(" (");
            if (dash == kNone || open == kNone || open < dash + 3) continue;
            if (listing) name(t, l.substr(dash + 3, open - dash - 3));
            else if (l.ends_with("(Skipped)") || l.ends_with("(Disabled)")) ++t->skipped;
        }
    }
    // (CTest counts one that was skipped with those that passed; one disabled it does not count.)
    u32 skipped = 0;
    for (const std::string_view l : lines) skipped += any && !l.contains("***") && str_trim(l).ends_with("(Skipped)");
    t->passed -= std::min(t->passed, skipped);
    return any;
}

// "===== 1 failed, 2 passed, 1 skipped in 0.12s =====", and "FAILED tests/test_a.py::test_b - why".
bool pytest(const Lines& lines, TestTally* t) {
    bool any = false;
    for (const std::string_view l : lines) {
        const std::string_view s = str_trim(l, "= \t");
        u32 n = 0;
        const bool timed = !s.empty() && s[0] >= '0' && s[0] <= '9' && s.contains(" in ") && (s.ends_with('s') || s.ends_with(')'));
        if (timed && (before(s, "passed", &n) || before(s, "failed", &n) || before(s, "error", &n) || before(s, "skipped", &n))) {
            u32 errors = 0;
            t->passed = t->failed = t->skipped = 0;
            (void)before(s, "passed", &t->passed), (void)before(s, "failed", &t->failed), (void)before(s, "skipped", &t->skipped);
            if (before(s, "error", &errors)) t->failed += errors;
            any = true;
        } else if (l.starts_with("FAILED ") || l.starts_with("ERROR ")) {
            const std::string_view what = l.substr(l.find(' ') + 1);
            if (what.contains("::")) name(t, what.substr(0, what.find(" - ")));
        }
    }
    return any;
}

// "test result: ok. 5 passed; 0 failed; 1 ignored; ..." for each program, and "test parser::empty ... FAILED".
bool cargo(const Lines& lines, TestTally* t) {
    bool any = false;
    for (const std::string_view l : lines) {
        if (l.starts_with("test result: ")) {
            u32 p = 0, f = 0, i = 0;
            if (!before(l, "passed", &p) || !before(l, "failed", &f)) continue;
            (void)before(l, "ignored", &i);
            t->passed += p, t->failed += f, t->skipped += i;
            any = true;
        } else if (l.starts_with("test ") && l.ends_with("... FAILED")) {
            name(t, l.substr(5, l.size() - 5 - 10));
        }
    }
    return any;
}

// "[  PASSED  ] 5 tests.", "[  FAILED  ] 2 tests, listed below:" and each by its name.
bool googletest(const Lines& lines, TestTally* t) {
    bool any = false, listing = false;
    for (const std::string_view l : lines) {
        u32 n = 0;
        if (l.starts_with("[  PASSED  ]") && before(l, "test", &n)) t->passed += n, any = true, listing = false;
        else if (l.starts_with("[  SKIPPED ]") && before(l, "test", &n)) t->skipped += n;
        else if (l.starts_with("[  FAILED  ]") && l.contains("listed below") && before(l, "test", &n)) t->failed += n, listing = true;
        else if (l.starts_with("[  FAILED  ]") && listing) name(t, l.substr(12, l.find(", where ", 12) - 12));
    }
    return any;
}

// "test cases: 3 | 2 passed | 1 failed", or "All tests passed (5 assertions in 3 test cases)".
bool catch2(const Lines& lines, TestTally* t) {
    bool any = false;
    for (const std::string_view l : lines) {
        u32 n = 0;
        if (const size_t at = l.find("test cases:"); at != kNone && l.contains('|')) {
            const std::string_view s = l.substr(at);
            if (before(s, "passed", &n)) t->passed += n;
            if (before(s, "failed", &n)) t->failed += n;
            if (before(s, "skipped", &n)) t->skipped += n;
            any = true;
        } else if (l.starts_with("All tests passed (") && before(l, "test case", &n)) {
            t->passed += n, any = true;
        }
    }
    return any;
}

// Vitest's "Tests  1 failed | 5 passed (6)", Jest's "Tests:       1 failed, 5 passed, 6 total".
bool vitest(const Lines& lines, TestTally* t) {
    bool any = false;
    for (const std::string_view l : lines) {
        const std::string_view s = str_trim(l);
        u32 n = 0;
        if ((s.starts_with("Tests ") || s.starts_with("Tests:")) && (before(s, "passed", &n) || before(s, "failed", &n))) {
            t->passed = t->failed = t->skipped = 0;
            (void)before(s, "passed", &t->passed), (void)before(s, "failed", &t->failed), (void)before(s, "skipped", &t->skipped);
            any = true;
        } else if (s.starts_with("\xE2\x97\x8F ") && s.contains(" \xE2\x80\xBA ")) {  // (Jest's "● suite › name")
            name(t, s.substr(4));
        } else if (s.starts_with("FAIL ") && s.contains(" > ")) {  // (Vitest's)
            name(t, s.substr(5));
        }
    }
    return any;
}

// "Ran 5 tests in 0.001s", then "OK" or "FAILED (failures=1, errors=1)", and "FAIL: test_a (mod.Case)".
bool unittest(const Lines& lines, TestTally* t) {
    bool ran = false, any = false;
    u32 of = 0;
    for (const std::string_view l : lines) {
        u32 n = 0;
        if (l.starts_with("Ran ") && l.contains(" in ") && before(l, "test", &n)) {
            ran = true, of = n;
        } else if (ran && (l.starts_with("OK") || l.starts_with("FAILED ("))) {
            u32 f = 0, e = 0, s = 0;
            (void)after(l, "failures=", &f), (void)after(l, "errors=", &e), (void)after(l, "skipped=", &s);
            t->failed = f + e, t->skipped = s, t->passed = of - std::min(of, f + e + s);
            any = true;
        } else if (l.starts_with("FAIL: ") || l.starts_with("ERROR: ")) {
            name(t, l.substr(l.find(' ') + 1));
        }
    }
    return any;
}

// go test -v's "--- PASS: TestSum (0.00s)", of the tests themselves (those in one are in by two more spaces each).
bool go_test(const Lines& lines, TestTally* t) {
    bool any = false;
    for (const std::string_view l : lines) {
        if (!l.starts_with("--- ") || !l.ends_with("s)")) continue;
        const size_t colon = l.find(": ");
        if (colon == kNone) continue;
        const std::string_view how = l.substr(4, colon - 4);
        if (how == "PASS") ++t->passed;
        else if (how == "SKIP") ++t->skipped;
        else if (how == "FAIL") ++t->failed, name(t, l.substr(colon + 2, l.rfind(" (") - colon - 2));
        else continue;
        any = true;
    }
    return any;
}

// (In order: a runner that runs others' programs comes before them, as their output may be in its own.)
constexpr struct {
    const char* name;
    bool (*read)(const Lines&, TestTally*);
} kRunners[] = {
    {"CTest", ctest}, {"pytest", pytest}, {"cargo", cargo}, {"GoogleTest", googletest}, {"Catch2", catch2}, {"Vitest", vitest}, {"unittest", unittest}, {"go", go_test},
};

}  // namespace

TestTally test_tally(std::string_view output) {
    Lines lines;
    for (std::string_view l : str_split(output, '\n')) lines.push_back(str_trim_right(l));
    for (const auto& r : kRunners) {
        TestTally t;
        if (!r.read(lines, &t)) continue;
        t.runner = r.name;
        return t;
    }
    return {};
}

std::string test_tally_text(const TestTally& t) {
    std::string s = std::to_string(t.passed) + " passed";
    if (t.failed) s += ", " + std::to_string(t.failed) + " failed";
    if (t.skipped) s += ", " + std::to_string(t.skipped) + " skipped";
    return s;
}

}  // namespace blit
