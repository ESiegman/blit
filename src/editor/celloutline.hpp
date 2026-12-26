#pragma once
// A "# %%" script's cells as an outline, to go to one of them: the headings
// of its Markdown cells, each as deep as it is, and under them the other
// cells by their number and what they begin with. Pure.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

struct CellEntry {
    std::string name;  // "Load the data" (a heading), "Cell 3: df = read_csv(path)"
    u32 depth = 0;
    u64 line = 0;      // where it is in the script, from 0
};
// (Empty: the script has no cells.)
std::vector<CellEntry> cell_outline(std::string_view script);

}  // namespace blit
