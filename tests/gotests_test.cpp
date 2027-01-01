// Go's tests: what go test lists and prints read, the commands that run and
// build them, the tests in a file (gotests.hpp, buildgo.cpp).
#include <cstdio>
#include <regex>
#include <string>

#include "buildscan.hpp"
#include "gotests.hpp"

using namespace blit;

static int failed = 0;
static void is(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL %s\n  got:  %s\n  want: %s\n", what.c_str(), got.c_str(), want.c_str());
    ++failed;
}

// (As Go 1.27 prints them.)
static const char* const kList =
    "blit-package example.com/shapes/bad /p/my shapes/bad\n"
    "blit-package example.com/shapes/broken /p/my shapes/broken\n"
    "blit-package example.com/shapes/geo /p/my shapes/geo\n"
    "blit-package example.com/shapes/none /p/my shapes/none\n"
    "# example.com/shapes/broken [example.com/shapes/broken.test]\n"
    "broken/b_test.go:3:28: undefined: undefinedThing\n"
    "TestBoom\n"
    "ok  \texample.com/shapes/bad\t0.002s\n"
    "FAIL\texample.com/shapes/broken [build failed]\n"
    "said by TestMain\n"
    "TestAdds\n"
    "FuzzAdd\n"
    "ExampleAdd\n"
    "ok  \texample.com/shapes/geo\t0.002s\n"
    "?   \texample.com/shapes/none\t[no test files]\n"
    "FAIL\n";

static const char* const kRun =
    "# example.com/shapes/broken [example.com/shapes/broken.test]\n"
    "broken/b_test.go:3:28: undefined: undefinedThing\n"
    "=== RUN   TestBoom\n"
    "--- FAIL: TestBoom (0.00s)\n"
    "panic: runtime error: invalid memory address or nil pointer dereference [recovered, repanicked]\n"
    "[signal SIGSEGV: segmentation violation code=0x1 addr=0x0 pc=0x543902]\n"
    "\n"
    "goroutine 18 [running]:\n"
    "testing.tRunner.func1.2({0x6b8f20, 0x6f1050})\n"
    "\t/usr/local/go/src/testing/testing.go:2125 +0x232\n"
    "panic({0x6b8f20?, 0x6f1050?})\n"
    "\t/usr/local/go/src/runtime/panic.go:859 +0x125\n"
    "example.com/shapes/bad.TestBoom(0x14e99bee2248?)\n"
    "\t/p/bad/bad_test.go:7 +0x2\n"
    "testing.tRunner(0x14e99bee2248, 0x6d6a30)\n"
    "\t/usr/local/go/src/testing/testing.go:2195 +0xea\n"
    "FAIL\texample.com/shapes/bad\t0.004s\n"
    "FAIL\texample.com/shapes/broken [build failed]\n"
    "=== RUN   TestAdds\n"
    "    geo_test.go:8: a note\n"
    "--- PASS: TestAdds (0.00s)\n"
    "=== RUN   TestFails\n"
    "    geo_test.go:11: got 2,\n"
    "        want 3\n"
    "    geo_test.go:12: again\n"
    "--- FAIL: TestFails (1.25s)\n"
    "=== RUN   TestSkips\n"
    "    geo_test.go:15: no network\n"
    "--- SKIP: TestSkips (0.00s)\n"
    "=== RUN   TestSub\n"
    "=== RUN   TestSub/one_two\n"
    "    geo_test.go:18: inner\n"
    "=== RUN   TestSub/fine\n"
    "=== PAUSE TestSub/fine\n"
    "=== CONT  TestSub/fine\n"
    "--- FAIL: TestSub (0.00s)\n"
    "    --- FAIL: TestSub/one_two (0.00s)\n"
    "    --- PASS: TestSub/fine (0.00s)\n"
    "=== RUN   TestPrints\n"
    "half a line--- PASS: TestPrints (0.00s)\n"
    "=== RUN   ExampleAdd\n"
    "--- FAIL: ExampleAdd (0.00s)\n"
    "got:\n"
    "3\n"
    "want:\n"
    "4\n"
    "FAIL\n"
    "FAIL\texample.com/shapes/geo\t0.002s\n"
    "?   \texample.com/shapes/none\t[no test files]\n"
    "FAIL\n";

// The same without -v: the failed ones alone, what each logged after its line.
static const char* const kQuiet =
    "--- FAIL: TestFails (0.00s)\n"
    "    geo_test.go:11: got 2,\n"
    "        want 3\n"
    "--- FAIL: TestSub (0.00s)\n"
    "    --- FAIL: TestSub/one_two (0.00s)\n"
    "        geo_test.go:18: inner\n"
    "FAIL\n"
    "FAIL\texample.com/shapes/geo\t0.002s\n"
    "ok  \texample.com/shapes/other\t0.002s\n"
    "FAIL\n";

