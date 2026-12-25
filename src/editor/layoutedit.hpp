#pragma once
// The code changed so that a struct is laid out in another way
// (layoutplan.hpp), as edits to look over: its fields in another order, or
// its arrays taken apart into several, and every place that uses them made
// to fit.
//
// In another order: the declarations change places, each with its comments,
// and values given by their places ({1, 2}) follow their fields. Where the
// order matters in a way that is not followed, nothing is changed: `why`.
//
// In several arrays: a type is written after the struct that keeps them and
// has what a std::vector of it was asked for (size, push_back, get, set);
// each std::vector of the struct becomes one, and `ps[i].x` becomes
// `ps.x[i]`. A C array becomes a struct of arrays in place. A C array that is
// used in a way this can't follow stays one of the struct's; a use of a
// vector it can't follow is in `left`, and does not compile until it is
// changed by hand: nothing goes on to compile and mean something else.
#include <map>
#include <string>
#include <vector>

#include "layoutplan.hpp"
#include "layoutread.hpp"
#include "refactorplan.hpp"

namespace blit {

class DebugInfo;

// The struct as the compiler laid it out: what its debug information says of
// the one read, a field to each of its declarations. False, and why.
bool layout_struct(const DebugInfo& info, const LayoutText& text, const std::string& path, LayoutStruct* out, std::string* why);

struct LayoutChange {
    std::string why;                               // it cannot be made ("": it can)
    std::map<size_t, std::vector<PlanEdit>> files;  // by the source's place, in order
    std::vector<LayoutPlace> left;                 // to be changed by hand
    std::vector<LayoutPlace> stay;                 // arrays that stay as they are
    std::string type;                              // the new type's name ("": none)
};
LayoutChange layout_change(const std::vector<LayoutSource>& files, const LayoutText& text, const LayoutCode& code, const DataLayout& to);

// Where a byte of the text that no edit takes away lies once they are made.
u64 layout_moved(const std::vector<PlanEdit>& edits, u64 at);

}  // namespace blit
