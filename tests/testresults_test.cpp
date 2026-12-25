// How tests went, kept between runs of blit (testresults.hpp): what each is
// known by, only what changed written, read back as it was, and the schema's
// step that makes the table.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#include "blitstate.hpp"
#include "statedb.hpp"
#include "testresults.hpp"

using namespace blit;

static int failed = 0;

static void check(const char* what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what, want.c_str(), got.c_str());
    ++failed;
}

static TestCase test(TestCase::Runner runner, const char* dir, const char* id, TestCase::Result result = TestCase::kNotRun) {
    TestCase t;
    t.runner = runner, t.dir = dir, t.id = id, t.name = id, t.result = result;
    return t;
}

static std::string wrote(const ResultChanges& c) { return std::to_string(c.put.size()) + " put, " + std::to_string(c.gone.size()) + " gone"; }

int main() {
    // What a test is known by.
    check("two build folders' tests of one name differ", test_result_key(test(TestCase::kCTest, "/p/build", "adds")) == test_result_key(test(TestCase::kCTest, "/p/debug", "adds")) ? "same" : "differ", "differ");
    TestCase one = test(TestCase::kFramework, "/p/build", "Suite.works"), other = one;
    one.ctest = "unit", other.ctest = "slow";
    check("and two programs' in one", test_result_key(one) == test_result_key(other) ? "same" : "differ", "differ");
    TestCase task = test(TestCase::kOutput, "Make\tmake test", "make test");
    check("one only a task's output gave is not kept", test_result_key(task), "");
    task.group = "Build tab";
    check("the task itself is", test_result_key(task).empty() ? "no" : "yes", "yes");

    const std::filesystem::path dir = std::filesystem::temp_directory_path() / ("blit-testresults-" + std::to_string(std::rand()) + "-" + std::to_string(now_ns()));
    std::filesystem::create_directories(dir);
    {
        std::string why;
        const std::unique_ptr<StateDb> db = StateDb::open((dir / "state.db").string(), blit_state_schema({}), &why);
        check("the state opened", db ? "" : why, "");
        if (!db) return 1;
        std::vector<TestCase> tests{test(TestCase::kPytest, "/p", "t.py::a", TestCase::kPassed), test(TestCase::kPytest, "/p", "t.py::b", TestCase::kFailed), test(TestCase::kPytest, "/p", "t.py::c")};
        TestCase& b = tests[1];
        b.message = "assert 1 == 2", b.fail_path = "/p/t.py", b.fail_line = 7, b.failure_output = "E   assert 1 == 2\n", b.failure_text = "text", b.seconds = 0.25, b.flaky = true, b.stats = "9 cases", b.waves = "/p/w.vcd";
        ResultsKept kept;
        ResultChanges c = kept.changed("/p", tests);
        check("those that have run are written", wrote(c), "2 put, 0 gone");
        check("written", test_results_keep(*db, c, 1, &why) ? "" : why, "");
        check("nothing new: nothing written", wrote(kept.changed("/p", tests)), "0 put, 0 gone");

        // Another blit, later.
        ResultsKept after;
        const KeptResults rows = test_results_load(*db, "/p");
        after.loaded("/p", rows);
        check("read back", std::to_string(rows.size()), "2");
        TestCase back = test(TestCase::kPytest, "/p", "t.py::b");
        if (const auto at = rows.find(test_result_key(back)); at != rows.end()) test_result_copy(at->second, &back);
        check("as it went", std::to_string(back.result) + " " + back.message + " " + back.fail_path + ":" + std::to_string(back.fail_line) + " " + back.failure_output + back.failure_text + " " + std::to_string(static_cast<int>(back.seconds * 1000)) + (back.flaky ? " flaky " : " ") + back.stats + " " + back.waves,
              "2 assert 1 == 2 /p/t.py:7 E   assert 1 == 2\ntext 250 flaky 9 cases /p/w.vcd");
        check("what it is stays", back.id + " " + back.name, "t.py::b t.py::b");
        check("what was read is not written again", wrote(after.changed("/p", tests)), "0 put, 0 gone");
        check("another folder's are others", std::to_string(test_results_load(*db, "/q").size()), "0");
        tests[0].result = TestCase::kNotRun, tests[1].result = TestCase::kPassed;
        c = after.changed("/p", tests);
        check("one that passes now, one not run any more", wrote(c), "1 put, 1 gone");
        check("written over", test_results_keep(*db, c, 2, &why) ? "" : why, "");
        const KeptResults now = test_results_load(*db, "/p");
        check("one row for each test", std::to_string(now.size()) + " " + std::to_string(now.empty() ? 0 : now.begin()->second.result), "1 1");

        // Thousands that failed with much to say: their results kept, what the first said.
        std::vector<TestCase> many;
        for (int i = 0; i < 300; ++i) {
            many.push_back(test(TestCase::kHdl, "/m", ("t" + std::to_string(i)).c_str(), TestCase::kFailed));
            many.back().failure_output = std::string(64u << 10, 'x');
        }
        ResultsKept much;
        check("many", test_results_keep(*db, much.changed("/m", many), 3, &why) ? "" : why, "");
        size_t text = 0;
        const KeptResults all = test_results_load(*db, "/m");
        for (const auto& [key, t] : all) text += t.failure_output.size();
        check("all of them kept, with as much text as there is room for", std::to_string(all.size()) + " " + std::to_string(text >> 20) + " MB", "300 8 MB");
    }
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("testresults: all passed\n");
    return failed ? 1 : 0;
}
