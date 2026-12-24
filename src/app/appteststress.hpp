#pragma once
// "Stress the test" for the Tests tab (apptest.cpp): a test run many times
// at once by the scripts of stressrun.hpp, in the output terminal, on the
// machine the tests are on; its tab, with the failures by kind, each seed
// run again or debugged from its line.
#include <SDL3/SDL_events.h>

#include <functional>
#include <stop_token>
#include <string>
#include <utility>
#include <vector>

#include "buildscan.hpp"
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
};
// The Tests tab's part.
struct StressHooks {
    std::function<bool()> may_run;                                    // no run is going on (if one is, it is said)
    std::function<void(u64 term)> began;                              // in this terminal
    std::function<void()> stop;                                       // the run going on
    std::function<void(const StressOf& of, const StressState& s)> took;       // all of it over
    std::function<void(const TestCase& t, const TestSeed& seed)> debug;
    std::function<void(const TestCase& t, const StressFailure& f)> show;  // a failure's output
};

class TestStress {
public:
    TestStress(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, TermAccess& terms, StressHooks hooks);

    // Asked how many and how, then run. (A kind of test that cannot be run
    // beside itself: said why.)
    void ask(StressOf of);
    void heard(const std::string& count);  // (run.sh's, from the terminal's output)
    void ended();                          // the terminal's run has
    bool running() const { return term_ != 0; }
    bool busy() const { return readying_ || reading_ || ending_; }  // (its files being written or read)
    bool key(const SDL_KeyboardEvent& k);  // (its tab's)
    std::string dump() const;  // (the tests: the tab's text)

private:
    // A run asked for: all of it, or one failure's seed once more.
    struct Going {
        StressPlan plan;
        std::string dir;  // (plan.dir, as blit names it: another machine's too)
        int again = -1;   // (the failure, by its run)
    };
    void question(const std::string& typed, const std::string& wrong);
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
    StressAsk ask_;
    bool has_ask_ = false;  // (answered before: what is offered next)
    StressState state_;
    Going going_;
    u64 term_ = 0;
    u32 made_ = 0;
    bool readying_ = false, reading_ = false, ending_ = false;
    std::vector<StressPageRow> rows_;
    u64 page_ = 0;
};

}  // namespace blit
