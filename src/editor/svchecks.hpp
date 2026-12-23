#pragma once
// What a simulation's results say of each assertion in it: how often it
// failed, and how often it held having been triggered. Each way it is
// written is a reader of its own (a row of kReaders in svchecks.cpp): the
// failures in a log (svlog.hpp), Verilator's coverage.dat (its cover
// properties, and the covers svtrigger.hpp puts beside the assertions),
// Questa's assertion and directive reports, VCS's and Xcelium's assertion
// summaries, GHDL's PSL report, OSVVM's alerts (its YAML, or its log) and
// UVVM's checks and alerts. A text is given to all of them, since a log can
// hold more than one, and what they say of one assertion is put together.
// Knows no window.
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "common.hpp"
#include "svlog.hpp"

namespace blit {

// Assertions, each once: the same one is known by its path, by its place in
// the sources where one of the two has no path, by a path that stands for
// every instance, or by the end of a path where only that is written.
class CheckTable {
public:
    std::vector<AssertRow> rows;
    size_t find(const AssertRow& r) const;  // (npos: none)
    size_t add(const AssertRow& r);         // its row, made if there was none (with r's counts, else what the two say put together)
    static constexpr size_t npos = static_cast<size_t>(-1);

private:
    void index(size_t i);
    std::unordered_map<std::string, size_t> paths_;
    std::vector<size_t> patterns_;  // (those whose path stands for every instance)
    std::unordered_map<std::string, std::vector<size_t>> places_;  // ("tb.sv:12")
};

// A run's results: `every` is whether all that was checked is there (UVVM's
// log with its checks that held in it), so that a check not named was not reached.
struct CheckResults {
    std::vector<AssertRow> rows;
    bool every = false;
};

// What one text says (a log, a report), and what a run's texts say
// together (its log first: a row's `at` is a line of that one).
CheckResults checks_read(std::string_view text);
CheckResults checks_read(const std::vector<std::string>& texts);

// Whether a path is one that `pattern` stands for (* any of a name, "g[*]" any index).
bool path_matches(std::string_view pattern, std::string_view path);

}  // namespace blit
