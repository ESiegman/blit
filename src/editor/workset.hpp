#pragma once
// A working set per branch (after Mylyn's task context: Kersten and Murphy,
// FSE 2006): the files, and the places in them, visited while a branch was
// checked out, kept per branch, so that the tree and Go to file can narrow
// to them and switching back to the branch brings them back.
#include <map>
#include <string>
#include <vector>
#include "common.hpp"

namespace blit {

struct WorkFile {
    std::string path;        // from the repository's top
    std::vector<u32> lines;  // the places visited (lines from 1), the latest first
    i64 when = 0;            // last visited (seconds since 1970)
};

// Each branch's files, the latest visited first.
using WorkSets = std::map<std::string, std::vector<WorkFile>, std::less<>>;

inline constexpr size_t kWorkFilesMost = 40;   // files kept for a branch
inline constexpr size_t kWorkPlacesMost = 4;   // places kept in a file
inline constexpr u32 kWorkPlaceLines = 30;     // lines that count as the same place

// A visit: the file first; its line kept as a place of its own unless one
// already kept is within kWorkPlaceLines (that one moves to the front, as
// the line now). True if what is kept changed.
bool workset_visit(std::vector<WorkFile>& files, const std::string& path, u32 line, i64 now);

// What to write when the file may have been written by another blit on the
// same repository meanwhile: `file` is what it has, `ours` what this one
// has, `was_file` and `was_ours` the two when this one last wrote (or read)
// it. Visits of both are kept, the latest first, at most as many as for one;
// a file (or a branch) that either forgot since goes, unless visited again.
WorkSets workset_merge(const WorkSets& was_ours, const WorkSets& was_file, const WorkSets& ours, const WorkSets& file);

// Kept as text: a line a file, "BRANCH\tPATH\tWHEN\tLINE,LINE".
std::string workset_text(const WorkSets& sets);
WorkSets workset_parse(std::string_view text);

}  // namespace blit
