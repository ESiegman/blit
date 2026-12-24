#pragma once
// Two versions of a branch compared commit by commit ("Git: Compare two
// versions of the branch"): git range-diff's output read, and shown as a
// list of the commits (the same, changed, only in one of the two), each
// changed one with how its patch differs under it.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "gitrun.hpp"

namespace blit {

struct RangeCommit {
    enum Kind : u8 { kSame, kChanged, kGone, kNew };  // git's = ! < >
    Kind kind = kSame;
    int old_n = 0, new_n = 0;  // its place in each version, from 1 (0: not in it)
    std::string old_hash, new_hash, subject;
    std::vector<std::string> diff;  // a changed one's: its patches' diff, git's four spaces taken off
    bool open = false;              // that diff shown
};
struct RangeDiff {
    std::string was, now;         // the two versions, as they were named
    std::string was_at, now_at;   // and the commits they are, shortened
    std::string base;             // the branch both left ("": compared from where the two part)
    std::vector<RangeCommit> commits;
};
std::vector<RangeCommit> parse_range_diff(std::string_view text);
// Whether a commit only in the old version has the subject of one only in the
// new: the same commit, most likely, too small for git to have paired.
bool range_unpaired(const std::vector<RangeCommit>& commits);

struct RangePage {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;   // 1 added, 2 taken away, 3 the accent, 4 quieter
    std::vector<int> lines;  // the commit each line is of (-1: none)
};
RangePage range_page(const RangeDiff& d);

// What was typed for the versions: "OLD NEW", "OLD..NEW", "OLD...NEW", or OLD
// alone (then the branch checked out is the new one).
void range_typed(std::string_view typed, std::string* was, std::string* now);

// Run on git's thread: the two versions compared, each from where it left
// the branch both were made from, so that what a rebase brought along is
// not listed as new.
bool range_read(const GitCaller& git, const std::string& was, const std::string& now, RangeDiff* out, std::string* why);

}  // namespace blit
