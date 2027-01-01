#pragma once
// Testing: the side panel's Tests tab (apptest.cpp): the project's tests found
// (CTest's, pytest's, a framework's own), run, debugged, their failures,
// coverage and the gutter's marks: a feature of its own, through the parts of
// AppCore it takes.
#include <SDL3/SDL_events.h>

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "bufferaccess.hpp"
#include "buildaccess.hpp"
#include "buildscan.hpp"
#include "debugaccess.hpp"
#include "frameaccess.hpp"
#include "hdlaccess.hpp"
#include "layoutaccess.hpp"
#include "jstests.hpp"
#include "matlabaccess.hpp"
#include "panelhost.hpp"
#include "pythonaccess.hpp"
#include "status.hpp"
#include "taskrunner.hpp"
#include "termaccess.hpp"
#include "testaccess.hpp"
#include "viewaccess.hpp"
#include "workspace.hpp"

namespace blit {

class BoardAccess;
class SessionAccess;
class TestChecks;
struct TestCase;
class TestGolden;
struct GoldenTrial;
struct PropReplaying;
class TestHardware;
class TestProps;
class TestStress;
struct StressHooks;
struct TestSeed;

class TestsFeature {
public:
    TestsFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build,
                 DebugAccess& debug, HdlAccess& hdl_tools, PythonAccess& python, MatlabAccess& matlab, TestAccess& tests, TermAccess& terms,
                 FrameAccess& frame, ViewAccess& views, LayoutAccess& layout, BoardAccess& board, SessionAccess& session);
    ~TestsFeature();
    void create();
    void find(bool built = false);  // (built: after a build, which leaves the compilers' test suites as listed)
    void arrived();  // (a file from another machine is in its tab)
    // (trial: run to have the expected files written again, to be looked over: apptestgolden.hpp)
    void run(const std::vector<size_t>& which, bool coverage = false, const std::shared_ptr<const GoldenTrial>& trial = {},
             const std::shared_ptr<const PropReplaying>& replay = {});  // (replay: one test, on one case that failed: apptestprops.hpp)
    void run_touched();  // the tests the change touches (testpick.hpp)
    void run_failed();
    void run_here();
    void run_around(bool in_class);  // (every test of the file in front, or of the class the cursor is in)
    void debug_here();
    void ended(u64 doc);
    void closed(u64 doc);  // (a run's terminal closed before its end)
    void locate_fault();
    void feature_lines();
    void hypothesis_show();
    void property_replay(bool debugged, bool in_tab = false);  // (a property-based test's failing case, run again alone, or in the debugger)
    void property_save();                 // (written into the test's file)
    void fixtures_show();                 // (what the tests need set up, as a graph with what each cost)
    void fixtures_settle();               // (the tests: until it is drawn)
    std::string located_dump();
    void reduce();  // "Reduce this failure…": the file in front made smaller while a command still fails the same way
    void doc_closed(u64 doc);  // (where its tests are defined, let go)
    void tests_changed();  // looked for again (init.lua's runners changed)
    void waves_chosen();   // (the Tests tab's chosen test's; none chosen, the first that failed)
    void output(const std::string& task, const std::string& key, const std::vector<BuildScan::TestResult>& results);  // (a task's output's, as it gives them)
    void task_ended(const std::string& task, int status, bool stopped);  // (a Build tab task the Tests tab lists, as `make test`: how it went)
    void live(u64 doc, const std::vector<BuildScan::TestResult>& results);  // (a run's, pytest's, as blit's plugin says each as it ends)
    void saved(const std::string& path);  // (a file saved: the tests run again, when that is on)
    void on_save_toggle();
    // "Review the changed expected files": the received files beside them, and
    // the failed tests (`which`; none: all of them) run to write them again.
    void golden_review(const std::vector<size_t>& which = {});
    TestGolden& golden() { return *golden_; }
    void hardware_show();  // (what the hardware tests measured: apptesthw.hpp)
    void hardware_changed();  // (the boards may have)
    std::vector<std::tuple<size_t, std::string, u8>> tests_about(const std::string& word, const std::string& path, size_t most);
    double suspect_in(const std::string& path, u32 first, u32 last, u32* line);
    u64 gen() const;
    u64 shown_gen() const { return gen_; }  // (what the Tests tab shows: counts up whenever it may have changed)
    u32 gutter(const Doc& d, u64 line);
    u32 gutter_debug(const Doc& d, u64 line);  // (the cell after it: a test's debug button)
    bool gutter_click(const SDL_MouseButtonEvent& b);
    void panel_draw(struct TextBox& box, bool focused);
    void panel_click(int row, int col, const SDL_MouseButtonEvent& b);
    bool panel_key(const SDL_KeyboardEvent& k);
    std::string dump(const std::string& how = {});  // (rows: the tab's rows; drawn:COLS, what each says at that width; live:N, N tests marked while the run goes on)
    const struct FileCoverage* coverage(const Doc& d);  // (the lines a run with coverage ran in it, while shown and the file is as it was)
    void coverage_toggle();
    const struct FileCoverage* coverage_file(const std::string& full);  // (the lines the last run with coverage ran in a file, shown or not)
    void junit_pick();
    void junit_again();  // (after a task's run: the reports read before, and twister's, read again if they changed)
    u32 take_outcomes(const std::vector<struct TestOutcome>& outcomes);  // (a CI run's JUnit reports: how many were the Tests tab's)
    size_t take_coverage(std::vector<std::pair<std::string, FileCoverage>> files, const std::string& root);  // (a CI run's lcov)
    std::string coverage_dump();
    void failure_chosen();  // (the Tests tab's chosen test, else the one at the cursor, else the first that failed)
    void failure_line(bool in_tab = false);  // to the line where that test failed (in_tab: only the one chosen there)
    void until_fails(size_t times = 0, bool in_tab = false);  // (0: as test.repeat says; in_tab: the test chosen there)
    void until_fails_recorded();         // "Record the test until it fails (rr chaos mode)"
    void stress(bool in_tab = false);               // "Stress the test": many runs of it at once (appteststress.hpp)
    bool stress_key(const SDL_KeyboardEvent& k);    // (its tab's)
    void stressed(u64 doc, std::vector<BuildScan::TestResult>* results);  // (a terminal's results: how far such a run is, taken out of them)
    std::string stress_dump();                      // (the tests: its tab's text, once it has ended)
    std::string failure_dump();  // (the tests: the failure tab's lines)
    void after_build(u64 doc, int status);
    static bool plugins_write(const std::string& dir);  // blit's Python modules that run tests, in a folder (a run kept, run again)

private:
    struct TestUi;
    struct Found;
    struct Around;
    Around around(bool in_class);
    void taken(Found* f);
    struct Touched;
    static Touched touched_by(const std::string& root, const std::string& out, const std::set<std::string>& suites);
    void run_touching(const std::string& root, const Touched& t);
    bool tests_stale();  // never looked for, or looked for in another folder than the one worked in
    bool tests_unready();  // being looked for, never looked for, or looked for in another folder: a run waits for them (looked for again)
    void debug(size_t i, const TestSeed* seed = nullptr);  // (seed: what gives it one)
    void debug_these(const std::vector<size_t>& which);  // (a definition's: all its cases in one session, where its runner can)
    void press(u64 line, const std::vector<size_t>& which, bool debugged);  // (a button beside a test: one not in the list built and looked for first)
    void debug_cocotb(size_t i);
    void debug_adapted(size_t i, const TestSeed* seed);  // (a TestAdapter's: built, then debugged)
    void debug_suite(size_t i, const TestSeed* seed);
    void take(std::vector<std::string> texts);  // (the run's reports, as read)
    void keep_results();  // (how they went, for when blit runs next)
    void take_run(std::vector<std::string> texts);
    void take_suites(const std::string& of, const std::vector<JsOutcome>& outcomes, std::vector<BuildProblem>* problems, u32* passed, u32* failed);
    void each(std::vector<size_t> which, std::function<void()> done);  // (done: with what each ran, until it returns)
    void each_next();
    void take_hypothesis(std::vector<struct HypoStats> stats);
    void waves(size_t i);  // a test's waves: its counterexample's trace, else the dump its last run wrote
    std::vector<size_t> at_cursor();
    i64 unlisted_at_cursor();
    void debug_program(const TestCase& t, const TestSeed* seed = nullptr);  // (one of a C or C++ program's, CTest's or its own)
    StressHooks stress_hooks();
    void run_hardware(std::vector<std::string> ids, std::vector<std::string> after, u32 times);  // (then the tests `after`)
    const std::vector<std::pair<u32, int>>& defs(const Doc& d);
    std::vector<size_t> row_tests(u32 row);
    void row_open(u32 row);  // (Enter, a double click)
    std::vector<size_t> meant(bool in_tab);
    i64 property_meant(bool in_tab);  // (the test whose failing case is meant; -1: none, and said)
    void debug_unittest(size_t i, const TestSeed* seed);
    void junit_read(const std::string& path, bool say, i64 was = -1);  // a JUnit report's results, unless it is as it was then (its change time)
    void junit_take(const std::string& path, const std::string& xml, bool read, i64 when, bool say);
    // The same for a run asked for before it could start: its tests by their keys, how many times.
    void run_keys(const std::vector<std::string>& keys, u32 repeat, bool coverage, const std::shared_ptr<const GoldenTrial>& trial, const std::shared_ptr<const PropReplaying>& replay);
    void task_next();  // (the next of the Build tab's test tasks asked for)
    std::optional<std::string> task_dir(const std::string& key, const std::vector<std::string>& dirs);
    void failure_show(size_t i, bool next = false);  // (next: shown already, another of its checks)
    void suites_took(const std::vector<size_t>& failed, bool alone);  // (tests that are files of checks, failed: each check read, a problem at its line; alone: the run had no others)
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    DebugAccess& debug_;
    HdlAccess& hdl_tools_;
    PythonAccess& python_;
    MatlabAccess& matlab_;
    TestAccess& tests_;
    TermAccess& terms_;
    FrameAccess& frame_;
    ViewAccess& views_;
    SessionAccess& session_;
    std::unique_ptr<TestChecks> checks_;  // (compilers' test suites': what each failed one's checks said)
    std::unique_ptr<TestHardware> hardware_;
    std::unique_ptr<TestGolden> golden_;
    std::unique_ptr<TestProps> props_;
    std::unique_ptr<TestStress> stress_;
    std::shared_ptr<TestUi> testui_;
    u64 gen_ = 1;  // counts up whenever what the Tests tab shows may have changed
};

}  // namespace blit
