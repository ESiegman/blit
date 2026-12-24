#pragma once
// For the Tests tab (apptest.cpp): what is known of the failing cases of
// property-based tests (propcase.hpp), chosen to be replayed or written into
// the test's file, how a replay went; and the fixtures the tests use, drawn
// with what each cost (fixturegraph.hpp).
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "fixturegraph.hpp"
#include "propcase.hpp"
#include "tests.hpp"

namespace blit {

class BufferAccess;
class PanelHost;
class Status;
class TaskRunner;

// A run of one test that replays a case of it.
struct PropReplaying {
    std::string id;       // the test's
    std::string message;  // what it failed with before ("": it failed in several ways)
    PropCase of;
    PropReplay given;
};

class TestProps {
public:
    TestProps(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status) : docs_(docs), panels_(panels), tasks_(tasks), status_(status) {}

    // How the tests of `root` went: the cases those that failed name kept,
    // until the test passes (`run_lines`: what their whole run's output says
    // of all of them, prop_run_lines).
    void took(const std::string& root, const std::vector<TestCase>& tests, const std::string& run_lines);
    const std::vector<PropCase>* cases(const TestCase& t) const;  // (null: none)
    // One of a test's cases (asked which, where it has several), then `with`
    // it; said why, where there is none.
    void choose(const TestCase& t, std::function<void(PropCase)> with);
    // A replay has ended (`told`: with a report): said how, the test's own
    // result left as what a whole run would mean by it.
    void replayed(const PropReplaying& r, TestCase& t, const TestCase& was, bool told);
    // A case written into the test's file, opened, as one it always tries.
    void save(const std::string& root, const TestCase& t, const PropCase& c);
    void sync();  // (a file being opened for that is there)

    // The fixtures the last run's plugin wrote; those shown drawn again.
    void fixtures_took(const std::string& root, const std::string& json, const std::vector<TestCase>& tests);
    // Drawn in a tab: the last run's; before any, as `collect` (the command
    // that has pytest list the tests in `root`, the plugin's file in `dir`,
    // "" for no pytest) finds them, without what they cost.
    void fixtures_show(const std::string& root, const std::vector<TestCase>& tests, const std::string& collect, const std::string& dir);
    bool busy() const { return collecting_ || waiting_; }

private:
    void write(const TestCase& t, const PropCase& c);
    std::vector<FixtureGraph> graphs(const std::vector<TestCase>& tests) const;
    void draw(const std::vector<TestCase>& tests, bool asked);
    BufferAccess& docs_;
    PanelHost& panels_;
    TaskRunner& tasks_;
    Status& status_;
    std::string root_;  // (whose cases these are)
    std::map<std::string, std::vector<PropCase>> cases_;  // by the test's id
    std::string fixtures_root_;
    FixtureGraph pytest_;
    u64 tab_ = 0;
    bool collecting_ = false;
    std::function<void()> waiting_;  // (what is done to a file once it has loaded)
    u64 loading_ = 0;                // (that file's tab)
};

}  // namespace blit
