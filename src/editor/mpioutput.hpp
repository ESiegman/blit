#pragma once
// What the ranks of an MPI program printed, told apart: a launcher's
// labelled output (mpilaunch.hpp) read back into lines, each its rank's,
// whole again where the launcher cut one in two; those lines filtered by
// rank and by text; and as a tab's text, in the order they came or a part
// for each rank (ranks that said the same, together). Pure.
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"
#include "fieldfilter.hpp"

namespace blit {

struct ViewText;

struct MpiLine {
    int rank = -1;       // (-1: the launcher's own, or not said)
    bool error = false;  // to its standard error
    std::string text;
};

class MpiOutput {
public:
    // A line the launcher printed (`error`: as its error output).
    void add(std::string_view line, bool error);
    void clear();
    const std::vector<MpiLine>& lines() const { return lines_; }
    std::vector<int> ranks() const;  // those that have said something, in order
    u64 count() const { return count_; }      // (it grows with each piece read)
    u64 dropped() const { return dropped_; }  // the oldest lines, let go of

private:
    void piece(int rank, bool error, std::string_view text, bool ended);
    std::vector<MpiLine> lines_;
    std::map<std::pair<int, bool>, size_t> open_;  // a rank's line not ended yet (its index in lines_)
    std::map<int, size_t> of_;                     // how many lines each rank has
    u64 count_ = 0, dropped_ = 0;
};

// Which labels are in a text: whether it is a launcher's labelled output at all.
bool mpi_labelled(std::string_view text);

// "0,3-5": the lines of those ranks; then, or alone, a filter in the
// language of every one (fieldfilter.hpp): "error" the lines with it,
// "3 loss > 0.5 or nan". Its fields: "rank", "text" (the line), and what a
// line prints as fields itself ("loss=0.7"). Nothing: every line.
struct MpiFilter {
    std::vector<std::pair<int, int>> ranks;  // from, to
    std::string text;                        // the rest, as it was typed
    FieldFilter rest;
    bool any() const { return !ranks.empty() || !text.empty(); }
    bool takes(const MpiLine& l) const;
};
// False, and why, when it is none (`out` is then as it was).
bool mpi_filter(std::string_view typed, MpiFilter* out, std::string* why);
std::string mpi_filter_words(const MpiFilter& f);  // "ranks 0, 3-5, lines with \"error\""
std::string mpi_filter_typed(const MpiFilter& f);  // as it is typed

// Ranks as they are said: "0-4, 6, 7".
std::string mpi_ranks_words(std::vector<int> ranks);

struct MpiOutputShown {
    std::string heading;  // what runs, and how it goes
    std::string hints;    // the tab's keys ("": not said)
    MpiFilter filter;
    bool by_rank = false;  // a part for each rank
};
// The tab's text; `line_rank` is given each line's rank (-1: none's).
void mpi_output_text(ViewText* t, std::vector<int>* line_rank, const MpiOutput& out, const MpiOutputShown& shown);

}  // namespace blit
