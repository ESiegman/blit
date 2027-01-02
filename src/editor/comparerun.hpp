#pragma once
// Two versions (or more) of a project built and tested, each in a tree of
// its own that is thrown away (disposable.hpp): the steps, a time limit and
// a number of jobs for each, how each version ended, and the page that shows
// them. No window here: appcomparerun.cpp asks what to compare and shows it,
// and any other feature that needs two builds runs one the same way.
//
// How a version ended says where: its tree could not be made, it did not
// build, its tests could not be run, tests failed, it ran out of time, it was
// stopped. A build that fails is never a test that fails.
#include <functional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "disposable.hpp"

namespace blit {

// A line for sh, run in the project's folder of the tree. In it: {build} the
// tree's build folder, {junit} the file its JUnit report goes in, {jobs} how
// many it may run at once.
struct SideStep {
    bool test = false;  // (else it builds: what fails is the build)
    std::string command;
    u32 seconds = 3600;  // the most it may take
};

struct SidesAsk {
    std::string dir = {};              // the project's folder in the repository ("": its top)
    std::vector<TreeInput> sides = {};  // the base first
    std::vector<SideStep> steps = {};
    std::vector<std::string> env = {};  // the project's ("NAME=value"); a path in it to the checkout is the tree's in a tree
    u32 jobs = 0;                      // at once (0: half of this machine's)
    bool outside = false;              // let reach the network and boards
    std::string blit = {};             // Disposable::Program's
};

enum class SideEnd : u8 { kGoing, kNotMade, kNotBuilt, kNotTested, kTestsFailed, kTooLong, kStopped, kWell };

struct StepRun {
    enum State : u8 { kWaiting, kRunning, kDone };
    bool test = false;
    State state = kWaiting;
    int code = 0;
    double seconds = 0;
    bool counted = false;  // (it wrote a report: these are of it)
    u32 passed = 0, skipped = 0;
    std::vector<std::string> failed;  // the tests that did, by name
    std::string log;                  // its output's file
    std::vector<std::string> last;    // the end of that, where it did not go well and no test is named
};
struct SideRun {
    std::string name = {};
    SideEnd end = SideEnd::kGoing;
    std::string why = {};  // (kNotMade, kNotTested)
    std::vector<StepRun> steps = {};
};
struct SidesState {
    std::string doing;  // what it is at ("building the base"; "": it is over)
    std::string why;    // why nothing was run ("": it was)
    bool over = false, stopped = false;
    std::vector<SideRun> sides;
};

// All of it, to its end (a worker's call): the trees pinned and made, then
// each built and tested, one after another. `tell` is given how far it is, on
// this thread; it is in the run's record too, each time. A stop ends it at
// once, whatever it is at, and nothing after that is begun. Nothing is made,
// or run, of a folder that is not trusted.
SidesState sides_run(Disposable& run, const SidesAsk& ask, const std::stop_token& stop, const std::function<void(const SidesState&)>& tell = {});

// What is kept in the run's record (DisposableRecord::facts), and read again:
// what was asked (but the environment's values, which may be secrets), and
// how it went. One whose record says that it goes on and that nobody has was
// cut short.
std::string sides_json(const SidesAsk& ask, const SidesState& s);
bool sides_read(const DisposableRecord& r, SidesAsk* ask, SidesState* s);

// How a version ended, in a few words: "does not build", "2 of 14 tests failed".
std::string side_words(const SideRun& s);
// And all of them, in a line: "base passed (14 tests), candidate does not build".
std::string sides_sum(const SidesState& s);
// The tests that fail in the last version and not in the first ({} unless both counted theirs).
std::vector<std::string> sides_new_failures(const SidesState& s);

// What builds and tests a project, by its files ("": not known): the two
// lines to propose.
struct SidesCommands {
    std::string build, test;
};
SidesCommands sides_commands(const std::string& root);
// The project's variables as a tree has them: each path in them that is in
// the checkout `top`, and there in `tree` too, is the tree's.
std::vector<std::string> sides_env(const std::vector<std::string>& env, const std::string& top, const std::string& tree);

// A run as its tab shows it.
struct SidesPage {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;  // (1: went well; 2: did not; 3, 4: PanelHost's)
    std::vector<std::string> logs;  // a line each: the file Enter opens there ("": none)
};
SidesPage sides_page(const DisposableRecord& r, const SidesAsk& ask, const SidesState& s);

}  // namespace blit
