// Tests' expected files (goldenfiles.hpp): which file a test's own version
// is of, how tests are told to write theirs, the changes accepted one by
// one, and the script that runs the tests and puts the files back (run
// here, in a folder of its own). And C++ tests where they are defined
// (tests.hpp's find_cpp_tests, cpp_test_is).
#include "goldenfiles.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "cpptests.hpp"
#include "fsio.hpp"
#include "shell.hpp"
#include "tests.hpp"

using namespace blit;

namespace {

int failed = 0;
void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    ++failed;
    std::printf("FAILED %s\n  got  %s\n  want %s\n", what, got.c_str(), want.c_str());
}
std::string joined(const std::vector<std::string>& v) {
    std::string out;
    for (const std::string& s : v) out += (out.empty() ? "" : " ") + s;
    return out;
}
std::string expected_of(const std::string& path) {
    int fresh = -1;
    const std::vector<std::string> v = golden_expected_of(path, &fresh);
    return joined(v) + (fresh >= 0 ? " | new: " + v[static_cast<size_t>(fresh)] : "");
}
std::string changes(const GoldenFile& f) {
    std::string out;
    for (const GoldenChange& c : f.changes) out += (out.empty() ? "" : ", ") + std::to_string(c.line + 1) + "-" + std::to_string(c.was.size()) + "+" + std::to_string(c.now.size()) + (c.label.empty() ? "" : " " + c.label);
    return out;
}
std::string decided(GoldenFile f, const std::vector<size_t>& accepted) {
    for (GoldenChange& c : f.changes) c.state = GoldenChange::kRejected;
    for (const size_t i : accepted) f.changes[i].state = GoldenChange::kAccepted;
    bool there = false;
    const std::string text = pick_text(f, &there);
    return there ? text : "(none)";
}

void names() {
    check("ApprovalTests'", expected_of("t/x.received.txt"), "t/x.approved.txt t/x.verified.txt | new: t/x.approved.txt");
    check("insta's", expected_of("src/snapshots/a.snap.new"), "src/snapshots/a.snap | new: src/snapshots/a.snap");
    check("an .actual beside it", expected_of("golden/report.txt.actual"), "golden/report.txt.expected golden/report.txt.golden golden/report.txt");
    check("the same in the middle", expected_of("a/plot.actual.svg"), "a/plot.expected.svg a/plot.golden.svg a/plot.svg");
    check("a folder of them", expected_of("t/actual/a.txt"), "t/expected/a.txt t/golden/a.txt t/goldens/a.txt t/approved/a.txt");
    check("a file that is none", expected_of("src/layout.cpp"), "");
    check("nor one whose whole name it is", expected_of("t/.out"), "");
    check("insta's note of the line, left out", golden_received_text("a.snap.new", "---\nsource: src/a.rs\nassertion_line: 12\nexpression: x\n---\nassertion_line: 3\n"), "---\nsource: src/a.rs\nexpression: x\n---\nassertion_line: 3\n");
}

void ways() {
    // (pytest --help with syrupy, pytest-regressions, pytest-golden and a conftest.py's own.)
    const std::string help = "usage: pytest [options] [file_or_dir]\n\nsyrupy:\n  --snapshot-update     Update snapshots\n  --snapshot-update-new-only\n                        Write snapshots that do not exist yet\n  --snapshot-warn-unused\n                        Do not fail on unused snapshots, see --update-nothing-snapshot\n"
                             "  --snapshot-default-extension=SNAPSHOT_DEFAULT_EXTENSION\nregressions:\n  --force-regen         Re-generate\n  --golden-write=PATH   where\nCustom options:\n  -U, --update-goldens  rewrite\n";
    check("pytest's options that write them", joined(golden_options(help)), "--snapshot-update --force-regen --update-goldens");
    check("the variables a project's tests look at",
          joined(golden_variables("    const bool update = std::getenv(\"UPDATE_GOLDEN\") != nullptr;\nif os.environ.get('REGENERATE_SNAPSHOTS'):\nif (process.env.UPDATE_SNAPSHOTS) {\n"
                                  "getenv(\"HOME\"); // UPDATE_BASELINE\nstd::env::var(\"BLESS\")\nputs(\"UPDATE_EXPECTED\");\ngetenv(\"UPDATE_INTERVAL\")\ngetenv(\"UPDATE_GOLDEN\")\n")),
          "UPDATE_GOLDEN REGENERATE_SNAPSHOTS UPDATE_SNAPSHOTS BLESS");
    const GoldenWords w = golden_words("UPDATE_GOLDEN=1  --rewrite --to=x");
    check("test.golden_update's words", joined(w.env) + " | " + joined(w.args), "UPDATE_GOLDEN=1 | --rewrite --to=x");
}

