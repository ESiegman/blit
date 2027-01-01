#pragma once
// Hardware tests in the Tests tab (apptest.cpp): the project's *.hw.lua
// files (hwtests.hpp), each of their tests listed once for each run
// configuration with a board, run by the Lua that has the hardware
// (apphwscripts.hpp) once the user has armed it, and the page of what they
// measured, a board a column.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <unordered_map>
#include <vector>

#include "buildscan.hpp"
#include "hwgate.hpp"
#include "hwtests.hpp"
#include "tests.hpp"

namespace blit {

class BoardAccess;
class BuildAccess;
class PanelHost;
class SessionAccess;
class Status;
class TestAccess;
class Workspace;

class TestHardware {
public:
    TestHardware(PanelHost& panels, Status& status, Workspace& workspace, BuildAccess& build, BoardAccess& board, SessionAccess& session, TestAccess& tests);

    struct File {
        std::string path, shown;  // in full, and from the project's folder
        std::vector<HwTest> tests;
        size_t text = 0;  // (its text's hash)
    };
    // The project's files of them (on any thread).
    static std::vector<File> look(const std::string& root, std::stop_token stop);
    void found(std::vector<File> files);
    bool any() const { return !files_.empty(); }
    // The tests put in the list, in place of those there, where they are not
    // the ones of the boards there are now (`again`: whether or not they
    // are). True: the list has changed.
    bool list(std::vector<TestCase>* tests, bool again);
    // Why none of them are listed ("": they are, or there are none).
    std::string why_none() const;

    // Whether they may be run now: the folder trusted, hardware armed. If
    // not, the user is asked, and `again` run if they agree.
    bool may_run(size_t how_many, std::function<void()> again);
    struct Asked {
        std::vector<std::string> ids;  // (of tests in the list)
        u32 times = 1;                 // (until one fails, at most so many times)
        std::function<void()> changed;                           // what the list says has changed
        std::function<void(const std::string& said)> over;       // the run is over
    };
    void run(std::vector<TestCase>* tests, Asked asked);
    void stop();
    bool running() const { return asked_.over != nullptr; }
    void saved() { ++saves_; }  // (a file: a test that failed before it and passes after is not flaky)

    // "Show what the hardware tests measured".
    void page();

private:
    struct Ran {
        TestCase last;  // the test, as its last run left it
        std::vector<HwMeasure> measures;
        std::string log;
        bool loose = false;  // (not in its file's text by name: known since it ran)
    };
    void go();
    void heard(const HwTestNews& n);
    void took(const std::string& id, TestCase::Result result, const HwTestNews& n);
    void over(const std::string& why);
    TestCase* test(const std::string& id);
    bool fill();
    PanelHost& panels_;
    Status& status_;
    Workspace& workspace_;
    BuildAccess& build_;
    BoardAccess& board_;
    SessionAccess& session_;
    TestAccess& tests_;
    std::shared_ptr<const HwGate> gate_;
    std::vector<File> files_;
    std::vector<std::string> boards_;  // (the ones listed)
    std::unordered_map<std::string, Ran> ran_;  // (by id)
    std::unordered_map<std::string, u64> failed_at_;  // (by the saves there had been)
    u64 saves_ = 0;
    // The run going on.
    std::vector<TestCase>* list_ = nullptr;
    Asked asked_;
    std::vector<HwTestRun> runs_;
    std::vector<BuildProblem> bad_;
    std::string now_;  // (the test that is running: its id)
    u32 round_ = 0, passed_ = 0, failed_ = 0, skipped_ = 0;
    bool stopped_ = false;
    std::shared_ptr<struct RunUnderWay> kept_;  // (for Recent runs: finishedruns.hpp)
    u64 problems_ = 0;  // (the Problems tab's group)
    u64 page_ = 0;      // (the page's tab)
};

}  // namespace blit
