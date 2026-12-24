#pragma once
// One expression's value in each rank of an MPI program (Debugger::
// debug_ask_ranks asks for them), compared: ranks with the same value
// together, the ones that differ from the rest marked, a struct's or an
// array's by the members that are not the same everywhere; as a tab's text.
// Pure.
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "debugtext.hpp"

namespace blit {

struct ViewText;

// A rank's answer.
struct RankValue {
    int rank = -1;      // (-1: a session that is no rank's)
    std::string name;   // the session's: "rank 5"
    bool asked = true;  // (its answer has not come yet)
    std::string why;    // why it has none: "running"
    std::string function, path;  // the frame it was read in ...
    u32 line = 0;                // ... and where in it the rank is, from 1
    std::shared_ptr<DebugValue> value;
};

// "rank 12" is 12; -1 for another name.
int rank_of_session(std::string_view name);

// A place in the value ("" the whole, "vel.x", "u[3]"), and which ranks have
// what there: the groups by size, the largest first (an address is not
// compared, only whether it is null and what it points at).
struct ValueGroup {
    std::string value;
    std::vector<size_t> who;  // (places in the answers)
    bool odd = false;         // apart from the rest
};
struct ValuePlace {
    std::string path;
    std::vector<ValueGroup> groups;
    size_t lacks = 0;  // the ranks whose value has no such place
};
struct RankCompare {
    std::vector<ValuePlace> differ;  // places not the same on every rank that answered
    std::vector<ValuePlace> same;
    bool cut = false;                // a value had more in it than was read
    std::vector<size_t> odd;         // the ranks that are apart somewhere
};
RankCompare ranks_compare(const std::vector<RankValue>& of);
// "Rank 5 differs from the others", "The same on 8 ranks".
std::string ranks_compare_words(const std::vector<RankValue>& of, const RankCompare& c);

// The tab's text; `line_rank` is given the place in the answers each line is of (-1: none).
void ranks_values_text(ViewText* t, std::vector<int>* line_rank, const std::string& expr, const std::vector<RankValue>& of);

}  // namespace blit
