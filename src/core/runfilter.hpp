#pragma once
// A filter of the Recent Runs feed (fieldfilter.hpp's language): "status ==
// failed and commit == HEAD", "kind = sweep took > 10m", "solver !gpu". Its
// fields are a run's: status, kind, name, command, commit, branch, folder,
// took, age, errors, warnings, pinned. A word alone is looked for in the
// run's name, command, kind, commit, branch and how it ended.
#include <string>
#include <string_view>
#include <vector>

#include "fieldfilter.hpp"
#include "runfeed.hpp"

namespace blit {

// The kinds of runs the feed has ("sweep"), in the order they are offered.
const std::vector<std::string_view>& run_kinds();

class RunFilter {
public:
    // What was typed, read (nothing typed: every run passes). False, and why.
    static bool read(std::string_view typed, RunFilter* out, std::string* why);
    // `head`: the commit checked out ("": none is known); `now`: seconds since 1970.
    bool pass(const FeedRun& r, const std::string& head, i64 now) const;
    bool empty() const { return tree_.empty(); }
    const std::string& text() const { return text_; }
    bool asks_head() const { return asks_head_; }

private:
    FieldFilter tree_;
    std::string text_;
    bool asks_head_ = false;
};

// How a run ended, in the filter's one word: "ok", "failed", "stopped".
std::string_view run_status_word(const FeedRun& r);
// "90", "1.5s", "20m", "2h", "3d" in seconds.
bool run_seconds_read(std::string_view typed, double* seconds);

}  // namespace blit
