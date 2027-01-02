// "Run the test many times" (stressrun.hpp): what is asked for as a line of
// text, in each of its three ways, each framework's seed, the failures read from what frameworks and
// sanitizers write, the rate, the page; and the scripts really run: every
// run with its own seed and folder, the first failure or all of them, one
// that never ends, rr's recordings (by a stand-in of rr's), and nothing left
// behind, however it is stopped.
#include <signal.h>
#include <stdlib.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "process.hpp"
#include "scratch.hpp"
#include "stressrun.hpp"

using namespace blit;

static int failed = 0;

static void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
static void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }

static std::string asked(const std::string& text) {
    StressAsk a;
    std::string why;
    return stress_ask_read(text, &a, &why) ? stress_ask_text(a) : why;
}

static void test_ask() {
    const std::string plain = "1000 runs, 1 a core, 60 s each, stop at first failure";
    check("the text it offers", stress_ask_text({}), plain);
    check("and read back", asked(plain), plain);
    check("in any order, some of it", asked("count all, 16 at once, 50"), "50 runs, 16 at once, 60 s each, count every failure");
    check("a load", asked("2 a core, 4 busy, 2 min, 1 run"), "1 run, 2 a core, 4 busy, 120 s each, stop at first failure");
    check("not a part of it", asked("20 runs, quickly"), "\"quickly\" is not a part of it");
    check("nor a number's", asked("20 parsecs"), "\"20 parsecs\" is not a part of it");
    check("too many", asked("0 runs"), "\"0 runs\": 1 to 1000000");
    check("far too many", asked("99999999999 runs"), "99999999999 is too large");
    check("nothing", asked(" , "), "nothing was asked for");
    check("one at a time", asked("20 runs, one at a time"), "20 runs, one at a time, 60 s each, stop at first failure");
    check("under rr", asked("one at a time, under rr, 20 runs"), "20 runs, one at a time, under rr, 60 s each, stop at first failure");

    // The question's three ways, and a line that names one of them, or none.
    StressAsk one, many, rr;
    one.runs = 100, one.at_once = 1, one.per_core = false, one.seconds = 30;
    rr = one, rr.rr = true;
    const auto answered = [&](const std::vector<StressAsk>& offered, const std::string& line) {
        StressAsk a;
        std::string why;
        return stress_answer_read(line, offered, &a, &why) ? stress_ask_text(a) : why;
    };
    const std::vector<StressAsk> ways = {one, many, rr};
    check("no way named: the first's", answered(ways, "20 runs, count every failure"), "20 runs, one at a time, 30 s each, count every failure");
    check("the first was many", answered({many, one, rr}, "20 runs"), "20 runs, 1 a core, 60 s each, stop at first failure");
    check("many named", answered(ways, "8 at once"), "1000 runs, 8 at once, 60 s each, stop at first failure");
    check("rr named", answered(ways, "under rr, 20 runs"), "20 runs, one at a time, under rr, 30 s each, stop at first failure");
    check("one named, rr first", answered({rr, one, many}, "one at a time"), "100 runs, one at a time, 30 s each, stop at first failure");
    check("rr first, and none named", answered({rr, one, many}, "7 runs"), "7 runs, one at a time, under rr, 30 s each, stop at first failure");
    check("several under rr", answered(ways, "4 at once, under rr"), "100 runs, 4 at once, under rr, 30 s each, stop at first failure");
    check("a wrong line", answered(ways, "soon"), "\"soon\" is not a part of it");
}

static std::string said(const std::string& output, int code = 1) {
    std::string message, where;
    stress_message(output, code, &message, &where);
    return where + " | " + message;
}