void decisions() {
    const std::string was = "a\nb\nc\nd\ne\nf\n", now = "a\nB\nc\nd\ne\nF\ng\n";
    const GoldenFile f = golden_file("p", "", &was, &now);
    check("two changes", changes(f), "2-1+1, 6-1+2");
    check("none accepted", decided(f, {}), was);
    check("the first", decided(f, {0}), "a\nB\nc\nd\ne\nf\n");
    check("the second", decided(f, {1}), "a\nb\nc\nd\ne\nF\ng\n");
    check("both", decided(f, {0, 1}), now);
    const std::string bare = "a\nb", ended = "a\nb\n";
    check("a newline at the end alone", changes(golden_file("p", "", &bare, &ended)), "2-1+1");
    check("the same: nothing", changes(golden_file("p", "", &was, &was)), "");

    // syrupy's: a change for each snapshot, however many runs of lines it is in.
    const std::string ambr = "# serializer version: 1\n# name: test_a\n  dict({\n    'x': 1,\n    'y': 2,\n    'z': 3,\n  })\n# ---\n# name: test_c\n  'c'\n# ---\n";
    const std::string ambr_now = "# serializer version: 1\n# name: test_a\n  dict({\n    'x': 10,\n    'y': 2,\n    'z': 30,\n  })\n# ---\n# name: test_b\n  'b'\n# ---\n# name: test_bb\n  'b'\n# ---\n# name: test_c\n  'C'\n# ---\n";
    const GoldenFile s = golden_file("p", "", &ambr, &ambr_now);
    check("by snapshot", changes(s), "4-3+3 test_a, 9-0+3 test_b, 9-0+3 test_bb, 10-1+1 test_c");
    check("one new snapshot of them accepted", decided(s, {2}), "# serializer version: 1\n# name: test_a\n  dict({\n    'x': 1,\n    'y': 2,\n    'z': 3,\n  })\n# ---\n# name: test_bb\n  'b'\n# ---\n# name: test_c\n  'c'\n# ---\n");
    check("all of them", decided(s, {0, 1, 2, 3}), ambr_now);
    const std::string jest = "// Jest Snapshot v1\n\nexports[`sum adds 1`] = `2`;\n", jest_now = "// Jest Snapshot v1\n\nexports[`sum adds 1`] = `3`;\n";
    check("Jest's", changes(golden_file("p", "", &jest, &jest_now)), "3-1+1 sum adds 1");

    GoldenFile fresh = golden_file("p", "p.received", nullptr, &now);
    check("a new file, rejected", decided(fresh, {}), "(none)");
    check("and accepted", decided(fresh, {0}), now);
    GoldenFile gone = golden_file("p", "", &was, nullptr);
    check("one no longer written, kept", decided(gone, {}), was);
    check("and let go", decided(gone, {0}), "(none)");
    const std::string none;
    check("an empty new file", decided(golden_file("p", "", nullptr, &none), {0}), "");
    const std::string pic("\x89PNG\0a", 6), pic2("\x89PNG\0bb", 7);
    const GoldenFile b = golden_file("p", "", &pic, &pic2);
    check("a picture: whole", decided(b, {0}) == pic2 && decided(b, {}) == pic && b.binary ? "yes" : "no", "yes");

    GoldenFile half = f;
    half.changes[0].state = GoldenChange::kAccepted;
    const PickPage p = golden_page({half, fresh}, "keys", [](const std::string& x) { return x; });
    std::string text = p.text;
    for (size_t at; (at = text.find('\n')) != std::string::npos;) text.replace(at, 1, "|");
    check("the page", text,
          "[Accept all]  [Reject all]  2 changes to look over in 2 expected files  \xC2\xB7 1 accepted, 0 rejected|keys||[Accept]  [Reject]  p  1 of 2 changes left|  line 2  \xE2\x9C\x93 accepted|  [Accept]  [Reject]  line 6|"
          "     4   d|     5   e|     6 - f|       + F|       + g||p  new|  [Accept]  [Reject]  the whole file|       + a|       + B|       + c|       + d|       + e|       + F|       + g");
    size_t lines = 1;
    for (const char c : p.text) lines += c == '\n';
    check("a row for each line", std::to_string(p.rows.size()), std::to_string(lines));
    const PickButton& last = p.buttons.back();
    check("a button's place", std::to_string(last.file) + "." + std::to_string(last.change) + (last.accept ? "a" : "r") + " " + std::to_string(last.to - last.from), "1.0r 8");
}

std::string sh(const std::string& dir, const std::string& cmd) {
    std::string out;
    fs_run(dir, cmd, &out, 60000);
    while (!out.empty() && out.back() == '\n') out.pop_back();
    for (size_t at; (at = out.find('\n')) != std::string::npos;) out.replace(at, 1, "|");
    return out;
}

