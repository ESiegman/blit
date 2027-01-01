#pragma once
// A devicetree as a tab's text (chipviews.hpp's ChipText): the final tree,
// with the file and line that set each property beside it and what it was
// before, and its pins as a table: whose each is, what for, where that was
// said, what it was before the overlays, which are used twice, and what
// the schematic has there. Knows no window: data in, text out.
#include <string>
#include <vector>

#include "chipviews.hpp"
#include "devicetree.hpp"
#include "dtpins.hpp"
#include "dtschematic.hpp"

namespace blit {

// What a line of the text is of.
struct DtRow {
    DtPlace at;      // where Enter goes
    DtPlace before;  // and b: to what it was before, or to the pin's other user
    int node = -1;
    std::string prop{};
    int use = -1;  // (of DtPins::uses, in the pins' table)
};
struct DtHead {
    std::string name;                // "nrf52840dk/nrf52840 (build)"
    std::vector<std::string> notes;
    size_t clashes = 0, problems = 0;
};
struct DtShow {
    bool overlays = false;  // only what the overlays set
    bool on = false;        // only the devices that are on
};
void dt_tree_text(ChipText* out, std::vector<DtRow>* rows, const DtTree& t, const DtHead& head, const DtShow& show);
// `before`: the pins of the board without its overlays, on its tree (null: nothing is laid over it); `board`: the schematic's (null: not asked for).
void dt_pins_text(ChipText* out, std::vector<DtRow>* rows, const DtTree& t, const DtPins& pins, const DtTree* before_tree, const DtPins* before, const DtBoard* board, const DtHead& head);

// The files' names, as short as tells them apart.
std::vector<std::string> dt_file_names(const DtTree& t);
// The row a place in a source is shown on: that of its line, else of the nearest set before it in that file (-1: none).
i64 dt_row_at(const std::vector<DtRow>& rows, int file, u32 line);

}  // namespace blit