static const char* const kSlow =
    "=== RUN   TestQuick\n"
    "--- PASS: TestQuick (0.00s)\n"
    "=== RUN   TestSlow\n"
    "panic: test timed out after 1s\n"
    "\trunning tests:\n"
    "\t\tTestSlow (1s)\n"
    "\n"
    "goroutine 17 [running]:\n"
    "testing.(*M).startAlarm.func1()\n"
    "\t/usr/local/go/src/testing/testing.go:2682 +0x345\n"
    "created by time.goFunc\n"
    "\t/usr/local/go/src/time/sleep.go:215 +0x2d\n"
    "\n"
    "goroutine 7 [sleep]:\n"
    "time.Sleep(0x2540be400)\n"
    "\t/usr/local/go/src/runtime/time.go:363 +0x145\n"
    "example.com/shapes/geo.TestSlow(0xc000003a40)\n"
    "\t/p/geo/geo_test.go:30 +0x1a\n"
    "FAIL\texample.com/shapes/geo\t1.006s\n";

static std::string results(const char* text) {
    std::string out;
    for (const TestOutcome& o : parse_go_test_output(text)) {
        const char* const how[] = {"not run", "passed", "FAILED", "skipped"};
        out += o.classname + " " + o.name + " " + how[o.result] + (o.message.empty() ? "" : ": " + o.message) + "\n";
    }
    return out;
}

static std::string problems(const char* text, std::string* counts) {
    BuildScan scan("/p", [](const std::string& p) { return p == "/p/geo/geo_test.go" || p == "/p/broken/b_test.go" || p == "/p/bad/bad_test.go"; });
    scan.feed(text);
    scan.finish();
    std::string out;
    for (const BuildProblem& p : scan.found()) out += p.path + ":" + std::to_string(p.line) + " " + p.message + " (" + std::to_string(p.out_line) + ")\n";
    const BuildScan::Outcome& o = scan.outcome();
    *counts = std::to_string(o.passed) + " passed, " + std::to_string(o.failed) + " failed, " + std::to_string(o.skipped) + " skipped";
    return out;
}

static std::string suite_around(u32 line) {
    const TestClass c = go_class_around("package shop\n\ntype CartSuite struct {\n\tsuite.Suite\n}\n\nfunc (s *CartSuite) TestAdds() {\n\ts.Equal(3, 1+2)\n}\n\nfunc TestCartSuite(t *testing.T) {\n\tsuite.Run(t, new(CartSuite))\n}\n\n"
                                        "func TestAlone(t *testing.T) {\n}\n\nfunc (c Cart) Total() int { return 0 }\n",
                                        line);
    std::string out = c.name + ":";
    for (const u32 l : c.lines) out += " " + std::to_string(l);
    return out;
}