static void test_messages() {
    check("GoogleTest", said("[ RUN      ] Race.Counts\n/w/race_test.cpp:21: Failure\nExpected equality of these values:\n  counter\n    Which is: 1998\n  2000\n\n[  FAILED  ] Race.Counts (3 ms)\n"),
          "/w/race_test.cpp:21 | Expected equality of these values: counter (1998), 2000");
    check("Catch2", said("Randomness seeded to: 7\n/w/a.cpp:9: FAILED:\n  CHECK( n == 2 )\nwith expansion:\n  1 == 2\n\n====\n"), "/w/a.cpp:9 | CHECK( n == 2 ) with expansion: 1 == 2");
    check("doctest", said("/w/a.cpp:9: ERROR: CHECK( n == 2 ) is NOT correct!\n  values: CHECK( 1 == 2 )\n"), "/w/a.cpp:9 | CHECK( n == 2 ) is NOT correct! values: CHECK( 1 == 2 )");
    check("pytest", said("    def test_race():\n>       assert total == 4\nE       assert 3 == 4\nE        +  where\n\ntests/test_r.py:12: AssertionError\n==== short test summary info ====\nFAILED tests/test_r.py::test_race - assert 3 == 4\n"),
          "tests/test_r.py:12 | assert 3 == 4");
    check("Rust", said("thread 'tests::race' panicked at src/lib.rs:12:9:\nassertion `left == right` failed\n  left: 1\n right: 2\nnote: run with `RUST_BACKTRACE=1`\n"),
          "src/lib.rs:12 | assertion `left == right` failed left: 1 right: 2");
    check("Rust, with the thread's number", said("thread 'race' (81) panicked at src/lib.rs:12:9:\nboom\n"), "src/lib.rs:12 | boom");
    check("Vitest, in colour", said("\x1b[31m FAIL \x1b[39m a.test.ts > adds\n\x1b[31mAssertionError: expected 1 to be 2\x1b[39m\n \x1b[36m\xE2\x9D\xAF a.test.ts:5:\x1b[2m9\x1b[22m\n"), "a.test.ts:5 | AssertionError: expected 1 to be 2");
    check("Jest", said("  \xE2\x97\x8F adds\n\n    expect(received).toBe(expected) // Object.is equality\n\n    Expected: 2\n    Received: 1\n\n      at Object.<anonymous> (a.test.js:3:20)\n"),
          "a.test.js:3 | expect(received).toBe(expected) // Object.is equality Expected: 2 Received: 1");
    check("a sanitizer's, before the assertion", said("/w/a.cpp:3: Failure\nx\nWARNING: ThreadSanitizer: data race (pid=7)\nSUMMARY: ThreadSanitizer: data race /w/a.cpp:14 in bump()\n", 66),
          "/w/a.cpp:14 | ThreadSanitizer: data race in bump()");
    check("undefined behaviour", said("/w/a.cpp:14:3: runtime error: signed integer overflow\n"), "/w/a.cpp:14 | runtime error: signed integer overflow");
    check("assert()", said("race: /w/a.c:7: main: Assertion `x == 1' failed.\n", 134), "/w/a.c:7 | Assertion `x == 1' failed.");
    check("a crash", said("starting\n", 139), " | Ended by SIGSEGV");
    check("one that never ended", said("waiting for the lock\n", -1), " | Did not end in its time");
    check("another's: its last line", said("ok 1\nwrong order\n\n", 3), " | wrong order");
    check("nothing said", said("", 3), " | Exit status 3");
    const std::string ctest = "Test project /t/1/ctest\n    Start 1: breaks\n1/1 Test #1: breaks ...........................***";
    check("CTest's test, its own words", said(ctest + "Failed    0.01 sec\n2 + 2 is not 5\n\n\n0% tests passed, 1 tests failed out of 1\n\nTotal Test time (real) =   0.01 sec\nErrors while running CTest\n", 8), " | 2 + 2 is not 5");
    check("or CTest's of it", said(ctest + "Exception: SegFault  0.12 sec\n\n0% tests passed, 1 tests failed out of 1\n", 8), " | Exception: SegFault");
}

