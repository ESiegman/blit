#pragma once
// "Run the test many times" for the Tests tab (apptest.cpp): one question,
// how (one at a time, many at once, under rr), then a test, or the program
// F5 debugs, run by the scripts of stressrun.hpp, in the output terminal, on
// the machine the tests are on; its tab, with the failures by cause, each
// one's seed run again, debugged, or its recording replayed from its line.
// All of it is a finished run (finishedruns.hpp), opened from Recent runs.
#include <SDL3/SDL_events.h>

#include <functional>
#include <map>
#include <memory>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "buildscan.hpp"
#include "finishedruns.hpp"
#include "stressrun.hpp"
#include "tests.hpp"

namespace blit {

class BuildAccess;
class PanelHost;
class Status;
class TaskRunner;
class TermAccess;
class Workspace;

// What a seed gives a test that is debugged: arguments, environment, and the
// folder of the pytest plugin that takes it.
struct TestSeed {
    std::vector<std::string> args, env;
    std::string plugin;
    std::string module = "blit_seed";  // (the plugin's name)
    std::vector<std::string> pytest = {};  // (more words for pytest)
};

// The folder for temporary files on the machine the tests in `root` run on, as
// blit names it: blit's own, "" for none (not connected).
std::string test_tmp(const std::string& root);

// The test (or a parametrised one's cases, run together each time).
struct StressOf {
    std::vector<TestCase> tests;
    std::string root;            // the folder they were found in
    std::string pytest;          // the command that runs pytest there
    std::string before, after;   // CTest's fixtures, set up and cleared up once ("": none)
    std::string framework;       // whose seed it takes (stress_seed_args), as found in a CTest test's program
    std::vector<std::string> program = {};  // or no test: a program and its arguments, in `cwd`
    std::string cwd = {};
    std::vector<std::string> other = {};    // (beside a test: the program F5 debugs, that the question offers too, and its folder)
    std::string other_cwd = {};
    bool empty() const { return tests.empty() && program.empty(); }
};
// The Tests tab's part.
struct StressHooks {
    std::function<bool()> may_run;                                    // no run is going on (if one is, it is said)
    std::function<void(u64 term)> began;                              // in this terminal
    std::function<void()> stop;                                       // the run going on
    std::function<void(const StressOf& of, const StressState& s)> took;       // all of it over
    std::function<void(const TestCase& t, const TestSeed& seed)> debug;
    std::function<void(const TestCase& t, const StressFailure& f)> show;  // a failure's output
    // The command that runs the tests once by their own runner, built first
    // where that is needed (not called where there is none, which is said).
    std::function<void(const StressOf& of, std::function<void(std::string command)> then)> command;
    // The tests of these keys as they are now, looked for first where they have not been.
    std::function<void(const std::vector<std::string>& keys, std::function<void(StressOf of)> then)> find;
    std::function<void(const StressOf& of, const std::vector<std::string>& env)> debug_program;
    std::function<void(const std::string& dir)> replay;  // rr's recording
};

class TestStress {
public:
    TestStress(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, TermAccess& terms, StressHooks hooks);

    // Asked how, then run. (A way that a kind of test cannot be run in says why.)
    void ask(StressOf of);
    void heard(const std::string& count);  // (run.sh's, from the terminal's output)
    void ended();                          // the terminal's run has
    bool running() const { return term_ != 0; }
    bool busy() const { return readying_ || reading_ || ending_; }  // (its files being written or read)
    bool given() const { return !going_.given.empty(); }  // (run by the tests' own runner, whose reports say how each went)
    bool once() const { return going_.again >= 0; }       // (a failure's seed once more)
    const StressState& state() const { return state_; }
    const StressOf& of() const { return of_; }
    bool key(const SDL_KeyboardEvent& k);  // (its tab's)
    std::string dump() const;  // (the tests: the tab's text)

private:
    // A run asked for: all of it, or one failure's seed once more.
    struct Going {
        StressPlan plan;
        std::string dir;  // (plan.dir, as blit names it: another machine's too)
        int again = -1;   // (the failure, by its run)
        std::string given;  // (the tests' own runner's command)
    };
    std::string start(const StressAsk& a);  // (the question's answer: why it cannot be, else "")
    void with_tests(std::function<void()> go);  // (those of a finished run found first)
    void again(const FeedRun& r);
    void open_kept(const FeedRun& r, const RunFile& f);
    void began();  // (the finished run it will be)
    void keep();   // (and is)
    void replay(const StressFailure& f);
    void show(const StressFailure& f);
    const TestCase& one_of(const StressFailure& f) const;
    bool trusted(const StressOf& of);
    void begin(StressAsk ask, u32 seed, bool same, int again = -1);
    void make(Going g);
    void write(Going g, std::string program, std::vector<std::string> env);
    std::string command(const Going& g, const std::string& program, const std::vector<std::string>& env) const;
    void work(std::function<std::function<void()>(std::stop_token)> job);
    void read_more();
    void open();
    void fill();
    std::string name() const;
    std::string tmp() const;
    std::string seed_plugin() const;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    TermAccess& terms_;
    StressHooks hooks_;
    StressOf of_, asked_;  // (asked_: the question's, before it is answered)
    std::string alone_, no_rr_;  // (why what is asked about can only be run one at a time, or not under rr; "")
    std::map<StressWay, StressAsk> answers_;  // (each way's last: what is offered next)
    StressWay last_ = StressWay::kOne;
    StressKept kept_;  // what its tab shows
    StressState& state_ = kept_.state;
    bool from_file_ = false;  // (read from a finished run)
    RunHandle run_;
    std::map<std::string, std::string> recordings_;  // (where each is)
    u32 keeping_ = 0;
    Going going_;
    u64 term_ = 0;
    u32 made_ = 0;
    bool readying_ = false, reading_ = false, ending_ = false;
    std::vector<StressPageRow> rows_;
    u64 page_ = 0, said_ = 0;  // (said_: a program's output)
};

}  // namespace blit