void trial() {
    ::setenv("SHELL", "/bin/sh", 1);  // (fs_run's: a CI runner's account may have /usr/bin/false)
    const char* tmp = std::getenv("TMPDIR");
    const std::string top = std::string(tmp ? tmp : "/tmp") + "/golden files", root = top + "/p", work = top + "/work";
    std::filesystem::remove_all(top);
    std::filesystem::create_directories(root + "/tests/golden");
    std::filesystem::create_directories(root + "/data");
    const std::string all = "for f in tests/golden/* data/*; do echo \"$f=$(cat \"$f\")\"; done";
    sh(root, "echo one >tests/golden/a.txt; echo two >'tests/golden/b c.txt'; echo three >tests/golden/gone.txt; echo src >data/table.csv; echo free >data/free.txt");
    const std::string update = "echo ONE >tests/golden/a.txt; echo TWO >'tests/golden/b c.txt'; rm tests/golden/gone.txt; mkdir -p tests/golden/sub; echo new >tests/golden/sub/n.txt; echo SRC >data/table.csv; (exit 3)";
    const std::string was = "tests/golden/a.txt=one|tests/golden/b c.txt=two|tests/golden/gone.txt=three|data/free.txt=free|data/table.csv=src";
    const std::string said = "blit: the tests run once to see what they would write; the expected files are then put back";
    check("run, its status kept", sh(root, golden_trial_sh(root, work, {}, update) + "; echo $?"), said + "|3");
    // (Not in git, and nothing says data/table.csv is an expected one: as the run left it.)
    std::string left = was;
    left.replace(left.size() - 3, 3, "SRC");
    check("the files as they were", sh(root, all), left);
    check("a folder it made, gone", sh(root, "ls -d tests/golden/sub 2>/dev/null || echo gone"), "gone");
    std::string text;
    (void)fs_read(work + "/changes", &text);
    std::string got;
    for (const GoldenTouched& t : golden_touched(text)) got += (got.empty() ? "" : ", ") + std::string(1, t.how) + " " + t.path;
    check("what it changed", got, "M tests/golden/a.txt, M tests/golden/b c.txt, D tests/golden/gone.txt, A tests/golden/sub/n.txt");
    check("old and new kept", sh(work, "cat old/tests/golden/a.txt 'new/tests/golden/b c.txt' new/tests/golden/sub/n.txt old/tests/golden/gone.txt"), "one|TWO|new|three");

    // With a glob of one's own; and in git, any file it has, changed since or not.
    sh(root, "echo src >data/table.csv");
    sh(root, golden_trial_sh(root, work, {"data/*.csv"}, update));
    check("test.golden_files", sh(root, all), was);
    if (sh(root, "git init -q . && git add tests data/table.csv && echo ok") == "ok") {
        sh(root, "echo mine >data/table.csv");
        sh(root, golden_trial_sh(root, work, {}, update));
        std::string mine = was;
        mine.replace(mine.size() - 3, 3, "mine");
        check("one git has, with changes of its own", sh(root, all), mine);
        sh(root, "git add data/table.csv");
        sh(root, golden_trial_sh(root, work, {}, update));
        check("and with none", sh(root, all), mine);
        check("shown as changed", sh(work, "grep -c table changes; cat old/data/table.csv new/data/table.csv"), "1|mine|SRC");
    }
    // Stopped in the middle: put back all the same.
    sh(root, golden_trial_sh(root, work, {"data/*"}, "echo ONE >tests/golden/a.txt; kill -TERM $$; sleep 1"));
    check("stopped: the files as they were", sh(root, "cat tests/golden/a.txt"), "one");
    std::filesystem::remove_all(top);
}

std::string defs(std::string_view text) {
    std::string out;
    for (const CppTestDef& d : find_cpp_tests(text)) out += (out.empty() ? "" : " | ") + std::to_string(d.line + 1) + (d.kind == CppTestDef::kSuite ? "s " : d.kind == CppTestDef::kTemplate ? "t " : " ") + d.name;
    return out;
}
TestCase listed(TestCase::Runner r, std::string id, std::vector<std::string> command) {
    TestCase t;
    t.runner = r, t.id = std::move(id), t.command = std::move(command);
    return t;
}
std::string is(const CppTestDef& d, const TestCase& t) { return cpp_test_is(d, t) ? "yes" : "no"; }

