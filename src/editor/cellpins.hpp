#pragma once
// What a cell gave, pinned: kept beside its file (not in it) to be held
// against what the cell gives later. The pins of one file as JSON, which
// cell each is of however the file has changed since, whether the cell gives
// the same now, and the two compared as a page of Markdown. The cells are a
// notebook's, a "# %%" file's or a note's alike, and what they gave is as a
// note saves it (noteoutput.hpp). Pure; appcellpins.hpp keeps and shows them.
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "noteoutput.hpp"

namespace blit {

struct CellPin {
    std::string kind;            // its cell's language, by its kernel's name (note_kernel)
    std::string code;            // the cell's code when it was pinned
    std::string seen;            // and when last looked at, which finds the cell again
    u32 nth = 0;                 // which of the file's cells of that language it was then, from 1
    i64 when = 0;                // when it was pinned (seconds since 1970)
    std::vector<NoteSaid> said;  // what it gave (a picture by its file's name)
};
struct CellPins {
    std::string path;  // the file they are of
    std::vector<CellPin> pins;
};
std::string cell_pins_write(const CellPins& pins);
bool cell_pins_read(std::string_view json, CellPins* out);  // false: that is not such a file

// A cell of the file as it is now.
struct PinnedCell {
    std::string kind, code;
    u32 nth = 0;
    u64 line = 0, first = 0, end = 0;  // the line it starts at ("# %%", a fence), its code's first line, the line after its code
};
// A note's (their fences and all: a cell is found by any of its lines).
std::vector<PinnedCell> cell_pins_note(const std::vector<NoteRunCell>& cells);
// The cell each pin is of (-1: it has gone): the one with the code it had,
// the nearest where several have; else the one at its place, if no other pin
// is known to be of that.
std::vector<int> cell_pins_placed(const std::vector<CellPin>& pins, const std::vector<PinnedCell>& cells);

// Whether two gave the same: the same text, the same pictures (by what is in
// them, which their names end with).
bool cell_said_same(const std::vector<NoteSaid>& a, const std::vector<NoteSaid>& b);

// One held against its cell now, as Markdown.
struct PinPage {
    std::string file;               // what the file is called
    const CellPin* pin = nullptr;
    size_t which = 0, count = 1;    // which of the file's pins, of how many
    std::string when;               // when it was pinned, in words
    const PinnedCell* cell = nullptr;  // null: gone
    const std::vector<NoteSaid>* now = nullptr;  // null: it has given nothing yet
    std::function<std::string(const std::string& name, bool pinned)> picture;  // a picture's file
};
std::string cell_pin_page(const PinPage& page);

}  // namespace blit
