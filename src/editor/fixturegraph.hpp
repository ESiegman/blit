#pragma once
// What tests need set up before them, as a graph: pytest's fixtures, CTest's
// (FIXTURES_SETUP and FIXTURES_REQUIRED), each with how long it is kept (its
// scope), how many tests use it and what it cost in the last run, those that
// took much of the time marked. Each runner is a reader that gives a
// FixtureGraph; the diagram tab's page (apptestprops.cpp opens it) is made
// from those alone.
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "diagrampage.hpp"
#include "tests.hpp"

namespace blit {

struct Fixture {
    std::string name;
    std::string scope;  // "function", "module", "session"; CTest's: "run"
    std::string file;   // where it is written, as the machine it ran on names it ("": not known)
    u32 line = 0;       // from 1
    bool params = false;       // set up once for each of its parameters
    bool own = true;           // the project's (else the runner's, or a plugin's)
    std::vector<size_t> needs;  // the fixtures it needs itself, in the graph's list
    u32 tests = 0;             // the tests that use it, itself or through another
    std::vector<std::pair<std::string, u32>> where;  // in which files (CTest's: which tests), most first
    u32 setups = 0;
    double setup = 0, teardown = 0;  // seconds, all its times together, without those it needs
    double cost() const { return setup + teardown; }
};

struct FixtureGraph {
    std::string runner;  // "pytest", "CTest"
    u32 tests = 0;       // in the run it is of
    u32 workers = 0;     // (run by so many at once, each with fixtures of its own: pytest-xdist; 0: by one)
    bool ran = false;    // the tests ran: what each fixture cost is known
    std::vector<Fixture> fixtures;
};

// What blit's pytest plugin wrote ($BLIT_FIXTURES's file); `root`: the
// project's folder there. False: it is not that.
bool pytest_fixtures_read(std::string_view json, std::string_view root, FixtureGraph* g);
// CTest's, from its tests' properties and how long each last took.
FixtureGraph ctest_fixtures(const std::vector<TestCase>& tests);

// Whether a fixture took enough of all their time to look at: 2, a fifth of
// it or more; 1, a twentieth; 0. (Under a twentieth of a second, never.)
int fixture_weight(const FixtureGraph& g, const Fixture& f);

// The graphs in a diagram tab, one for each runner with fixtures, an arrow
// from each fixture to those that need it, and a table of them all. `host`
// is put before their files' paths ("ssh://lab", or "").
DiagramPage fixture_page(const std::vector<FixtureGraph>& graphs, const std::string& host);

std::string fixture_time(double seconds);  // "2.40 s", "35 ms", "under 1 ms"

// blit's pytest plugin (blit_fixtures.py): the fixtures the run's tests use,
// with what each cost, written to $BLIT_FIXTURES as the run ends.
extern const std::string_view kFixturePytest;

}  // namespace blit