static void test_page() {
    const auto between = [](u32 f, u32 n) {
        const auto [a, b] = stress_rate(f, n);
        char s[40];
        std::snprintf(s, sizeof s, "%.4f %.4f", a, b);
        return std::string(s);
    };
    check("the rate", between(9, 1000), "0.0047 0.0170");
    check("none failed", between(0, 1000), "0.0000 0.0038");
    check("all failed", between(3, 3), "0.4385 1.0000");

    StressState s;
    s.name = "Race.Counts";
    s.ask.first = false;
    s.count = {1000, 3, 8, 12, 'd'};
    s.failures = stress_report_read("run 9 seed 48 code 1\n /w/r.cpp:21: Failure\n got 1998\n \nend\nrun 40 seed 79 code -1\n x\nend\nrun 90 seed 129 code 1\n /w/r.cpp:21: Failure\n got 1997\nend\nrun 91 seed 130 code 1\n half writ");
    s.again = {{90, "passed"}};
    const StressPage p = stress_page(s);
    check("the page", p.text,
          "Stress: Race.Counts\n"
          "1000 runs, 8 at once, 60 s each, count every failure\n\n"
          "1000 runs in 12 seconds \xC2\xB7 3 failed, 0.3% (95% sure: 0.1% to 0.9%)\n\n"
          "2 times  r.cpp:21: got 1998\n"
          "    seed 48      run 9       exit status 1\n"
          "    seed 129     run 90      exit status 1   run again: passed\n\n"
          "1 time   Did not end in its time\n"
          "    seed 79      run 40      stopped after 60 s\n\n"
          "Enter runs a seed again, x runs it as many times, d debugs it, v shows what it said\n"
          "a runs it all again, e asks how first\n");
    std::string rows;
    for (const StressPageRow& r : p.rows) rows += r.failure < 0 ? '.' : static_cast<char>('0' + r.failure);
    check("each line's failure", rows, ".....002.11...");
    const std::string log = stress_log(s);
    check("as a finished run's output: no keys, what the first of each cause said",
          log.substr(0, log.find("----")) == p.text.substr(0, p.text.find("Enter runs")) && log.find("---- run 9, seed 48\n/w/r.cpp:21: Failure\ngot 1998\n") != std::string::npos && log.find("---- run 40, seed 79\nx\n") != std::string::npos &&
              log.find("got 1997\n\n") == std::string::npos);

    // One cause is one group, whatever of it differs from run to run: each
    // run's own folder, an address, a time, a count. Another cause is not in it.
    const auto groups = [](const std::vector<std::pair<std::string, std::string>>& of) {
        std::vector<StressFailure> f;
        for (const auto& [where, message] : of) f.push_back({.run = static_cast<u32>(f.size() + 1), .seed = 1, .code = 1, .output = {}, .message = message, .where = where, .recording = {}});
        std::string got;
        for (const std::vector<size_t>& g : stress_groups(f)) {
            for (const size_t i : g) got += std::to_string(i);
            got += ' ';
        }
        return got;
    };
    check("paths", groups({{"", "cannot open /t/run/3/tmp/a.db"}, {"", "cannot open /t/run/41/tmp/b.db"}}), "01 ");
    check("hexadecimal", groups({{"", "bad pointer 0x7ffe01 (deadbeef12)"}, {"", "bad pointer 0x10 (99aabbccdd)"}}), "01 ");
    check("a word that is no number", groups({{"", "facade1 is gone"}, {"", "facade2 is gone"}, {"", "deadbeef_12 is gone"}}), "0 1 2 ");
    check("times", groups({{"", "late by 12 ms"}, {"", "late by 3.5 us"}}), "01 ");
    check("the folder its source was in", groups({{"/t/1/a.cpp:9", "x == 1"}, {"/t/22/a.cpp:9", "x == 31"}}), "01 ");
    check("another line, another cause, the commonest first", groups({{"a.cpp:9", "x"}, {"a.cpp:10", "x"}, {"a.cpp:10", "x"}, {"a.cpp:10", "y"}}), "12 0 3 ");
    check("words in quotes are no numbers", groups({{"", "expected 'bad'"}, {"", "expected 'dead'"}}), "0 1 ");

    // One under rr: its recordings' names, said to be there.
    std::vector<StressFailure> rec = stress_report_read("run 9 seed 48 code 1 rr race-run9-seed48-20270101-101500\n boom\nend\nrun 10 seed 49 code 1\n boom\nend\n");
    check("a recording's name", rec.size() == 2 && rec[0].recording == "race-run9-seed48-20270101-101500" && rec[1].recording.empty());
    StressState t;
    t.name = "race", t.ask = {100, 1, false, 0, 60, true, true}, t.count = {9, 2, 1, 1, 'd'}, t.failures = rec;
    const std::string with = stress_page(t).text;
    check("said on its line, and its key", with.find("seed 48      run 9       exit status 1   recorded\n") != std::string::npos && with.find(", r replays its recording\n") != std::string::npos);
    t.count = {0, 0, 1, 0, 'n'}, t.failures.clear(), t.why = "rr: not found";
    check("rr could not", stress_page(t).text.find("rr cannot record here, so the test was not run: rr: not found\n") != std::string::npos);
    check("in one line", stress_sum(s.count) + "; " + stress_sum({1, 0, 1, 0, 'd'}), "3 of 1000 runs failed (0.3%); 1 run passed");
}

