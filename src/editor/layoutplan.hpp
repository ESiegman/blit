#pragma once
// A struct kept in arrays, laid out in other ways: as it is written, its
// fields in the order that wastes least, those that loops use first, those
// kept apart from the rest, an array for each field. For each layout, how
// many cache lines each loop that goes through the struct's arrays brings
// in, worked out from where the fields lie and which of them the loop
// touches (layoutread.hpp); and the page that sets the layouts side by side.
//
// A count, not a measurement: every line a loop touches is one it waits for
// once the array is larger than the caches. A loop that takes its elements
// in no order brings in all of an element's lines for each; one that takes
// them in order shares a line between those that lie on it.
//
// Pure: numbers in, numbers and text out (appdatalayout.cpp asks the
// compiler and shows it).
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A declaration in the struct (or several that cannot be told apart to the
// byte: a run of bit fields), which moves as one.
struct LayoutField {
    std::vector<std::string> names;  // (none: a union or struct with no name)
    u64 at = 0, size = 0, align = 1;
    u32 part = 0;                    // fields change places only within one: what lies between public:, private:
};
struct LayoutStruct {
    std::string name;
    u64 size = 0, align = 1;
    u64 start = 0;                   // what lies before its own fields: a base, a virtual table's pointer
    std::vector<LayoutField> fields;
    std::string field(size_t i) const;  // its names, as they are said
};

// What one loop does with one array of the struct.
struct LayoutLoop {
    std::string path, function;
    u32 line = 0;         // from 1
    std::string over;     // the array, as the loop names it
    bool in_order = true; // (false: an index looked up, a list followed)
    u64 step = 1;         // elements from one to the next
    std::vector<size_t> used, written;  // fields, in order
};

struct LayoutGroup {  // the fields kept beside each other
    std::vector<size_t> fields;  // in their order
    std::vector<u64> at;         // where each is
    u64 size = 0, align = 1;     // one element's
};
struct DataLayout {
    enum Kind : u8 { kWritten, kSmallest, kUsedFirst, kSplit, kArrays } kind = kWritten;
    std::vector<LayoutGroup> groups;  // each an array of its own
    u64 bytes() const;                // an element's, in all of them
};
const char* layout_title(DataLayout::Kind k);   // "Used fields first"

// The layouts worth comparing, the one written first; one the same as an
// earlier one is left out.
std::vector<DataLayout> data_layouts(const LayoutStruct& s, const std::vector<LayoutLoop>& loops);

// The lines of `line` bytes a loop brings in for each element it goes
// through, over every place the arrays may begin at.
double layout_lines(const LayoutStruct& s, const DataLayout& how, const LayoutLoop& loop, u32 line);
// And all the loops, each over the same number of elements.
double layout_lines(const LayoutStruct& s, const DataLayout& how, const std::vector<LayoutLoop>& loops, u32 line);
// The layout that brings in fewest (of two alike, the earlier).
size_t layout_best(const LayoutStruct& s, const std::vector<DataLayout>& all, const std::vector<LayoutLoop>& loops, u32 line);

// Lay the fields out in this order from `start` on.
LayoutGroup layout_place(const LayoutStruct& s, std::vector<size_t> order, u64 start);
// Whether the rules for placing fields give where the compiler put them; a
// field's own alignas, a packed struct's: `align` made what they show.
void layout_aligned(LayoutStruct* s);

// One of them in a line, to choose from: "Used fields apart: 3,250 cache lines,
// now 4,000; 64 bytes, now 64" (the lines for 1,000 elements).
std::string layout_offer(const LayoutStruct& s, const std::vector<DataLayout>& all, const std::vector<LayoutLoop>& loops, size_t i, u32 line);

// What the page says beside the numbers.
struct LayoutPage {
    std::string path;                 // the file it is declared in
    u32 at = 0;                       // at which line of it
    u32 line = 64;                    // a cache line's bytes here
    std::vector<std::string> notes;   // what is not known, or was left out
    std::vector<std::pair<DataLayout::Kind, std::string>> about;  // a sentence on one: what converting to it leaves
    std::string root;                 // the paths under it are shown short
};
std::string layout_page(const LayoutStruct& s, const std::vector<DataLayout>& all, const std::vector<LayoutLoop>& loops, const LayoutPage& page);

}  // namespace blit
