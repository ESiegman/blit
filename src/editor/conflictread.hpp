#pragma once
// Conflicts read from a file's own text: the markers git (or another
// version control, or merge(1)) left between its lines, with the common
// ancestor's between them (diff3 and zdiff3) or without. Pure: text in, the
// merge out, as the merge tab shows one made from git's three versions.
#include <string_view>

#include "git.hpp"

namespace blit {

// The merge a file's markers say: the lines outside them alike in all three
// texts, each conflict open. No conflicts (open() is 0) where the text has
// no whole one: markers that do not close are text like any other. The
// markers may be longer than git's seven (conflict-marker-size), and those
// of a conflict inside an ancestor (longer than those around it) are that
// ancestor's text.
GitMerge read_conflicts(std::string_view text);

// The merge of a file git has in conflict: from its three versions, or,
// where the file has been edited since git wrote its markers (a conflict
// settled by hand, a line changed outside them), from the file as it is,
// so that what was done there is kept; the ancestor of conflicts whose
// markers leave it out then comes from `base`.
GitMerge merge_with_file(std::string_view base, std::string_view yours, std::string_view theirs, std::string_view file);

// Whether that merge `m` has nothing of a file someone settled by hand: no
// marker is left in it, and it is neither side's version (which git leaves
// there where one side deleted it) nor what the merge comes to.
bool merge_leaves_out(const GitMerge& m, std::string_view yours, std::string_view theirs, std::string_view file);

}  // namespace blit