// As it is kept with the finished run, and read back after a restart.
static void test_kept() {
    StressKept k;
    k.state.name = "Race \"Counts\"";
    k.state.ask = {50, 1, false, 2, 30, false, true};
    k.state.count = {50, 2, 1, 7, 'd'};
    k.state.failures = {{9, 48, 139, "out\nput", "boom", "a.cpp:9", "race-run9-seed48-20270101-101500"}, {12, 51, -1, std::string(5u << 20, 'x'), "late", "", ""}};
    k.seed = 40, k.framework = "gtest", k.tests = {"ctest\x1f/b\x1fRace"};
    StressKept b;
    std::string why;
    check("read back", stress_kept_read(stress_kept_json(k, true), &b, &why));
    check("how it was asked for", stress_ask_text(b.state.ask), stress_ask_text(k.state.ask));
    check("its page is the same", stress_page(b.state).text, stress_page(k.state).text);
    check("its failures", b.state.failures.size() == 2 && b.state.failures[0].seed == 48 && b.state.failures[0].code == 139 && b.state.failures[0].output == "out\nput" && b.state.failures[0].recording == k.state.failures[0].recording && b.state.failures[1].code == -1);
    check("no more of their output than 4 MB", b.state.failures[1].output.empty());
    check("whose it is", b.seed == 40 && !b.same && b.framework == "gtest" && b.tests == k.tests && b.program.empty());
    k.tests.clear(), k.program = {"/b/prog", "--n", "2"}, k.cwd = "/b";
    check("how it was run alone", stress_kept_read(stress_kept_json(k, false), &b, &why) && b.program == k.program && b.cwd == "/b" && b.state.failures.empty());
    check("another version's", !stress_kept_read("{\"v\":2,\"tests\":[\"a\"]}", &b, &why) && why == "another version of blit kept it");
    check("cut short", !stress_kept_read("{\"v\":1,", &b, &why) && why == "it is not whole");
    check("of no test", !stress_kept_read("{\"v\":1}", &b, &why));
    check("a recording is a name, no path", stress_kept_read("{\"v\":1,\"tests\":[\"a\"],\"failures\":[{\"run\":1,\"recording\":\"../../x\"},{\"recording\":\"..\"}]}", &b, &why) && b.state.failures[0].recording.empty() && b.state.failures[1].recording.empty());
}

static void test_ctest_file() {
    TestCase t;
    t.id = "a b]";
    t.command = {"/b/check", "x;y", "]]"};
    t.cwd = "/b";
    t.env = {"A=1", "B=2;3"};
    t.ctest_judged = {{"WILL_FAIL", {"TRUE"}}, {"PASS_REGULAR_EXPRESSION", {"p", "q"}}};
    check("CTest's test alone", stress_ctest_file({&t}, {"--rng-seed=$ENV{BLIT_TEST_SEED}"}),
          "# Written by blit (\"Run the test many times\"): these tests of a build folder's, run alone\n"
          "add_test([=[a b]]=] [[/b/check]] [[x;y]] [=[]]]=] \"--rng-seed=$ENV{BLIT_TEST_SEED}\")\n"
          "set_tests_properties([=[a b]]=] PROPERTIES WORKING_DIRECTORY [[/b]] ENVIRONMENT [[A=1;B=2\\;3]] WILL_FAIL [[TRUE]] PASS_REGULAR_EXPRESSION [[p;q]])\n");
}

// ---------------------------------------------------------------- the scripts, run

namespace fs = std::filesystem;
static std::string top;  // (this test's own folder)

