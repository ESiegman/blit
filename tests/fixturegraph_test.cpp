// Fixtures as a graph (fixturegraph.hpp): what blit's pytest plugin writes
// read, CTest's from its tests' properties, which ones cost enough to be
// marked, and the diagram tab's page made of both.
#include <cstdio>
#include <string>
#include <vector>

#include "fixturegraph.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void has(const std::string& what, const std::string& text, const std::string& part) {
    if (text.find(part) == std::string::npos) check(what, text, "... " + part + " ...");
}

static std::string shown(const FixtureGraph& g) {
    std::string out = g.runner + " " + std::to_string(g.tests) + (g.ran ? " ran" : "");
    for (const Fixture& f : g.fixtures) {
        out += " | " + f.name + " " + f.scope + " " + std::to_string(f.tests) + "x" + std::to_string(f.setups) + (f.own ? "" : " not its own") + " w" + std::to_string(fixture_weight(g, f));
        for (const size_t n : f.needs) out += " <- " + g.fixtures[n].name;
    }
    return out;
}

// (What the plugin writes, its times made round.)
static constexpr const char* kPytest = R"({"tests": 6, "workers": 0, "fixtures": [
 {"name": "db", "scope": "session", "file": "/p/conftest.py", "line": 4, "in": "", "params": false, "needs": [], "tests": 5, "where": {"test_a.py": 1, "sub/test_b.py": 4}, "setups": 1, "setup": 2.0, "teardown": 0.4, "key": "db"},
 {"name": "user", "scope": "function", "file": "/p/conftest.py", "line": 12, "in": "", "params": false, "needs": ["db"], "tests": 4, "where": {"sub/test_b.py": 4}, "setups": 4, "setup": 0.4, "teardown": 0, "key": "user"},
 {"name": "user", "scope": "function", "file": "/p/sub/conftest.py", "line": 3, "in": "sub", "params": false, "needs": ["user", "gone"], "tests": 1, "where": {"sub/test_b.py": 1}, "setups": 1, "setup": 0.0001, "teardown": 0, "key": "user2"},
 {"name": "_xunit_setup_module_fixture_test_a", "scope": "module", "file": "/p/.venv/lib/site-packages/_pytest/python.py", "line": 546, "in": "", "params": false, "needs": [], "tests": 1, "where": {"test_a.py": 1}, "setups": 1, "setup": 0, "teardown": 0, "key": "x"}
]})";

static void test_pytest() {
    FixtureGraph g;
    check("read", pytest_fixtures_read(kPytest, "/p", &g) ? shown(g) : "no",
          "pytest 6 ran | db session 5x1 w2 | user function 4x4 w1 <- db | user function 1x1 w0 <- user | setup_module module 1x1 not its own w0");
    const DiagramPage page = fixture_page({g}, "ssh://lab");
    const std::string& s = page.diagrams[0].source;
    has("the slow one stands out", s, "f0[\"db<br/>session \xC2\xB7 5 tests<br/>2.40 s\"]:::bad\n");
    has("a lesser one", s, "f1[\"user<br/>function \xC2\xB7 4 tests<br/>400 ms in 4 setups\"]:::warn\n");
    has("an arrow to what needs it", s, "f0 --> f1\n");
    has("to the one that takes its place", s, "f1 --> f2\n");
    has("the runner's own, set apart", s, "f3(\"setup_module<br/>module \xC2\xB7 1 test<br/>under 1 ms\"):::away\n");
    const DiagramNode& db = page.nodes[0];
    check("the costliest is first", db.about, "db: 5 tests (sub/test_b.py 4, test_a.py) \xC2\xB7 setup 2.00 s, teardown 400 ms, 86% of all fixtures' time");
    check("and where it is written", db.file + ":" + std::to_string(db.line), "ssh://lab/p/conftest.py:4");
    has("the table", page.details, "| [db](ssh://lab/p/conftest.py#L4) | session | 5 | 1 | 2.00 s | 400 ms | 86% |\n");
    has("what sharing it would save", page.details, "- **user** was set up 4 times: shared by its tests, with a wider scope, it would cost up to 300 ms less.");
    has("the whole", page.diagrams[0].about, "4 fixtures of 6 tests, 2.80 s setting them up and taking them down.");
    check("not JSON", pytest_fixtures_read("no tests ran", "/p", &g) ? "read" : "no", "no");
    check("no run yet", pytest_fixtures_read(R"({"tests": 2, "fixtures": [{"name": "a", "scope": "function", "tests": 2, "setups": 0, "key": "a"}]})", "/p", &g) ? fixture_page({g}, "").diagrams[0].about : "no",
          "1 fixture of 2 tests. Run the tests to see what each costs.");
}

static TestCase ctest(const std::string& name, double seconds, std::vector<std::pair<std::string, std::vector<std::string>>> shared) {
    TestCase t;
    t.id = t.name = name;
    t.dir = "/b";
    t.result = TestCase::kPassed;
    t.seconds = seconds;
    t.ctest_shared = std::move(shared);
    return t;
}

static void test_ctest() {
    std::vector<TestCase> tests = {ctest("start", 1.5, {{"FIXTURES_SETUP", {"server"}}, {"FIXTURES_REQUIRED", {"disk"}}}), ctest("stop", 0.5, {{"FIXTURES_CLEANUP", {"server"}}}),
                                   ctest("format", 0.01, {{"FIXTURES_SETUP", {"disk"}}}), ctest("ping", 0.1, {{"FIXTURES_REQUIRED", {"server"}}}), ctest("read", 0.1, {{"FIXTURES_REQUIRED", {"disk"}}}),
                                   ctest("plain", 0.1, {})};
    const FixtureGraph g = ctest_fixtures(tests);
    check("CTest's", shown(g), "CTest 3 ran | server run 1x1 w2 <- disk | disk run 2x1 w0");
    check("its cost, with the cleanup", fixture_time(g.fixtures[0].cost()), "2.00 s");
    // The same names in another build folder are other fixtures.
    for (size_t i = 0, n = tests.size(); i < n; ++i) tests.push_back(tests[i]), tests.back().dir = "/other", tests.back().result = TestCase::kNotRun;
    check("two build folders'", shown(ctest_fixtures(tests)), "CTest 6 ran | server run 1x1 w2 <- disk | disk run 2x1 w0 | server run 1x0 w0 <- disk | disk run 2x0 w0");
    check("none", shown(ctest_fixtures({ctest("plain", 1, {})})), "CTest 1");
}

static void test_many() {
    FixtureGraph g;
    g.runner = "pytest", g.ran = true, g.tests = 100;
    for (int i = 0; i < 80; ++i) {
        Fixture f;
        f.name = "f" + std::to_string(i), f.scope = "function", f.tests = static_cast<u32>(i + 1), f.setups = 1, f.setup = i == 0 ? 3 : 0;
        g.fixtures.push_back(std::move(f));
    }
    const DiagramPage page = fixture_page({g}, "");
    check("the most drawn", std::to_string(page.nodes.size()), "50");
    has("the slow one among them", page.diagrams[0].source, "f0[\"f0<br/>function \xC2\xB7 1 test<br/>3.00 s\"]:::bad");
    has("all in the table", page.details, "| `f1` | function | 2 |");
    check("times", fixture_time(0) + ", " + fixture_time(0.0345) + ", " + fixture_time(0.9996) + ", " + fixture_time(75), "under 1 ms, 34 ms, 1.00 s, 75.00 s");
}

int main() {
    test_pytest();
    test_ctest();
    test_many();
    if (!failed) std::printf("fixturegraph: all good\n");
    return failed ? 1 : 0;
}