int main() {
    is("a testify suite's method: the test that runs it", suite_around(7), "CartSuite: 10");
    is("its type", suite_around(3), "CartSuite: 10");
    is("a test in no suite, a type that is none", suite_around(15) + " " + suite_around(17), ": :");
    std::vector<TestCase> t = go_test_adapter().list(kList);
    std::string listed;
    for (const TestCase& c : t) listed += c.id + " in " + c.home + "\n";
    is("the list: each package's, by its folder", listed,
       "example.com/shapes/bad.TestBoom in /p/my shapes/bad\nexample.com/shapes/geo.TestAdds in /p/my shapes/geo\n"
       "example.com/shapes/geo.FuzzAdd in /p/my shapes/geo\nexample.com/shapes/geo.ExampleAdd in /p/my shapes/geo\n");
    if (t.size() != 4) return 1;
    const std::string chosen = go_test_adapter().run({&t[1], &t[0], &t[2]}, false, "/tmp/r");
    is("some: a command for each package", chosen.substr(chosen.find("r=0; ") + 5, chosen.find("echo $r") - chosen.find("r=0; ") - 5),
       "go test -v -count=1 -run '^(TestAdds|FuzzAdd)$' example.com/shapes/geo || r=$?; go test -v -count=1 -run '^(TestBoom)$' example.com/shapes/bad || r=$?; ");
    is("all: the module's, or a workspace's", std::to_string(go_test_adapter().run({}, true, "/tmp/r").find("go test -v -count=1 \"$@\"") != std::string::npos), "1");
    is("a program to debug: one place for each", std::to_string(go_test_adapter().build(t[1]) == go_test_adapter().build(t[2])) + std::to_string(go_test_adapter().build(t[0]) != go_test_adapter().build(t[1])), "11");
    std::vector<std::string> env;
    is("and where it was built", go_test_adapter().built(t[1], "go: downloading x\nblit-program /h/.cache/go build/blit-tests/1/geo.test\n", &env), "/h/.cache/go build/blit-tests/1/geo.test");
    is("the arguments that run it alone", t[1].command[1] + " " + t[1].command[2], "-test.run=^TestAdds$ -test.v");
    is("a definition's test, in its package's folder alone", std::to_string(go_test_adapter().defined(t[1], "/p/my shapes/geo/geo_test.go", "TestAdds")) + std::to_string(go_test_adapter().defined(t[1], "/p/my shapes/bad/geo_test.go", "TestAdds")), "10");
    is("a _test.go file is Go's", std::to_string(test_adapter_for("/p/geo_test.go") == &go_test_adapter()) + std::to_string(test_adapter_for("/p/geo.go") == nullptr), "11");

    is("what -v prints", results(kRun),
       "example.com/shapes/bad TestBoom FAILED: panic: runtime error: invalid memory address or nil pointer dereference\n"
       "example.com/shapes/geo TestAdds passed\n"
       "example.com/shapes/geo TestFails FAILED: got 2, want 3; again\n"
       "example.com/shapes/geo TestSkips skipped: no network\n"
       "example.com/shapes/geo TestSub FAILED: one_two: inner\n"
       "example.com/shapes/geo TestPrints passed\n"
       "example.com/shapes/geo ExampleAdd FAILED: got 3, want 4\n");
    for (const TestOutcome& o : parse_go_test_output(kRun)) {
        if (o.name == "TestFails") is("a failure's own text", o.failure_text + " " + std::to_string(o.seconds).substr(0, 4), "    geo_test.go:11: got 2,\n        want 3\n    geo_test.go:12: again 1.25");
        if (o.name == "ExampleAdd") is("an example's", o.failure_text, "got:\n3\nwant:\n4");
    }
    // (A Go that does not know its own source's places: gccgo's, its library's debug information taken out.)
    const std::string nowhere = std::regex_replace(std::string(kQuiet), std::regex(R"(geo_test\.go:\d+)"), "???:1");
    is("what a test said, where is not known", results(nowhere.c_str()),
       "example.com/shapes/geo TestFails FAILED: got 2, want 3\nexample.com/shapes/geo TestSub FAILED: one_two: inner\n");
    std::string counts;
    is("  no place to list it at", problems(nowhere.c_str(), &counts), "");
    is("its problems, each at its line, a file by its package's folder", problems(kRun, &counts),
       "/p/broken/b_test.go:3 undefined: undefinedThing (2)\n"
       "/p/bad/bad_test.go:7 panic: runtime error: invalid memory address or nil pointer dereference (TestBoom) (5)\n"
       "/p/geo/geo_test.go:11 got 2, want 3 (TestFails) (23)\n"
       "/p/geo/geo_test.go:12 again (TestFails) (25)\n"
       "/p/geo/geo_test.go:18 inner (TestSub/one_two) (32)\n");
    is("and its count, the tests' own", counts, "2 passed, 4 failed, 1 skipped");
    is("without -v", problems(kQuiet, &counts), "/p/geo/geo_test.go:11 got 2, want 3 (TestFails) (2)\n/p/geo/geo_test.go:18 inner (TestSub/one_two) (6)\n");
    is("the failed ones' count", counts, "0 passed, 2 failed, 0 skipped");
    is("one that ran out of time", results(kSlow), "example.com/shapes/geo TestQuick passed\nexample.com/shapes/geo TestSlow FAILED: panic: test timed out after 1s\n");
    is("where it was", problems(kSlow, &counts), "/p/geo/geo_test.go:30 panic: test timed out after 1s (TestSlow) (4)\n");
    is("a program that ended in a test", results("=== RUN   TestExits\nFAIL\tx/y\t0.01s\n"), "x/y TestExits FAILED: failed, and did not say why\n");
    is("a run that was stopped", results("=== RUN   TestExits\n"), "");
    is("another tool's lines", results("--- FAIL: something else\n=== RUN things\nok  then\n"), "");

    std::string defs;
    for (const auto& [line, name] : find_go_tests("package geo\n\nfunc TestMain(m *testing.M) { }\nfunc TestAdds(t *testing.T) {\n}\n/*\nfunc TestOld(t *testing.T) {\n*/\nconst s = `\nfunc TestText(t *testing.T) {\n`\nfunc Testify(t *testing.T) {}\nfunc FuzzAdd(f *testing.F) {}\nfunc ExampleAdd() {\nfunc BenchmarkAdd(b *testing.B) {}\nfunc (s *S) TestOf(t *testing.T) {}\n"))
        defs += std::to_string(line) + " " + name + " ";
    is("the tests in a file", defs, "3 TestAdds 12 FuzzAdd 13 ExampleAdd ");
    if (!failed) std::printf("gotests: ok\n");
    return failed != 0;
}