void cpp_tests() {
    check("GoogleTest's", defs("#include <gtest/gtest.h>\nTEST(Math, Adds) {}\nTEST_F(Fixture,\n       Works) {\n}\nTEST_P(Params, Hold) { TEST(not, one); }\nTYPED_TEST(Typed, Fits) {}\n// TEST(Out, Commented)\n/* \nTEST(Out, Too) */\n#define X TEST(No, Macro)\n"),
          "2s Math.Adds | 3s Fixture.Works | 6s Params.Hold | 6s not.one | 7s Typed.Fits");
    check("Catch2's", defs("TEST_CASE(\"adds, [and] \\\"quotes\\\"\", \"[math]\") {}\nTEST_CASE_METHOD(Fix<int, 3>, \"with a fixture\") {}\nSCENARIO(\"a cart\") {}\nTEMPLATE_TEST_CASE(\"sizes\", \"[t]\", int, long) {}\n"
                           "TEST_CASE(\n    \"in two \"\n    \"pieces\") {}\nCATCH_TEST_CASE(\"prefixed\") {}\nTEST_CASE() {}\nauto s = R\"(\nTEST_CASE(\"in a string\")\n)\";\nint n = 1'000;\nTEST_CASE(R\"(raw)\") {}\n"),
          "1 adds, [and] \"quotes\" | 2 with a fixture | 3 Scenario: a cart | 4t sizes | 5 in two pieces | 8 prefixed | 14 raw");
    const CppTestDef one{0, "Math.Adds", CppTestDef::kSuite};
    check("a program's own", is(one, listed(TestCase::kFramework, "Math.Adds", {"/t", "--gtest_filter=Math.Adds"})), "yes");
    check("a parameter's", is(one, listed(TestCase::kFramework, "Few/Math.Adds/3", {})), "yes");
    check("a type's", is(one, listed(TestCase::kFramework, "Few/Math/0.Adds", {})), "yes");
    check("CMake's name for a type's", is(one, listed(TestCase::kCTest, "Math.Adds<int>", {})), "yes");
    check("by what CTest runs, under a prefix", is(one, listed(TestCase::kCTest, "unit-Math.Adds", {"/t", "--gtest_filter=Math.Adds"})), "yes");
    check("not one that starts so", is(one, listed(TestCase::kFramework, "Math.AddsMore", {})), "no");
    check("nor one whose suite ends so", is(one, listed(TestCase::kFramework, "MyMath.Adds", {})), "no");
    const CppTestDef t{0, "sizes", CppTestDef::kTemplate}, plain{0, "sizes", CppTestDef::kName};
    check("Catch2's type", is(t, listed(TestCase::kFramework, "sizes - int", {})), "yes");
    check("doctest's type", is(t, listed(TestCase::kFramework, "sizes<int>", {})), "yes");
    check("not a plain test's", is(plain, listed(TestCase::kFramework, "sizes - int", {})), "no");
    check("Catch2's by what CTest runs", is({0, "a, b", CppTestDef::kName}, listed(TestCase::kCTest, "unit: a, b", {"/t", "a\\, b"})), "yes");
    const TestCase a = listed(TestCase::kCTest, "", {"/t", "--gtest_filter=A.B/0", "--x"}), b = listed(TestCase::kCTest, "", {"/t", "--gtest_filter=A.B/1", "--x"}), c = listed(TestCase::kCTest, "", {"/u", "--gtest_filter=A.B/1", "--x"});
    check("cases in one go", joined(cases_command({&a, &b})), "/t --gtest_filter=A.B/0:A.B/1 --x");
    check("not two programs'", joined(cases_command({&a, &c})), "");
    const TestCase d = listed(TestCase::kFramework, "", {"/t", "sizes - int"}), e = listed(TestCase::kFramework, "", {"/t", "sizes - long"});
    check("Catch2's in one go", cases_command({&d, &e}).at(1), "sizes - int,sizes - long");
    // Every row of cpptests.hpp is whole: what lists its tests, picks some of
    // them, reports them, and gives it to a new project.
    for (const CppTests& f : kCppTests) {
        const std::string name(f.name);
        check("found by its name", std::string(blit::cpp_tests(f.name)->name), name);
        check((name + ": all of its fields").c_str(), !f.words[0].empty() && !f.ask[0].arguments.empty() && !f.report[0].empty() && !f.seed.empty() && !f.link.empty() && !f.header.empty() ? "yes" : "no", "yes");
        check((name + ": known by its first test's file").c_str(), std::string(cpp_test_library(f.header)), name);
        check((name + ": asked of a program by its words").c_str(), cpp_tests_which().find("echo \"" + name + " $p\"") != std::string::npos ? "yes" : "no", "yes");
        check((name + ": its report's path last").c_str(), framework_args(f.name, {}, "/r.xml").back().ends_with("/r.xml") ? "yes" : "no", "yes");
    }
    check("no other", blit::cpp_tests("Boost") ? "one" : "none", "none");
    check("the library", std::string(cpp_test_library("#include \"catch2/catch_all.hpp\"")) + " " + std::string(cpp_test_library("#include <gmock/gmock.h>")) + " " + std::string(cpp_test_library("#include <vector>")), "Catch2 GoogleTest ");
}

}  // namespace

int main() {
    names();
    ways();
    decisions();
    trial();
    cpp_tests();
    if (!failed) std::puts("goldenfiles: ok");
    return failed != 0;
}