static std::string read(const std::string& path) {
    std::ifstream f(path);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

static StressPlan plan(const std::string& name, const std::string& command) {
    StressPlan p;
    p.dir = top + "/" + name;
    p.mark = "blit-test-" + std::to_string(::getpid()) + "-" + name;
    p.ask.per_core = false;
    p.ask.at_once = 4;
    p.command = command;
    return p;
}

static const char* shell = "sh";
static bool no_proc = false;  // (a process's environment read by ps, as where there is no /proc)

static void write(const StressPlan& p) {
    fs::create_directories(p.dir);
    for (auto [name, text] : stress_files(p)) {
        if (const size_t at = text.find("/proc/self/environ"); no_proc && at != std::string::npos) text.replace(at, 5, "/none");
        std::ofstream(p.dir + "/" + name) << text;
    }
}

static int run(const StressPlan& p, std::string* out) {
    write(p);
    ProcessSpec spec;
    spec.argv = {shell, p.dir + "/run.sh"};
    spec.err = Stdio::kOut;
    spec.session = true;
    return process_run(std::move(spec), out, 60'000);
}

// How many processes have these words in their command line.
static int alive(const std::string& words) {
    ProcessSpec spec;
    spec.argv = {"ps", "-A", "-o", "stat=", "-o", "command="};
    std::string out;
    process_run(std::move(spec), &out);
    int n = 0;
    std::istringstream lines(out);
    for (std::string l; std::getline(lines, l);) n += !l.starts_with("Z") && l.find(words) != std::string::npos;
    return n;
}
static bool gone(const std::string& words, int seconds) {
    for (int i = 0; i < seconds * 10; ++i) {
        if (alive(words) == 0) return true;
        ::usleep(100'000);
    }
    return false;
}

static std::string sum(const StressPlan& p) {
    StressCount c;
    if (!stress_count_read(read(p.dir + "/sum"), &c)) return "none";
    return std::string(1, c.how) + " " + std::to_string(c.ended) + " " + std::to_string(c.failed) + " " + std::to_string(c.at_once);
}

static void test_runs() {
    std::string out;
    // Each its own seed and its own folder, empty; what fails is written down with its seed.
    StressPlan p = plan("count", "[ -d \"$TMPDIR\" ] && [ -z \"$(ls -A \"$TMPDIR\")\" ] && echo x >\"$TMPDIR/x\" && echo \"$TMPDIR $BLIT_TEST_SEED $BLIT_RUN_DIR\" >>'" + top +
                                      "/folders'\nif [ $((BLIT_TEST_SEED % 7)) = 0 ]; then echo \"seed $BLIT_TEST_SEED is bad\"; exit 3; fi");
    p.ask.runs = 30, p.ask.first = false, p.seed = 99990;
    p.before = "echo before >>'" + top + "/around'", p.after = "echo after >>'" + top + "/around'";
    check("some fail: they were run all the same", run(p, &out) == 0);
    check("all counted", sum(p), "d 30 3 4");
    std::string seeds;
    for (const StressFailure& f : stress_report_read(read(p.dir + "/report"))) seeds += std::to_string(f.seed) + (f.message == "seed " + std::to_string(f.seed) + " is bad" && f.code == 3 ? " " : "? ");
    std::vector<std::string> order;
    std::istringstream words(seeds);
    for (std::string w; words >> w;) order.push_back(w);
    std::ranges::sort(order);
    seeds.clear();
    for (const std::string& w : order) seeds += w + " ";
    check("the seeds, past the last one to the first", seeds, "14 7 99995 ");
    std::set<std::string> folders;
    std::istringstream lines(read(top + "/folders"));
    size_t n = 0;
    for (std::string l; std::getline(lines, l); ++n) folders.insert(l.substr(0, l.find(' ')));
    check("a folder each", n == 30 && folders.size() == 30);
    check("set up once, and cleared up", read(top + "/around"), "before\nafter\n");
    check("said as it goes", out.find("blit: run ") != std::string::npos && out.find("\x1b]1337;blit-stress;d 30 3 4 ") != std::string::npos);
    int left = 0;
    for (const auto& e : fs::directory_iterator(p.dir)) left += e.is_directory();
    check("no run's folder is left", left == 0);

    p = plan("first", "[ $BLIT_TEST_SEED != 5 ] || { echo no; exit 1; }; sleep 0.01");
    p.ask.runs = 5000;
    check("the first failure", run(p, &out) == 0);
    check("its own clock is ended without a word: " + out, out.find("illed") == std::string::npos);
    const std::string s = sum(p);
    check("ends it: " + s, s.starts_with("d ") && s.ends_with(" 1 4") && s.size() < 9);
    p = plan("again", "echo \"seed $BLIT_TEST_SEED again\"; exit 1");
    p.ask.runs = 1, p.show = true, p.seed = 77;
    check("one seed once more: what it says in the terminal, and that it failed", run(p, &out) == 1 && out.find("seed 77 again") != std::string::npos);
    p = plan("pass", "echo fine");
    p.ask.runs = 3, p.ask.per_core = true;
    const auto began = std::chrono::steady_clock::now();
    check("none fails", run(p, &out) == 0);
    // (Looking for what is left finds nothing, itself neither: it does not go on looking.)
    check("and it ends at once", std::chrono::steady_clock::now() - began < std::chrono::seconds(4));
    check("no more at once than there are", sum(p).starts_with("d 3 0 "));
    p = plan("show", "echo \"with $BLIT_TEST_SEED\"");
    p.ask.runs = 2, p.show = p.same = true, p.seed = 77;
    run(p, &out);
    check("one seed for them all, its output shown", out.find("with 77") != std::string::npos && out.find("with 78") == std::string::npos);
    p = plan("fixture", "echo x >'" + top + "/ran'");
    p.before = "exit 1";
    check("what comes first failed", run(p, &out) == 1 && sum(p).starts_with("b 0 0") && !fs::exists(top + "/ran"));
    // A test that raises SIGINT ends by it, as it does alone.
    p = plan("signal", "sh -c 'kill -INT $$; echo survived'");
    p.ask.runs = 1;
    run(p, &out);
    std::vector<StressFailure> f = stress_report_read(read(p.dir + "/report"));
    check("its signals are as they were", f.size() == 1 && f[0].output.find("survived") == std::string::npos);
    // Bytes that are no text, and a great many of them.
    p = plan("long", "echo start; head -c 200000 /dev/zero | tr '\\0' 'x'; printf '\\n\\000\\377'; echo; echo the end; exit 1");
    p.ask.runs = 1;
    run(p, &out);
    f = stress_report_read(read(p.dir + "/report"));
    check("a long output: its start and its end", f.size() == 1 && f[0].output.starts_with("start\nxxx") && f[0].output.ends_with("the end") && f[0].output.size() < 70'000 && f[0].message == "the end");
}

// A failure once in fifty, looked for in each of the three ways, the third
// under a stand-in for rr (a folder a recording, as rr's are).
static void test_ways() {
    std::string out;
    const fs::path bin = top + "/bin";
    fs::create_directories(bin);
    std::ofstream(bin / "rr") << "#!/bin/sh\n[ \"$1 $2 $3\" = \"record --chaos -o\" ] && mkdir \"$4\" || exit 9\necho \"$4\" >>'" + top + "/recorded'\necho events >\"$4/events\"\nshift 4\n\"$@\"\n";
    fs::permissions(bin / "rr", fs::perms::owner_all);
    const std::string path = std::getenv("PATH"), test = top + "/once.sh", cache = top + "/cache rr";
    ::setenv("PATH", (bin.string() + ":" + path).c_str(), 1);
    fs::create_directories(cache);
    std::ofstream(test) << "[ $((BLIT_TEST_SEED % 50)) != 0 ] || { echo \"lost $BLIT_TEST_SEED of them\"; exit 1; }\n";
    const auto recordings = [&] {
        std::vector<std::string> names;
        for (const auto& e : fs::directory_iterator(cache)) names.push_back(e.path().filename().string());
        std::ranges::sort(names);
        return names;
    };
    for (const std::string way : {"one", "many", "rr"}) {
        StressPlan p = plan("way-" + way, (way == "rr" ? std::string(kRrRecord) : std::string()) + "sh '" + test + "'");
        p.ask.runs = 200, p.seed = 11;
        if (way != "many") p.ask.at_once = 1;
        if (way == "rr") p.ask.rr = true, p.rr_dir = cache, p.rr_name = "once";
        check(way + ": ran", run(p, &out) == 0);
        const std::vector<StressFailure> f = stress_report_read(read(p.dir + "/report"));
        check(way + ": found, with its seed", f.size() == 1 && f[0].seed == 50 && f[0].run == 40 && f[0].message == "lost 50 of them");
        if (way != "many") check(way + ": and no run after it", sum(p), "d 40 1 1");
        p.ask.runs = 1, p.show = p.same = true, p.seed = f.empty() ? 1 : f[0].seed, p.dir += "-again", p.mark += "-again";
        check(way + ": it fails again by its seed", run(p, &out) == 1 && out.find("lost 50 of them") != std::string::npos);
        const std::vector<std::string> kept = recordings();
        if (way != "rr") check(way + ": nothing recorded", kept.empty());
        else check("rr: the failing run's recording alone, by its seed and time", kept.size() == 1 && kept[0] == f[0].recording && kept[0].starts_with("once-run40-seed50-") && kept[0].size() == 33 && read(cache + "/" + kept[0] + "/events") == "events\n");
    }
    // Every one fails: the first ones' recordings are kept, no more.
    fs::remove_all(cache), fs::create_directories(cache);
    StressPlan p = plan("most", std::string(kRrRecord) + "sh -c 'exit 4'");
    p.ask.runs = 9, p.ask.first = false, p.ask.rr = true, p.rr_dir = cache, p.rr_name = "most";
    check("all fail", run(p, &out) == 0 && sum(p) == "d 9 9 4");
    size_t named = 0;
    for (const StressFailure& f : stress_report_read(read(p.dir + "/report"))) named += !f.recording.empty();
    check("five recordings of the nine", recordings().size() == kRrMost && named == kRrMost);
    // rr cannot record there: that is no failure of the test's.
    std::ofstream(bin / "rr") << "#!/bin/sh\necho 'rr: perf_event_paranoid is 3' >&2\nexit 1\n";
    p = plan("cannot", "echo x >'" + top + "/was-run'");
    p.ask.rr = true, p.rr_dir = cache, p.rr_name = "cannot";
    check("rr cannot", run(p, &out) == 1 && sum(p).starts_with("n 0 0") && !fs::exists(top + "/was-run") && read(p.dir + "/why") == "rr: perf_event_paranoid is 3\n" && recordings().size() == kRrMost);
    ::setenv("PATH", path.c_str(), 1);
}

// What a run leaves: a child of its own, one in a session of its own, one
// whose parent has gone, one that ignores being asked to end.
static std::string litter(const std::string& tag) {
    return "sleep " + tag + "1 & (sleep " + tag + "2 &) ; if command -v setsid >/dev/null; then setsid sleep " + tag + "3 & fi; sh -c 'trap \"\" TERM; sleep " + tag + "4' & ";
}

static void test_nothing_left() {
    std::string out;
    const std::string tag = "6" + std::to_string(::getpid());
    StressPlan p = plan("hang", litter(tag) + "if [ $BLIT_TEST_SEED = 3 ]; then echo stuck; wait; fi");
    p.ask.runs = 8, p.ask.seconds = 2, p.ask.first = false, p.ask.busy = 2;
    check("one that hangs", run(p, &out) == 0);
    check("has failed", sum(p), "d 8 1 4");
    const std::vector<StressFailure> f = stress_report_read(read(p.dir + "/report"));
    check("in its time", f.size() == 1 && f[0].code == -1 && f[0].seed == 3 && f[0].output == "stuck");
    check("nothing the runs started is left", alive("sleep " + tag) == 0);
    check("nor a busy process", alive(p.dir) == 0);

    const auto stopped = [&](const char* name, int sig) {
        StressPlan q = plan(name, litter(tag) + "wait");
        q.ask.runs = 100, q.ask.busy = 1;
        write(q);
        ProcessSpec spec;
        spec.argv = {shell, q.dir + "/run.sh"};
        spec.out = Stdio::kNull;
        spec.session = true;
        Process r;
        check(std::string(name) + ": started", process_start(spec, &r));
        for (int i = 0; i < 100 && alive("sleep " + tag) < 8; ++i) ::usleep(100'000);
        check(std::string(name) + ": runs going on", alive("sleep " + tag) >= 8);
        check(std::string(name) + ": and its busy process", alive("blit-busy") >= 1);
        process_kill(r, sig);
        check(std::string(name) + ": it ended", process_wait(r.pid, 20'000) != kProcessRunning);
        check(std::string(name) + ": nothing is left", gone("sleep " + tag, 15) && gone(q.dir, 5));
        return q;
    };
    check("stopped by the user", sum(stopped("stop", SIGINT)).starts_with("s 0 0"));
    check("its terminal closed: its folder goes too", !fs::exists(stopped("closed", SIGHUP).dir));
    const StressPlan k = stopped("killed", SIGKILL);
    check("killed: what was left is ended by its watch", fs::exists(k.dir + "/sweep.sh"));

    // Killed while runs are starting (a busy machine: a run's folder is there,
    // its command not yet): what the sweep could not see ends itself.
    StressPlan late = plan("late", litter(tag) + "wait");
    late.ask.runs = 100, late.ask.busy = 0;
    write(late);
    std::string one = read(late.dir + "/one.sh");
    const std::string made = "mkdir -p \"$r/tmp\"\n";
    const size_t at = one.find(made);
    check("late: a run's folder is made", at != std::string::npos);
    one.insert(at + made.size(), "sleep 4\necho >>'" + top + "/began'\n");
    std::ofstream(late.dir + "/one.sh") << one;
    ProcessSpec slow;
    slow.argv = {shell, late.dir + "/run.sh"};
    slow.out = Stdio::kNull;
    slow.session = true;
    Process l;
    check("late: started", process_start(slow, &l));
    for (int i = 0; i < 100 && !fs::exists(late.dir + "/4/tmp"); ++i) ::usleep(100'000);
    ::kill(l.pid, SIGKILL);  // (it alone: the runs starting are in its group where there is setsid)
    process_wait(l.pid, 20'000);
    for (int i = 0; i < 100 && read(top + "/began").size() < 4; ++i) ::usleep(100'000);
    check("late: the runs were starting", read(top + "/began"), "\n\n\n\n");
    ::usleep(500'000);
    check("late: nothing is left", gone("sleep " + tag, 5));

    // Killed together with its watch (a CI job cancelled): no busy process is left spinning.
    StressPlan q = plan("cancelled", "sleep 1");
    q.ask.runs = 100, q.ask.busy = 2;
    write(q);
    ProcessSpec spec;
    spec.argv = {shell, q.dir + "/run.sh"};
    spec.out = Stdio::kNull;
    spec.session = true;
    Process r;
    check("cancelled: started", process_start(spec, &r));
    for (int i = 0; i < 100 && (alive("blit-busy") < 2 || read(q.dir + "/tick.pid").empty()); ++i) ::usleep(100'000);
    check("cancelled: busy processes", alive("blit-busy") >= 2);
    ::kill(std::atoi(read(q.dir + "/tick.pid").c_str()), SIGKILL);
    process_kill(r, SIGKILL);
    process_wait(r.pid, 20'000);
    check("cancelled: they end by themselves", gone(q.dir, 10));

    // Hung up on, and killed some time later, as a closing terminal does it:
    // whatever it had done by then, nothing of the runs is left.
    for (const int ms : {0, 20, 60, 200, 400}) {
        StressPlan h = plan("closed" + std::to_string(ms), "sleep 60; :");
        h.ask.runs = 100, h.ask.at_once = 4, h.ask.busy = 1;
        write(h);
        spec.argv = {shell, h.dir + "/run.sh"};
        check("closed: started", process_start(spec, &r));
        for (int i = 0; i < 100 && alive(h.dir + "/cmd.sh") < 4; ++i) ::usleep(100'000);
        process_kill(r, SIGHUP);
        ::usleep(static_cast<useconds_t>(ms) * 1000);
        process_kill(r, SIGKILL);
        process_wait(r.pid, 20'000);
        check("closed after " + std::to_string(ms) + " ms: nothing left running", gone(h.dir + "/cmd.sh", 10) && gone("blit-busy", 10));
    }
}

int main() {
    test_ask();
    test_messages();
    test_page();
    test_kept();
    test_ctest_file();
    std::string where = scratch_name("blit-stressrun-XXXXXX");
    if (!::mkdtemp(where.data())) return std::printf("no temporary folder\n"), 1;
    // (By sh, and by bash where there is one; and by bash with no setsid to
    // be had, as on a Mac, whose sh it is.)
    const std::string path = std::getenv("PATH") ? std::getenv("PATH") : "/usr/bin:/bin";
    for (const std::string pass : {"sh", "bash", "bash alone"}) {
        const char* const by = pass == "sh" ? "sh" : "bash";
        ProcessSpec spec;
        spec.argv = {by, "-c", "exit 0"};
        std::string out;
        if (process_run(std::move(spec), &out) != 0) continue;
        shell = by;
        top = where + "/" + (pass == "bash alone" ? "alone" : pass);
        fs::create_directories(top);
        if (pass == "bash alone") {
            const std::string tools = where + "/tools";
            fs::create_directories(tools);
            std::istringstream dirs(path);
            for (std::string d; std::getline(dirs, d, ':');)
                for (const char* t : {"bash", "env", "ps", "awk", "sed", "grep", "sort", "cat", "sleep", "nproc", "date", "mkdir", "mkfifo", "rm", "mv", "chmod", "head", "tail", "wc", "tr", "ls", "sysctl", "getconf"})
                    if (std::error_code no; fs::exists(d + "/" + t, no) && !fs::exists(tools + "/" + t, no)) fs::create_symlink(d + "/" + t, tools + "/" + t, no);
            if (std::error_code no; !fs::exists(tools + "/sh", no)) fs::create_symlink("bash", tools + "/sh", no);
#if !defined(__APPLE__)
            fs::remove(tools + "/ps");  // (a Mac's ps -E is this one's e)
            std::ofstream(tools + "/ps") << "#!/bin/sh\ncase $1 in -axEww) shift; exec /usr/bin/ps axeww \"$@\" ;; esac\nexec /usr/bin/ps \"$@\"\n";
            fs::permissions(tools + "/ps", fs::perms::owner_all);
#endif
            no_proc = true;
            ::setenv("PATH", tools.c_str(), 1);
        }
        const int before = failed;
        test_runs();
        test_ways();
        test_nothing_left();
        if (failed > before) std::printf("(run by %s)\n", pass.c_str());
    }
    ::sleep(1);
    std::error_code ec;
    fs::remove_all(where, ec);
    if (!failed) std::printf("stressrun: all passed\n");
    return failed ? 1 : 0;
}
